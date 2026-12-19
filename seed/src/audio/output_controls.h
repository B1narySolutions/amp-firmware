#pragma once

#include "audio/audio_format.h"
#include <cstddef>

// The rev 1 carrier board's volume and tone knobs. The rev 2 board has none; untouched, both stay
// fully up and pass the signal through unchanged.
class OutputControls {
  public:
    static constexpr double kSampleRate = audio_format::kSampleRate;

    void SetKnobs(float volume, float tone);

    // Jumps to the latest readings without gliding.
    void Reset();

    void Process(float *samples, std::size_t frame_count) noexcept;

  private:
    float volume_target_ = 1.0f;
    float tone_target_ = 1.0f;
    float volume_ = 1.0f;
    float tone_ = 1.0f;

    float gain_ = 1.0f;

    float stage1_ = 0.0f;
    float stage2_ = 0.0f;
};
