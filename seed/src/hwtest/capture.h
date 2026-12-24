#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

struct BoardReading {
    // The supply gate's answer.
    bool powered;
    float supply_volts;
    bool headphones_in;
};

// Playing on USB alone would drive the rev 2 board's unpowered headphone amp
// past its input rating, so the outputs are silent in any block without +5V.
class Capture {
  public:
    static constexpr std::size_t kChannels = 2;
    enum class State : uint32_t { Idle, Running, Done, SupplyLost };

    // Main loop, only while idle. Both buffers hold kChannels floats a frame.
    void StartAudio(const float *stimulus, float *recording, std::size_t frames) { Start(stimulus, recording, frames); }

    // Records one frame a block: +5V in volts, then 1 with headphones in or 0 without.
    void StartSense(float *recording, std::size_t blocks) { Start(nullptr, recording, blocks); }

    // Main loop, to read the recording or give up on it.
    void Stop() { state_.store(State::Idle, std::memory_order_release); }

    State Current() const { return state_.load(std::memory_order_acquire); }

    // Audio callback.
    void Process(const float *const *in, float *const *out, std::size_t frame_count, const BoardReading &board) noexcept {
        for (std::size_t i = 0; i < frame_count; ++i) {
            out[0][i] = 0.0f;
            out[1][i] = 0.0f;
        }
        if (Current() != State::Running)
            return;

        if (stimulus_ == nullptr) {
            recording_[position_ * kChannels] = board.supply_volts;
            recording_[position_ * kChannels + 1] = board.headphones_in ? 1.0f : 0.0f;
            ++position_;
        } else if (!board.powered) {
            state_.store(State::SupplyLost, std::memory_order_release);
            return;
        } else {
            for (std::size_t i = 0; i < frame_count && position_ < frames_; ++i, ++position_) {
                const std::size_t frame = position_ * kChannels;
                out[0][i] = stimulus_[frame];
                out[1][i] = stimulus_[frame + 1];
                recording_[frame] = in[0][i];
                recording_[frame + 1] = in[1][i];
            }
        }

        if (position_ >= frames_)
            state_.store(State::Done, std::memory_order_release);
    }

  private:
    void Start(const float *stimulus, float *recording, std::size_t frames) {
        stimulus_ = stimulus;
        recording_ = recording;
        frames_ = frames;
        position_ = 0;
        state_.store(State::Running, std::memory_order_release);
    }

    // Set up while idle, then the callback's until it leaves Running.
    const float *stimulus_ = nullptr;
    float *recording_ = nullptr;
    std::size_t frames_ = 0;
    std::size_t position_ = 0;
    std::atomic<State> state_{State::Idle};
};
