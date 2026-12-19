#pragma once

#include "audio/nam_audio.h"
#include "daisy_seed.h"
#include "models/amp_models.h"
#include <cstdint>

// Audio callback timing, allocation guard, and 1 Hz status / board / profile
// reporting over USB serial.
namespace diagnostics {
// Wall-clock time one audio block covers; the callback must finish within it.
constexpr uint32_t kBlockBudgetUs = static_cast<uint32_t>(NamAudio::kBlockSize * 1000000.0 / NamAudio::kSampleRate);

struct StatusSnapshot {
    bool bypass = false;
    bool model_ready = false;
    AmpId selected_amp = AmpId::Fender;
    bool uploaded = false;
    bool cabinet_enabled = false;
    bool supply_good = false;
    bool headphones_in = true;
    float supply_volts = 0.0f;
};

struct TimingSummary {
    uint32_t last_avg_us = 0;
    uint32_t last_max_us = 0;
    uint32_t total_overruns = 0;
};

// Main loop. Enables the cycle counter (if profiling) and resets the 1 Hz report timer.
void Init();
// Main loop. Prints the 1 Hz status line, board state, allocation errors, and
// (when A2_LITE_PROFILE is defined) the 5 s per-layer cycle table.
void ReportIfDue(daisy::DaisySeed &seed, const StatusSnapshot &snapshot);
// Main loop. Last 1 Hz block timing and cumulative overruns since boot.
TimingSummary Timing();
// Main loop. True once the audio callback has run at least once.
bool AudioCallbackRunning();

// Audio callback. Marks entry/exit for the allocation guard and records block timing.
void EnterAudioCallback() noexcept;
void LeaveAudioCallback(uint32_t elapsed_us) noexcept;
} // namespace diagnostics
