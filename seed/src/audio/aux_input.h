#pragma once

#include <cstddef>

class AuxInput {
  public:
    // 10^(22/20): the board's stereo-to-mono network takes about 22 dB off (AUX input in its
    // DESIGN.md). At full volume a 2 Vrms source clips; it reaches full scale 4 dB lower.
    static constexpr float kMakeupGain = 12.589254f;

    explicit AuxInput(float volume) noexcept : volume_(volume) {}

    // volume is a linear gain in [0, 1], reached by the end of the block.
    void MixInto(float *mix, const float *aux, std::size_t frame_count, float volume) noexcept {
        const float step = (volume - volume_) / static_cast<float>(frame_count);
        for (std::size_t i = 0; i < frame_count; ++i) {
            volume_ += step;
            mix[i] += aux[i] * volume_ * kMakeupGain;
        }
        volume_ = volume;
    }

  private:
    float volume_;
};
