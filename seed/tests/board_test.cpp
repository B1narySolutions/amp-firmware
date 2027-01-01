#include "allocation_guard.h"
#include "audio/aux_input.h"
#include "board/battery_sense.h"
#include "board/debounce.h"
#include "board/headphone_amp.h"
#include "board/output_stage.h"
#include "board/speaker_amp.h"
#include "board/speaker_level.h"
#include "board/supply_gate.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <iostream>
#include <iterator>
#include <limits>

static bool Feed(SupplyGate &gate, float volts, uint32_t readings) {
    bool open = false;
    for (uint32_t i = 0; i < readings; ++i)
        open = gate.Update(volts);
    return open;
}

static void TestSupplyGate() {
    assert(std::fabs(SupplyGate::kOpenVolts * 2.0f - 4.7f) < 1e-6f);
    assert(std::fabs(SupplyGate::kCloseVolts * 2.0f - 4.4f) < 1e-6f);

    SupplyGate gate;
    assert(!Feed(gate, 2.45f, SupplyGate::kOpenReadings - 1));
    assert(gate.Update(2.45f));

    assert(Feed(gate, 2.21f, 1000));
    assert(!gate.Update(2.19f));

    assert(!Feed(gate, 2.3f, 1000));
    assert(!Feed(gate, 2.45f, SupplyGate::kOpenReadings - 1));
    assert(!gate.Update(2.3f));
    assert(!Feed(gate, 2.45f, SupplyGate::kOpenReadings - 1));
    assert(gate.Update(2.45f));

    assert(!gate.Update(0.0f));
    assert(!Feed(gate, 2.45f, SupplyGate::kOpenReadings - 1));
    assert(gate.Update(2.45f));

    const float nan = std::numeric_limits<float>::quiet_NaN();
    assert(!gate.Update(nan));
    assert(!Feed(gate, nan, 100));

    SupplyGate usb_only;
    assert(!Feed(usb_only, 0.0f, 1000));
}

static void TestDebounce() {
    Debounce input(20);

    for (int i = 0; i < 19; ++i)
        assert(!input.Update(true));
    assert(input.Update(true));
    for (int i = 0; i < 19; ++i)
        assert(input.Update(false));
    assert(!input.Update(false));

    for (int i = 0; i < 1000; ++i)
        assert(!input.Update(i % 20 != 0));
}

static void TestOutputFade() {
    OutputFade fade;
    assert(fade.Silent());
    assert(fade.Next(false) == 0.0f);

    float previous = 0.0f;
    for (int i = 0; i < 970; ++i) {
        const float gain = fade.Next(true);
        assert(gain >= previous && gain - previous <= OutputFade::kStep * 1.01f);
        previous = gain;
    }
    assert(previous == 1.0f);

    for (int i = 0; i < 970; ++i) {
        const float gain = fade.Next(false);
        assert(gain <= previous && previous - gain <= OutputFade::kStep * 1.01f);
        previous = gain;
    }
    assert(previous == 0.0f && fade.Silent());

    for (int i = 0; i < 500; ++i)
        fade.Next(true);
    assert(!fade.Silent());
    fade.Mute();
    assert(fade.Silent() && fade.Next(false) == 0.0f);
}

struct Outputs {
    float headphones, speaker;
};
static constexpr float kSpeakerGain = speaker_level::kFixedGain;
static OutputStage::Controls MakeControls(bool powered, bool headphones_in, bool play, float headphone_makeup = 1.0f) { return {powered, !headphones_in, false, play, kSpeakerGain, 0.0f, headphone_makeup}; }
static Outputs Run(OutputStage &stage, float value, int blocks, bool powered, bool headphones_in, bool play, float headphone_makeup = 1.0f) {
    float headphones[48], speaker[48];
    for (int b = 0; b < blocks; ++b) {
        std::fill(std::begin(headphones), std::end(headphones), value);
        stage.Process(headphones, headphones, speaker, 48, MakeControls(powered, headphones_in, play, headphone_makeup));
    }
    return {headphones[47], speaker[47]};
}

static void TestOutputStage() {
    OutputStage stage;
    Outputs out = Run(stage, 1.0f, 100, false, false, true);
    assert(out.headphones == 0.0f && out.speaker == 0.0f && !stage.SpeakerEnabled());

    out = Run(stage, 1.0f, 1, true, false, true);
    assert(stage.SpeakerEnabled() && out.headphones > 0.0f && out.headphones < 0.1f);
    out = Run(stage, 1.0f, 30, true, false, true);
    assert(out.headphones == 1.0f && out.speaker == kSpeakerGain);

    out = Run(stage, 1.0f, 10, true, true, true);
    assert(out.headphones == 1.0f && out.speaker > 0.0f && stage.SpeakerEnabled());
    out = Run(stage, 1.0f, 20, true, true, true);
    assert(out.headphones == 1.0f && out.speaker == 0.0f && !stage.SpeakerEnabled());

    out = Run(stage, 1.0f, 1, true, false, true);
    assert(stage.SpeakerEnabled() && out.speaker < 0.1f);
    out = Run(stage, 1.0f, 30, true, false, true);
    assert(out.speaker == kSpeakerGain);

    assert(!stage.Silent());
    out = Run(stage, 1.0f, 30, true, false, false);
    assert(stage.Silent() && out.headphones == 0.0f && out.speaker == 0.0f && stage.SpeakerEnabled());
    out = Run(stage, 1.0f, 30, true, false, true);
    assert(out.headphones == 1.0f);

    assert(Run(stage, 4.0f, 1, true, false, true).headphones == 1.0f);
    assert(Run(stage, -4.0f, 1, true, false, true).speaker == -kSpeakerGain);
    assert(Run(stage, std::numeric_limits<float>::quiet_NaN(), 1, true, false, true).headphones == 0.0f);
    assert(Run(stage, std::numeric_limits<float>::infinity(), 1, true, false, true).headphones == 0.0f);

    float headphones[48], speaker[48], input[48];
    std::fill(std::begin(input), std::end(input), 1.0f);
    stage.Process(input, headphones, speaker, 48, MakeControls(false, false, true));
    for (int i = 0; i < 48; ++i)
        assert(headphones[i] == 0.0f && speaker[i] == 0.0f);
    assert(!stage.SpeakerEnabled() && stage.Silent());

    OutputStage plugged;
    for (int b = 0; b < 100; ++b) {
        out = Run(plugged, 1.0f, 1, true, true, true);
        assert(out.speaker == 0.0f && !plugged.SpeakerEnabled());
    }
    assert(out.headphones == 1.0f);

    // The makeup is for the headphones only, and ramps over the block.
    OutputStage quiet;
    Run(quiet, 0.1f, 30, true, false, true);
    std::fill(std::begin(input), std::end(input), 0.1f);
    quiet.Process(input, headphones, speaker, 48, MakeControls(true, false, true, 5.0f));
    assert(headphones[0] < 0.12f && std::fabs(headphones[47] - 0.5f) < 1e-6f);
    assert(std::all_of(std::begin(speaker), std::end(speaker), [](float v) { return std::fabs(v - 0.1f * kSpeakerGain) < 1e-7f; }));
    assert(Run(quiet, 0.5f, 1, true, false, true, 5.0f).headphones == 1.0f);
}

static void TestLineOutput() {
    OutputStage stage;
    float input[48], headphones[48], speaker[48];
    std::fill(std::begin(input), std::end(input), 1.0f);
    float loudest = 0.0f;
    const auto run = [&](int blocks, bool speaker_on, bool line_on) {
        loudest = 0.0f;
        for (int b = 0; b < blocks; ++b) {
            const bool was_enabled = stage.SpeakerEnabled();
            const float before = speaker[47];
            stage.Process(input, headphones, speaker, 48, {true, speaker_on, line_on, true, kSpeakerGain, 1.0f, 1.0f});
            // The mute only changes in silence, and the speaker never gets more than its limit.
            if (stage.SpeakerEnabled() != was_enabled)
                assert(before == 0.0f && speaker[0] <= OutputFade::kStep);
            const float peak = *std::max_element(std::begin(speaker), std::end(speaker));
            assert(!stage.SpeakerEnabled() || peak <= kSpeakerGain);
            loudest = std::max(loudest, peak);
        }
    };
    speaker[47] = 0.0f;

    run(100, true, false);
    assert(stage.SpeakerEnabled() && speaker[47] == kSpeakerGain);

    // Headphones go in.
    run(22, false, true);
    assert(!stage.SpeakerEnabled());
    run(OutputStage::kMuteBlocks - 3, false, true);
    assert(loudest == 0.0f);
    run(30, false, true);
    assert(!stage.SpeakerEnabled() && speaker[47] == 1.0f && headphones[47] == 1.0f);

    // And out.
    run(22, true, false);
    assert(!stage.SpeakerEnabled());
    run(100, true, false);
    assert(stage.SpeakerEnabled() && speaker[47] == kSpeakerGain);

    // Out again before the fade ends: the speaker just fades back.
    run(5, false, true);
    assert(stage.SpeakerEnabled());
    run(30, true, false);
    assert(speaker[47] == kSpeakerGain);

    // The first blocks after power-up, before the headphone detect settles.
    OutputStage booting;
    for (int b = 0; b < 15; ++b) {
        booting.Process(input, headphones, speaker, 48, {true, false, true, true, kSpeakerGain, 1.0f, 1.0f});
        assert(speaker[47] == 0.0f);
    }
    booting.Process(input, headphones, speaker, 48, {false, false, true, true, kSpeakerGain, 1.0f, 1.0f});
    assert(speaker[47] == 0.0f && !booting.SpeakerEnabled());
}

static void TestSpeakerLevel() {
    using speaker_level::ForBattery;
    assert(std::fabs(20.0f * std::log10(speaker_level::kFixedGain) + 5.0f) < 1e-4f);
    assert(ForBattery(0.0f) == speaker_level::kFixedGain);
    assert(ForBattery(std::numeric_limits<float>::quiet_NaN()) == speaker_level::kFixedGain);
    assert(ForBattery(5.0f) == speaker_level::kFixedGain);
    assert(ForBattery(15.7f) == ForBattery(speaker_level::kFullBatteryVolts));

    const auto watts = [](float battery_volts) {
        const float peak = ForBattery(battery_volts) * speaker_level::kFullScalePeakVolts;
        return peak * peak / 2.0f / 4.0f;
    };
    assert(watts(12.6f) > 16.0f && watts(12.6f) < 17.0f);
    assert(watts(0.0f) > 7.0f && watts(0.0f) < 7.6f);
    for (float volts = 9.4f; volts <= 12.6f; volts += 0.1f) {
        assert(ForBattery(volts) * speaker_level::kFullScalePeakVolts <= volts * speaker_level::kClipPerBatteryVolt * 1.0001f);
        assert(ForBattery(volts) >= ForBattery(volts - 0.1f));
    }
}

static void TestSpeakerAmp() {
    SpeakerAmp amp;
    const auto run = [&amp](uint32_t ms, bool powered, bool fault, bool reset = false) {
        for (uint32_t i = 0; i < ms; ++i)
            amp.Update(powered, fault, reset && i == 0);
    };

    // Without +5V the amp is held off, whatever the fault pin reads.
    assert(amp.ShutDown());
    run(1000, false, true);
    assert(!amp.Powered() && !amp.Ready() && !amp.Faulted() && amp.ShutDown());

    run(SpeakerAmp::kFaultValidMs, true, true);
    assert(!amp.Faulted() && amp.Powered() && !amp.ShutDown());
    run(SpeakerAmp::kStartMs - SpeakerAmp::kFaultValidMs - 1, true, false);
    assert(!amp.Ready());
    run(1, true, false);
    assert(amp.Ready());

    run(1000, true, false, true);
    assert(amp.Ready() && !amp.ShutDown());

    run(2, true, true);
    run(1, true, false);
    assert(amp.Ready());
    run(3, true, true);
    assert(amp.Faulted() && !amp.Ready());

    // It stays off, even if the pin goes high.
    run(100000, true, false);
    assert(amp.Faulted() && !amp.ShutDown());

    run(1, true, true, true);
    assert(amp.ShutDown() && !amp.Faulted() && !amp.Ready());
    run(SpeakerAmp::kShutdownMs - 1, true, true);
    assert(amp.ShutDown());
    run(1, true, false);
    assert(!amp.ShutDown() && !amp.Ready());
    run(SpeakerAmp::kStartMs, true, false);
    assert(amp.Ready());

    // A reset in the fault's first moments waits for the mute.
    run(3, true, true);
    run(1, true, true, true);
    assert(amp.Faulted() && !amp.ShutDown());
    run(SpeakerAmp::kMuteMs, true, true);
    assert(amp.ShutDown());

    // The short is still there.
    run(SpeakerAmp::kShutdownMs + SpeakerAmp::kFaultValidMs + 10, true, true);
    assert(amp.Faulted());

    // Losing +5V shuts the amp down too, which clears the latch.
    run(1, false, true);
    assert(!amp.Faulted() && !amp.Ready() && amp.ShutDown());
    run(SpeakerAmp::kStartMs, true, false);
    assert(amp.Ready());
}

// The chip's registers, cleared while its enable pin is low.
static uint8_t headphone_registers[3];
static bool headphone_pin_high;
static bool headphone_bus_works;
static int headphone_writes;
static bool WriteFakeRegister(uint8_t reg, uint8_t value) {
    ++headphone_writes;
    if (!headphone_bus_works || !headphone_pin_high)
        return false;
    headphone_registers[reg] = value;
    return true;
}

static void TestHeadphoneAmp() {
    constexpr uint8_t kMuted = 0xC0;
    for (uint8_t word = 1; word <= HeadphoneAmp::kLoudestWord; ++word)
        assert(HeadphoneAmp::WordGain(word) > HeadphoneAmp::WordGain(word - 1));
    for (std::size_t word = 0; word < HeadphoneAmp::kWordDeciDb.size(); ++word)
        assert(std::fabs(20.0f * std::log10(HeadphoneAmp::WordGain(static_cast<uint8_t>(word))) - static_cast<float>(HeadphoneAmp::kWordDeciDb[word]) / 10.0f) < 1e-3f);
    assert(HeadphoneAmp::kLoudestWord == 0x35);
    assert(HeadphoneAmp::WordFor(1.0f) == HeadphoneAmp::kLoudestWord && HeadphoneAmp::WordFor(0.0f) == HeadphoneAmp::kQuietestWord);

    headphone_bus_works = true;
    HeadphoneAmp amp(WriteFakeRegister);
    uint32_t now = 0;
    const auto run = [&amp, &now](uint32_t ms, bool powered, float volume) {
        for (uint32_t i = 0; i < ms; ++i, ++now) {
            headphone_pin_high = amp.UpdateEnable(powered);
            if (!headphone_pin_high) {
                headphone_registers[1] = 0;
                headphone_registers[2] = kMuted;
            }
            amp.Poll(now, volume);
        }
    };

    run(100, false, 1.0f);
    assert(!headphone_pin_high && headphone_writes == 0);

    run(HeadphoneAmp::kWakeMs, true, 1.0f);
    assert(headphone_pin_high && headphone_writes == 0);
    run(2, true, 1.0f);
    assert(headphone_registers[1] == HeadphoneAmp::kControlOn && headphone_registers[2] <= 1);
    for (int i = 0; i < 100; ++i) {
        const uint8_t before = headphone_registers[2];
        run(1, true, 1.0f);
        assert(headphone_registers[2] == before || headphone_registers[2] == before + 1);
    }
    assert(headphone_registers[2] == HeadphoneAmp::kLoudestWord && amp.Gain() == HeadphoneAmp::WordGain(HeadphoneAmp::kLoudestWord));

    const int settled_writes = headphone_writes;
    run(100, true, 1.0f);
    assert(headphone_writes == settled_writes);

    // Settled, the makeup and the amp's gain leave exactly the volume.
    for (const float volume : {1.0f, 0.6f, 0.25f, 0.01f, 0.0004f}) {
        run(100, true, volume);
        assert(std::fabs(HeadphoneMakeup(amp.Gain(), volume) * amp.Gain() - 1.0f) < 1e-5f);
        if (volume <= 0.25f && volume >= 0.01f)
            assert(amp.Gain() < volume * HeadphoneAmp::kHeadroom * 1.4f);
    }

    // +5V drops for one block, between two passes of the main loop.
    run(100, true, 0.5f);
    headphone_pin_high = amp.UpdateEnable(false);
    assert(!headphone_pin_high);
    headphone_registers[1] = 0;
    headphone_registers[2] = kMuted;
    run(200, true, 0.5f);
    assert(headphone_registers[1] == HeadphoneAmp::kControlOn && headphone_registers[2] == HeadphoneAmp::WordFor(0.5f));

    headphone_bus_works = false;
    run(1, true, 0.1f);
    assert(amp.Failed());
    run(1, true, 1.0f);
    assert(!headphone_pin_high);
    headphone_writes = 0;
    run(5 * HeadphoneAmp::kRetryMs, true, 1.0f);
    assert(amp.Failed() && headphone_writes >= 4 && headphone_writes <= 5);
    headphone_bus_works = true;
    run(HeadphoneAmp::kRetryMs + 200, true, 1.0f);
    assert(!amp.Failed() && headphone_registers[2] == HeadphoneAmp::kLoudestWord);
}

static void TestHeadphoneMakeup() {
    for (const float volume : {0.0f, 0.001f, 0.5f, 1.0f})
        assert(HeadphoneMakeup(1.0f, volume) == 1.0f);
    // An amp still at its quietest plays the signal at full scale, not clipped.
    assert(HeadphoneMakeup(HeadphoneAmp::WordGain(0), 0.5f) == 2.0f);
}

static void TestBatterySense() {
    BatterySense battery;
    const auto feed = [&battery](float volts, uint32_t readings) {
        for (uint32_t i = 0; i < readings; ++i)
            battery.Update(volts);
        return battery.SenseVolts();
    };
    assert(battery.SenseVolts() == 0.0f);

    assert(feed(0.6f, BatterySense::kSettleReadings - 1) == 0.0f);
    assert(feed(1.1f, 1) == 1.1f);

    assert(feed(0.9f, 20) > 1.09f);
    assert(std::fabs(feed(0.9f, 10000) - 0.9f) < 0.001f);

    assert(feed(0.0f, 1) == 0.0f);
    assert(feed(1.0f, BatterySense::kSettleReadings) == 1.0f);
    assert(feed(std::numeric_limits<float>::quiet_NaN(), 1) == 0.0f);
    assert(feed(1.0f, BatterySense::kSettleReadings) == 1.0f);
}

static void TestAuxInput() {
    assert(std::fabs(20.0f * std::log10(AuxInput::kMakeupGain) - 22.0f) < 1e-4f);

    constexpr std::size_t kFrames = 48;
    AuxInput input(1.0f);
    float aux[kFrames];
    float mix[kFrames];
    std::fill(std::begin(aux), std::end(aux), 0.01f);

    std::fill(std::begin(mix), std::end(mix), 0.5f);
    input.MixInto(mix, aux, kFrames, 1.0f);
    assert(std::all_of(std::begin(mix), std::end(mix), [](float v) { return std::fabs(v - (0.5f + 0.01f * AuxInput::kMakeupGain)) < 1e-6f; }));

    std::fill(std::begin(mix), std::end(mix), 0.0f);
    input.MixInto(mix, aux, kFrames, 0.0f);
    float previous = 0.01f * AuxInput::kMakeupGain;
    for (const float v : mix) {
        assert(v < previous && previous - v < 0.003f);
        previous = v;
    }

    std::fill(std::begin(mix), std::end(mix), 0.5f);
    input.MixInto(mix, aux, kFrames, 0.0f);
    assert(std::all_of(std::begin(mix), std::end(mix), [](float v) { return v == 0.5f; }));
}

int main() {
    const std::size_t allocations = allocation_count;
    TestSupplyGate();
    TestDebounce();
    TestOutputFade();
    TestOutputStage();
    TestLineOutput();
    TestSpeakerLevel();
    TestSpeakerAmp();
    TestHeadphoneAmp();
    TestHeadphoneMakeup();
    TestBatterySense();
    TestAuxInput();
    assert(allocation_count == allocations);

    std::cout << "Board: supply gate, debounce, output fade, output stage, speaker amp and level, headphone amp, battery and AUX passed\n";
}
