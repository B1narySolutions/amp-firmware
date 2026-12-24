#include "allocation_guard.h"
#include "audio/aux_input.h"
#include "board/battery_sense.h"
#include "board/debounce.h"
#include "board/output_stage.h"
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
static Outputs Run(OutputStage &stage, float value, int blocks, bool powered, bool headphones_in, bool play) {
    float headphones[48], speaker[48];
    for (int b = 0; b < blocks; ++b) {
        std::fill(std::begin(headphones), std::end(headphones), value);
        stage.Process(headphones, headphones, speaker, 48, powered, headphones_in, play);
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
    assert(out.headphones == 1.0f && out.speaker == OutputStage::kSpeakerGain);

    out = Run(stage, 1.0f, 10, true, true, true);
    assert(out.headphones == 1.0f && out.speaker > 0.0f && stage.SpeakerEnabled());
    out = Run(stage, 1.0f, 20, true, true, true);
    assert(out.headphones == 1.0f && out.speaker == 0.0f && !stage.SpeakerEnabled());

    out = Run(stage, 1.0f, 1, true, false, true);
    assert(stage.SpeakerEnabled() && out.speaker < 0.1f);
    out = Run(stage, 1.0f, 30, true, false, true);
    assert(out.speaker == OutputStage::kSpeakerGain);

    assert(!stage.Silent());
    out = Run(stage, 1.0f, 30, true, false, false);
    assert(stage.Silent() && out.headphones == 0.0f && out.speaker == 0.0f && stage.SpeakerEnabled());
    out = Run(stage, 1.0f, 30, true, false, true);
    assert(out.headphones == 1.0f);

    assert(Run(stage, 4.0f, 1, true, false, true).headphones == 1.0f);
    assert(Run(stage, -4.0f, 1, true, false, true).speaker == -OutputStage::kSpeakerGain);
    assert(Run(stage, std::numeric_limits<float>::quiet_NaN(), 1, true, false, true).headphones == 0.0f);
    assert(Run(stage, std::numeric_limits<float>::infinity(), 1, true, false, true).headphones == 0.0f);

    float headphones[48], speaker[48], input[48];
    std::fill(std::begin(input), std::end(input), 1.0f);
    stage.Process(input, headphones, speaker, 48, false, false, true);
    for (int i = 0; i < 48; ++i)
        assert(headphones[i] == 0.0f && speaker[i] == 0.0f);
    assert(!stage.SpeakerEnabled() && stage.Silent());

    OutputStage plugged;
    for (int b = 0; b < 100; ++b) {
        out = Run(plugged, 1.0f, 1, true, true, true);
        assert(out.speaker == 0.0f && !plugged.SpeakerEnabled());
    }
    assert(out.headphones == 1.0f);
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
    TestBatterySense();
    TestAuxInput();
    assert(allocation_count == allocations);

    std::cout << "Board: supply gate, debounce, output fade, output stage, battery and AUX passed\n";
}
