#pragma once

#include "daisy_seed.h"
#include "effects.h"
#include "models/amp_models.h"
#include "status.h"

// Owns the audio callback and all it uses. Call everything from the main loop.
namespace audio_engine {
// Needs seed.Init() first, which sets up the SDRAM. Leaves the speaker muted.
void Init(daisy::DaisySeed &seed);

// Also starts the watchdog, which only the callback feeds. Returns false,
// with no watchdog, if the callback never runs.
bool Start();

// Fades the output out and stops processing until one of the changes below.
void Pause();

// These pause processing for the change, then resume it. A failed load leaves the path in bypass.
bool LoadAmp(AmpId amp);
// Copies the A2Lite::kWeights weights.
bool LoadUploaded(const float *weights);
// Either load leaves bypass.
void EnterBypass();
void SetCabinet(bool enabled);

bool CabinetEnabled();

// A linear gain in [0, 1].
void SetMasterGain(float gain);
float MasterGain();
// A linear gain in [0, 1].
void SetAuxGain(float gain);

// Call on every pass of the main loop.
void PollBoard();
// Turns the speaker amp back on after a fault. Does nothing without one.
void ResetSpeaker();

fx::Rig &Effects();

BoardStatus ReadBoard();
}
