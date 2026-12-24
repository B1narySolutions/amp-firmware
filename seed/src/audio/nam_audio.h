#pragma once

#include "audio/audio_format.h"
#include "audio/cab_filter.h"
#include "audio/nam_processor.h"
#include "audio/output_controls.h"
#include "models/amp_models.h"
#include <array>
#include <cstddef>

class NamAudio {
  public:
    static constexpr std::size_t kBlockSize = audio_format::kBlockSize;
    static constexpr double kSampleRate = audio_format::kSampleRate;
    static constexpr float kOutputGain = 0.8f;

    // Call while Process isn't running. Failure leaves the path in bypass.
    bool LoadAmpModel(AmpId amp = AmpId::Fender);
    // Call while Process isn't running. The weights must stay valid
    // while the model runs. Failure leaves the path in bypass.
    bool LoadUploadedModel(const float *weights);

    // Call while Process isn't running. Each LoadAmpModel resets this to the amp's default.
    void SetCabinet(bool enabled);
    bool CabinetEnabled() const { return cabinet_enabled_; }

    // Readings in [0, 1]. The rev 2 board has no knobs, so the firmware leaves both fully up.
    void SetKnobs(float volume, float tone) { controls_.SetKnobs(volume, tone); }

    // Call while Process isn't running. Without it, audio
    // would start by gliding down from full volume.
    void ResetKnobs() { controls_.Reset(); }

    // Bypass skips the model and the cabinet, so their state stays where bypass began.
    void Process(const float *input_left, float *output_left, float *output_right, std::size_t frame_count, bool bypass_model) noexcept;

  private:
    bool ProcessModel(const float *input, std::size_t frame_count) noexcept;

    NamProcessor processor_;
    bool ready_ = false;
    CabFilter cabinet_;
    bool cabinet_enabled_ = true;
    float input_gain_ = 1.0f;
    float output_gain_ = 1.0f;
    OutputControls controls_;
    std::array<float, kBlockSize> input_{};
    std::array<float, kBlockSize> output_{};
};
