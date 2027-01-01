#pragma once

#include "audio/audio_format.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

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
    // The mute pin takes up to about 6 ms to silence the speaker amp (calculated). The send stays silent for longer,
    // then may play louder than the speaker's limit.
    static constexpr uint32_t kMuteBlocks = 20;

    // The codec is still playing blocks it already has when a fade reaches 0.
    static constexpr uint32_t kDrainBlocks = 5;

    struct Controls {
        // The supply gate's answer.
        bool powered;
        // No headphones, and a speaker amp that is ready.
        bool speaker_on;
        // Without speaker_on, whether the speaker send plays for a line output that shares it.
        bool line_on;
        bool play;
        float speaker_gain;
        float line_gain;
        // See HeadphoneMakeup.
        float headphone_makeup;
    };

    // The input may be either output's buffer.
    void Process(const float *input, float *headphones, float *speaker, std::size_t frame_count, const Controls &controls) noexcept {
        const bool powered = controls.powered;
        if (!powered) {
            fade_.Mute();
            send_fade_.Mute();
            SetRoute(Route::None);
        }
        const bool send_plays = powered && UpdateRoute(controls);
        const float send_gain = route_ == Route::Speaker ? controls.speaker_gain : controls.line_gain;

        const float makeup_step = (controls.headphone_makeup - headphone_makeup_) / static_cast<float>(frame_count);
        for (std::size_t i = 0; i < frame_count; ++i) {
            const float sample = std::isfinite(input[i]) ? input[i] : 0.0f;
            const float fade = fade_.Next(powered && controls.play);
            headphone_makeup_ += makeup_step;
            headphones[i] = std::clamp(sample * headphone_makeup_, -1.0f, 1.0f) * fade;
            speaker[i] = std::clamp(sample, -1.0f, 1.0f) * fade * send_fade_.Next(send_plays) * send_gain;
        }
        headphone_makeup_ = controls.headphone_makeup;
    }

    bool SpeakerEnabled() const noexcept { return route_ == Route::Speaker; }

    bool Silent() const noexcept { return fade_.Silent(); }

  private:
    // What the speaker send is playing for. It sets both the mute and the level, so it only changes
    // while the send is silent.
    enum class Route : uint8_t { None, Speaker, Line };

    void SetRoute(Route route) noexcept {
        route_ = route;
        silent_blocks_ = 0;
        wait_blocks_ = route == Route::Line ? kMuteBlocks : 0;
    }

    // Returns whether the send plays in this block.
    bool UpdateRoute(const Controls &controls) noexcept {
        const Route wanted = controls.speaker_on ? Route::Speaker : controls.line_on ? Route::Line : Route::None;
        if (wanted != route_) {
            if (!send_fade_.Silent())
                return false;
            if (route_ == Route::Line && silent_blocks_++ < kDrainBlocks)
                return false;
            SetRoute(wanted);
        }
        if (wait_blocks_ > 0) {
            --wait_blocks_;
            return false;
        }
        return route_ != Route::None;
    }

    OutputFade fade_;
    OutputFade send_fade_;
    Route route_ = Route::None;
    uint32_t silent_blocks_ = 0;
    uint32_t wait_blocks_ = 0;
    float headphone_makeup_ = 1.0f;
};
