#pragma once

#include "audio/nam_audio.h"
#include "daisy_seed.h"
#include "models/amp_models.h"
#include <cstdint>

// Call everything from the main loop, except EnterAudioCallback
// and LeaveAudioCallback, which are the audio callback's.
namespace diagnostics {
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
    float battery_volts = 0.0f;
    // A gain in [0, 1].
    float speaker_level = 0.0f;
    bool speaker_fault = false;
    bool headphone_amp_failed = false;
};

struct TimingSummary {
    uint32_t last_avg_us = 0;
    uint32_t last_max_us = 0;
    uint32_t total_overruns = 0;
};

void Init();

void ReportIfDue(daisy::DaisySeed &seed, const StatusSnapshot &snapshot);

TimingSummary Timing();

bool AudioCallbackRunning();

void EnterAudioCallback() noexcept;

void LeaveAudioCallback(uint32_t elapsed_us) noexcept;
}
