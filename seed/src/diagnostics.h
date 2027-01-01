#pragma once

#include "daisy_seed.h"
#include "status.h"
#include <cstdint>

// Call everything from the main loop, except EnterAudioCallback
// and LeaveAudioCallback, which are the audio callback's.
namespace diagnostics {
void Init();

void ReportIfDue(daisy::DaisySeed &seed, const Status &status);

TimingStatus Timing();

bool AudioCallbackRunning();

void EnterAudioCallback() noexcept;

void LeaveAudioCallback(uint32_t elapsed_us) noexcept;
}
