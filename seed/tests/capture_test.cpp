#include "allocation_guard.h"
#include "board/supply_gate.h"
#include "hwtest/capture.h"
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <iostream>
#include <iterator>

static constexpr std::size_t kBlock = 48;
static constexpr std::size_t kFrames = 100;

struct Rig {
    Capture capture;
    float in[2][kBlock], out[2][kBlock];
    float stimulus[kFrames * 2], recording[kFrames * 2];

    Rig() {
        for (std::size_t i = 0; i < kFrames; ++i) {
            stimulus[2 * i] = 0.5f;
            stimulus[2 * i + 1] = -0.25f;
        }
        std::fill(std::begin(recording), std::end(recording), 9.0f);
    }

    void Block(const BoardReading &board) {
        std::fill(std::begin(in[0]), std::end(in[0]), 0.1f);
        std::fill(std::begin(in[1]), std::end(in[1]), 0.2f);
        std::fill(&out[0][0], &out[0][0] + 2 * kBlock, 7.0f);
        const float *inputs[] = {in[0], in[1]};
        float *outputs[] = {out[0], out[1]};
        capture.Process(inputs, outputs, kBlock, board);
    }

    bool Silent() const {
        return std::all_of(&out[0][0], &out[0][0] + 2 * kBlock, [](float x) { return x == 0.0f; });
    }
};

static constexpr BoardReading kPowered{true, 5.0f, false};
static constexpr BoardReading kUsbOnly{false, 0.0f, false};

static void TestPlaysAndRecords() {
    Rig rig;
    rig.Block(kPowered);
    assert(rig.Silent());

    rig.capture.StartAudio(rig.stimulus, rig.recording, kFrames);
    rig.Block(kPowered);
    assert(rig.out[0][0] == 0.5f && rig.out[1][kBlock - 1] == -0.25f);
    rig.Block(kPowered);
    assert(rig.capture.Current() == Capture::State::Running);
    rig.Block(kPowered);
    assert(rig.capture.Current() == Capture::State::Done);
    assert(rig.out[0][3] == 0.5f && rig.out[0][4] == 0.0f);
    for (std::size_t i = 0; i < kFrames; ++i)
        assert(rig.recording[2 * i] == 0.1f && rig.recording[2 * i + 1] == 0.2f);

    rig.Block(kPowered);
    assert(rig.Silent());
}

static void TestNeverPlaysWithoutSupply() {
    Rig rig;
    rig.capture.StartAudio(rig.stimulus, rig.recording, kFrames);
    rig.Block(kUsbOnly);
    assert(rig.Silent() && rig.capture.Current() == Capture::State::SupplyLost);

    rig.Block(kPowered);
    assert(rig.Silent());
}

static void TestStopsWhenSupplyFalls() {
    Rig rig;
    SupplyGate gate;
    for (uint32_t i = 0; i < SupplyGate::kOpenReadings; ++i)
        gate.Update(2.5f);
    rig.capture.StartAudio(rig.stimulus, rig.recording, kFrames);
    rig.Block({gate.Update(2.5f), 5.0f, false});
    assert(!rig.Silent());

    rig.Block({gate.Update(2.19f), 4.38f, false});
    assert(rig.Silent() && rig.capture.Current() == Capture::State::SupplyLost);
    assert(rig.recording[2 * kBlock] == 9.0f);
}

static void TestSenseIsSilentAndWorksWithoutSupply() {
    Rig rig;
    rig.capture.StartSense(rig.recording, 2);
    rig.Block({false, 0.5f, true});
    assert(rig.Silent());
    rig.Block({true, 5.0f, false});
    assert(rig.Silent() && rig.capture.Current() == Capture::State::Done);
    assert(rig.recording[0] == 0.5f && rig.recording[1] == 1.0f);
    assert(rig.recording[2] == 5.0f && rig.recording[3] == 0.0f);
    assert(rig.recording[4] == 9.0f);
}

int main() {
    const std::size_t allocations = allocation_count;
    TestPlaysAndRecords();
    TestNeverPlaysWithoutSupply();
    TestStopsWhenSupplyFalls();
    TestSenseIsSilentAndWorksWithoutSupply();
    assert(allocation_count == allocations);

    std::cout << "Hardware test capture: playback, supply loss and board signals passed\n";
}
