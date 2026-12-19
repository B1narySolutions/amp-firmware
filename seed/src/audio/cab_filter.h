#pragma once

#include "audio/audio_format.h"
#include <array>
#include <cstddef>

// Stands in for a guitar speaker, for the amp-only captures. Biquads rather than a measured impulse
// response: they cost about 13 us per block and need no licensed IR data.
class CabFilter {
  public:
    static constexpr double kSampleRate = audio_format::kSampleRate;
    static constexpr std::size_t kStages = 6;

    struct Coefficients {
        float b0, b1, b2, a1, a2;
    };

    void Reset();

    void Process(float *samples, std::size_t frame_count) noexcept;

  private:
    struct State {
        float z1 = 0.0f;
        float z2 = 0.0f;
    };

    std::array<State, kStages> state_{};
};
