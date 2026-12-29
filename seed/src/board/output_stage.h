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

// The rules are in the boards' DESIGN.md, "Firmware requirements".
class OutputStage {
  public:
    struct Controls {
        // The supply gate's answer.
        bool powered;
        // No headphones, and a speaker amp that is ready.
        bool speaker_on;
        bool play;
        float speaker_gain;
        // See HeadphoneMakeup.
        float headphone_makeup;
    };

    // The input may be either output's buffer.
    void Process(const float *input, float *headphones, float *speaker, std::size_t frame_count, const Controls &controls) noexcept {
        const bool powered = controls.powered;
        // The amp is muted only once its signal has faded, and unmuted before it fades in.
        if (!powered) {
            fade_.Mute();
            speaker_fade_.Mute();
            speaker_enabled_ = false;
        } else if (controls.speaker_on) {
            speaker_enabled_ = true;
        } else if (speaker_fade_.Silent()) {
            speaker_enabled_ = false;
        }

        const float makeup_step = (controls.headphone_makeup - headphone_makeup_) / static_cast<float>(frame_count);
        for (std::size_t i = 0; i < frame_count; ++i) {
            const float sample = std::isfinite(input[i]) ? input[i] : 0.0f;
            const float fade = fade_.Next(powered && controls.play);
            headphone_makeup_ += makeup_step;
            headphones[i] = std::clamp(sample * headphone_makeup_, -1.0f, 1.0f) * fade;
            speaker[i] = std::clamp(sample, -1.0f, 1.0f) * fade * speaker_fade_.Next(powered && controls.speaker_on) * controls.speaker_gain;
        }
        headphone_makeup_ = controls.headphone_makeup;
    }

    bool SpeakerEnabled() const noexcept { return speaker_enabled_; }

    bool Silent() const noexcept { return fade_.Silent(); }

  private:
    OutputFade fade_;
    OutputFade speaker_fade_;
    bool speaker_enabled_ = false;
    float headphone_makeup_ = 1.0f;
};
