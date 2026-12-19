#pragma once

#include "audio/audio_format.h"
#include <algorithm>
#include <cmath>
#include <cstddef>

class OutputFade {
  public:
    static constexpr float kStep = static_cast<float>(1.0 / (0.020 * audio_format::kSampleRate));

    // Lands on exactly 0 and 1.
    float Next(bool play) noexcept {
        gain_ = play ? std::min(1.0f, gain_ + kStep) : std::max(0.0f, gain_ - kStep);
        return gain_;
    }

    void Mute() noexcept { gain_ = 0.0f; }

    bool Silent() const noexcept { return gain_ == 0.0f; }

  private:
    float gain_ = 0.0f;
};

// The rules are in the rev 2 board's DESIGN.md, "Firmware requirements".
class OutputStage {
  public:
    // The speaker amp clips on the battery above about 5 dB below full scale.
    static constexpr float kSpeakerGain = 0.5623413f;

    // powered is the supply gate's answer. The input may be either output's buffer.
    void Process(const float *input, float *headphones, float *speaker, std::size_t frame_count, bool powered, bool headphones_in, bool play) noexcept {
        // The amp is muted only once its signal has faded, and unmuted before it fades in.
        if (!powered) {
            fade_.Mute();
            speaker_fade_.Mute();
            speaker_enabled_ = false;
        } else if (!headphones_in) {
            speaker_enabled_ = true;
        } else if (speaker_fade_.Silent()) {
            speaker_enabled_ = false;
        }

        for (std::size_t i = 0; i < frame_count; ++i) {
            const float sample = std::isfinite(input[i]) ? std::clamp(input[i], -1.0f, 1.0f) : 0.0f;
            const float level = sample * fade_.Next(powered && play);
            headphones[i] = level;
            speaker[i] = level * speaker_fade_.Next(powered && !headphones_in) * kSpeakerGain;
        }
    }

    bool SpeakerEnabled() const noexcept { return speaker_enabled_; }

    bool Silent() const noexcept { return fade_.Silent(); }

  private:
    OutputFade fade_;
    OutputFade speaker_fade_;
    bool speaker_enabled_ = false;
};
