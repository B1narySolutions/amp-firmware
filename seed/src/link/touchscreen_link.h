#pragma once

#include "effects.h"
#include "models/amp_models.h"
#include "seed_link_proto.h"
#include <cstddef>
#include <cstdint>

// Call everything from the main loop, except FeedTuner,
// TunerMuted and RecordPeaks, which are the audio callback's.
namespace touchscreen_link {
// A squared curve is close to an audio taper and needs no libm.
constexpr float VolumeGain(int percent) {
    const float v = static_cast<float>(percent) / 100.0f;
    return v * v;
}
constexpr float kDefaultAuxGain = VolumeGain(SLP_DEFAULT_AUX_VOLUME);

struct Handlers {
    // Gets 0 for bypass, or an AmpId's value.
    void (*select_amp)(uint32_t command);
    // Gets a linear gain in [0, 1]; 0 while muted.
    void (*set_master_gain)(float gain);
    // Gets a linear gain in [0, 1].
    void (*set_aux_gain)(float gain);
    void (*reset_speaker)();
    fx::Rig *rig;
};

struct Profile {
    const float *weights; // A2Lite::kWeights of them, in the engine's packed order.
    uint32_t hash;        // CRC32.
};

struct Status {
    uint32_t cpu_avg_x10 = 0; // Tenths of a percent of the block budget.
    uint32_t cpu_peak_x10 = 0;
    uint32_t overruns = 0;
    bool bypass = false;
    bool model_ready = false;
    AmpId amp = AmpId::Fender;
    // An uploaded profile is loaded, rather than amp.
    bool uploaded = false;
    uint32_t uploaded_hash = 0;
    // 0 without a battery.
    float battery_volts = 0.0f;
    bool speaker_fault = false;
};

void Init(const Handlers &handlers);
void Poll();
void SendTelemetry(const Status &status);

// The next Poll may overwrite the weights, so copy them before that.
bool TakeSelectedProfile(Profile &profile);

void FeedTuner(const float *guitar, size_t frame_count) noexcept;
bool TunerMuted() noexcept;
void RecordPeaks(float in_peak, float out_peak) noexcept;
}
