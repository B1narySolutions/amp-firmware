#pragma once

#include "amp_selection.h"
#include <cstdint>

// What the amp is doing, gathered once per pass by main.cpp for the USB status line and the
// touchscreen.
struct BoardStatus {
    bool supply_good = false;
    bool headphones_in = true;
    float supply_volts = 0.0f;
    // Smoothed; 0 without a battery.
    float battery_volts = 0.0f;
    // The speaker's full-scale level, a gain in [0, 1].
    float speaker_level = 0.0f;
    bool speaker_fault = false;
    bool headphone_amp_failed = false;
};

// The audio callback's time per block over the last full second.
struct TimingStatus {
    uint32_t avg_us = 0;
    uint32_t max_us = 0;
    // Since boot.
    uint32_t total_overruns = 0;
};

struct Status {
    bool audio_running = false;
    AmpSelection::State selection;
    bool cabinet_enabled = false;
    BoardStatus board;
    TimingStatus timing;
};
