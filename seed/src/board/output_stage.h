#pragma once

#include "audio/audio_format.h"
#include <algorithm>
#include <cmath>
#include <cstddef>

// A gain that ramps between silence and full level, so starting or stopping
// doesn't click. Starts silent.
class OutputFade {
  public:
    // A full ramp takes 20 ms.
    static constexpr float kStep = static_cast<float>(1.0 / (0.020 * audio_format::kSampleRate));

    // Moves one sample toward full level (play) or silence, and returns the
    // gain for that sample. It lands on exactly 0 and 1.
    float Next(bool play) noexcept {
        gain_ = play ? std::min(1.0f, gain_ + kStep) : std::max(0.0f, gain_ - kStep);
        return gain_;
    }

    // Drops to silence at once, for when the supply is gone.
    void Mute() noexcept { gain_ = 0.0f; }

    bool Silent() const noexcept { return gain_ == 0.0f; }

  private:
    float gain_ = 0.0f;
};

// The last step of the audio path on the rev 2 board: headphones on output 1
// and the speaker send on output 2, each faded, limited and never NaN. It also
// decides when the speaker amp may be unmuted (SPK_EN). The rules are the
// board's DESIGN.md, "Firmware requirements".
class OutputStage {
  public:
    // The speaker amp clips on the battery above about 5 dB below full scale.
    static constexpr float kSpeakerGain = 0.5623413f;

    // Processes one block. powered is the supply gate's answer: without it both
    // outputs are zero from this block on. play fades both outputs in or out.
    // headphones_in fades the speaker out, and its return fades it in again.
    // The input may be either output's buffer.
    void Process(const float *input, float *headphones, float *speaker, std::size_t frame_count, bool powered, bool headphones_in, bool play) noexcept {
        // Going out: mute the amp once its signal has faded. Coming back:
        // unmute it first, then fade in.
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
            // NaN and infinity become silence, and nothing passes full scale.
            const float sample = std::isfinite(input[i]) ? std::clamp(input[i], -1.0f, 1.0f) : 0.0f;
            const float level = sample * fade_.Next(powered && play);
            headphones[i] = level;
            speaker[i] = level * speaker_fade_.Next(powered && !headphones_in) * kSpeakerGain;
        }
    }

    // Whether SPK_EN should be high.
    bool SpeakerEnabled() const noexcept { return speaker_enabled_; }

    // Whether the fade has reached silence, so nothing reaches either output.
    bool Silent() const noexcept { return fade_.Silent(); }

  private:
    OutputFade fade_;
    OutputFade speaker_fade_;
    bool speaker_enabled_ = false;
};
