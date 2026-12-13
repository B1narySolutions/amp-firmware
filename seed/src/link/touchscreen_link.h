#pragma once

#include "effects.h"
#include "models/amp_models.h"
#include <cstddef>
#include <cstdint>

// The touchscreen link: the ESP32 touchscreen selects the amp, bypass, effects
// and master volume/mute, uploads SD amp profiles and runs the tuner, and gets
// the DSP load, IN/OUT peaks and tuner readings back. The protocol and its
// receiver are ../touchscreen/firmware/main/seed_link_proto/ (its
// docs/SEED_LINK_PROTOCOL.md).
namespace touchscreen_link {
// What the touchscreen's messages act on. The functions are called from Poll.
struct Handlers {
    // Gets 0 for bypass, or an AmpId's value.
    void (*select_amp)(uint32_t command);
    // Gets a linear gain in [0, 1]; 0 while muted.
    void (*set_master_gain)(float gain);
    fx::Rig *rig;
};

// An SD amp profile the touchscreen uploaded and then selected.
struct Profile {
    const float *weights; // A2Lite::kWeights of them, in the engine's packed order.
    uint32_t hash;        // Their CRC32.
};

// What the firmware is doing, for the touchscreen's STATUS.
struct Status {
    uint32_t cpu_avg_x10 = 0; // Tenths of a percent of the block budget.
    uint32_t cpu_peak_x10 = 0;
    uint32_t overruns = 0; // Since boot.
    bool bypass = false;
    bool model_ready = false;
    AmpId amp = AmpId::Fender;
    // An uploaded profile is loaded, rather than amp.
    bool uploaded = false;
    uint32_t uploaded_hash = 0;
};

// Main loop. Init comes before audio starts; the rest run on every pass.
void Init(const Handlers &handlers);
void Poll();
void SendTelemetry(const Status &status);

// Main loop. Returns whether a profile was selected since the last call. The
// next Poll may overwrite the weights, so copy them before that.
bool TakeSelectedProfile(Profile &profile);

// Audio callback. FeedTuner does nothing unless the tuner is on.
void FeedTuner(const float *guitar, size_t frame_count) noexcept;
// Whether the output should be silent while tuning.
bool TunerMuted() noexcept;
// Raises the IN and OUT meters to this block's peaks, and counts clipped blocks.
void RecordPeaks(float in_peak, float out_peak) noexcept;
} // namespace touchscreen_link
