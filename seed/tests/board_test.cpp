#include "allocation_guard.h"
#include "board/debounce.h"
#include "board/output_stage.h"
#include "board/supply_gate.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <iostream>
#include <iterator>
#include <limits>

// Feeds the same reading several times and returns the last answer.
static bool Feed(SupplyGate &gate, float volts, uint32_t readings) {
    bool open = false;
    for (uint32_t i = 0; i < readings; ++i)
        open = gate.Update(volts);
    return open;
}

static void TestSupplyGate() {
    // The board's thresholds, as +5V.
    assert(std::fabs(SupplyGate::kOpenVolts * 2.0f - 4.7f) < 1e-6f);
    assert(std::fabs(SupplyGate::kCloseVolts * 2.0f - 4.4f) < 1e-6f);

    // Opens on the reading 10 ms after the first good one, and not before.
    SupplyGate gate;
    assert(!Feed(gate, 2.45f, SupplyGate::kOpenReadings - 1));
    assert(gate.Update(2.45f));

    // Holds between the thresholds, and closes on the first reading below.
    assert(Feed(gate, 2.21f, 1000));
    assert(!gate.Update(2.19f));

    // Between the thresholds never opens it, and starts the 10 ms again.
    assert(!Feed(gate, 2.3f, 1000));
    assert(!Feed(gate, 2.45f, SupplyGate::kOpenReadings - 1));
    assert(!gate.Update(2.3f));
    assert(!Feed(gate, 2.45f, SupplyGate::kOpenReadings - 1));
    assert(gate.Update(2.45f));

    // A brief drop needs the full 10 ms again.
    assert(!gate.Update(0.0f));
    assert(!Feed(gate, 2.45f, SupplyGate::kOpenReadings - 1));
    assert(gate.Update(2.45f));

    // A NaN reading closes it and never opens it.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    assert(!gate.Update(nan));
    assert(!Feed(gate, nan, 100));

    // USB alone: the sense pin sits at 0 V.
    SupplyGate usb_only;
    assert(!Feed(usb_only, 0.0f, 1000));
}

static void TestDebounce() {
    Debounce input(20);

    // Changes on the 20th reading in a row, both ways.
    for (int i = 0; i < 19; ++i)
        assert(!input.Update(true));
    assert(input.Update(true));
    for (int i = 0; i < 19; ++i)
        assert(input.Update(false));
    assert(!input.Update(false));

    // Bouncing never changes it.
    for (int i = 0; i < 1000; ++i)
        assert(!input.Update(i % 20 != 0));
}

static void TestOutputFade() {
    // Starts silent and stays so until asked.
    OutputFade fade;
    assert(fade.Silent());
    assert(fade.Next(false) == 0.0f);

    // Rises to exactly 1 in about 20 ms, without a step larger than a click-free one.
    float previous = 0.0f;
    for (int i = 0; i < 970; ++i) {
        const float gain = fade.Next(true);
        assert(gain >= previous && gain - previous <= OutputFade::kStep * 1.01f);
        previous = gain;
    }
    assert(previous == 1.0f);

    // And falls to exactly 0.
    for (int i = 0; i < 970; ++i) {
        const float gain = fade.Next(false);
        assert(gain <= previous && previous - gain <= OutputFade::kStep * 1.01f);
        previous = gain;
    }
    assert(previous == 0.0f && fade.Silent());

    // A lost supply silences it at once.
    for (int i = 0; i < 500; ++i)
        fade.Next(true);
    assert(!fade.Silent());
    fade.Mute();
    assert(fade.Silent() && fade.Next(false) == 0.0f);
}

// Runs blocks of a constant through the stage and returns the last sample of
// each output.
struct Outputs {
    float headphones, speaker;
};
static Outputs Run(OutputStage &stage, float value, int blocks, bool powered, bool headphones_in, bool play) {
    float headphones[48], speaker[48];
    for (int b = 0; b < blocks; ++b) {
        // In place in output 1's buffer, as the firmware runs it.
        std::fill(std::begin(headphones), std::end(headphones), value);
        stage.Process(headphones, headphones, speaker, 48, powered, headphones_in, play);
    }
    return {headphones[47], speaker[47]};
}

static void TestOutputStage() {
    // Nothing plays and the speaker stays muted until the supply is good.
    OutputStage stage;
    Outputs out = Run(stage, 1.0f, 100, false, false, true);
    assert(out.headphones == 0.0f && out.speaker == 0.0f && !stage.SpeakerEnabled());

    // Then both fade in, the speaker 5 dB below the headphones.
    out = Run(stage, 1.0f, 1, true, false, true);
    assert(stage.SpeakerEnabled() && out.headphones > 0.0f && out.headphones < 0.1f);
    out = Run(stage, 1.0f, 30, true, false, true);
    assert(out.headphones == 1.0f && out.speaker == OutputStage::kSpeakerGain);

    // Headphones in: the speaker fades, and its amp is muted only after that.
    out = Run(stage, 1.0f, 10, true, true, true);
    assert(out.headphones == 1.0f && out.speaker > 0.0f && stage.SpeakerEnabled());
    out = Run(stage, 1.0f, 20, true, true, true);
    assert(out.headphones == 1.0f && out.speaker == 0.0f && !stage.SpeakerEnabled());

    // Headphones out: the amp is unmuted in the first block of the fade.
    out = Run(stage, 1.0f, 1, true, false, true);
    assert(stage.SpeakerEnabled() && out.speaker < 0.1f);
    out = Run(stage, 1.0f, 30, true, false, true);
    assert(out.speaker == OutputStage::kSpeakerGain);

    // A pause fades to exact silence, with the amp still unmuted, and back.
    assert(!stage.Silent());
    out = Run(stage, 1.0f, 30, true, false, false);
    assert(stage.Silent() && out.headphones == 0.0f && out.speaker == 0.0f && stage.SpeakerEnabled());
    out = Run(stage, 1.0f, 30, true, false, true);
    assert(out.headphones == 1.0f);

    // Out-of-range samples are limited, and NaN and infinity are silence.
    assert(Run(stage, 4.0f, 1, true, false, true).headphones == 1.0f);
    assert(Run(stage, -4.0f, 1, true, false, true).speaker == -OutputStage::kSpeakerGain);
    assert(Run(stage, std::numeric_limits<float>::quiet_NaN(), 1, true, false, true).headphones == 0.0f);
    assert(Run(stage, std::numeric_limits<float>::infinity(), 1, true, false, true).headphones == 0.0f);

    // A lost supply silences every sample from that block on and mutes the amp.
    float headphones[48], speaker[48], input[48];
    std::fill(std::begin(input), std::end(input), 1.0f);
    stage.Process(input, headphones, speaker, 48, false, false, true);
    for (int i = 0; i < 48; ++i)
        assert(headphones[i] == 0.0f && speaker[i] == 0.0f);
    assert(!stage.SpeakerEnabled() && stage.Silent());

    // Headphones already in at power-up: the speaker is never enabled.
    OutputStage plugged;
    for (int b = 0; b < 100; ++b) {
        out = Run(plugged, 1.0f, 1, true, true, true);
        assert(out.speaker == 0.0f && !plugged.SpeakerEnabled());
    }
    assert(out.headphones == 1.0f);
}

int main() {
    const std::size_t allocations = allocation_count;
    TestSupplyGate();
    TestDebounce();
    TestOutputFade();
    TestOutputStage();
    assert(allocation_count == allocations);

    std::cout << "Board: supply gate, debounce, output fade and output stage passed\n";
}
