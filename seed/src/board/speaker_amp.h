#pragma once

#include "board/debounce.h"
#include <cstdint>

// The TPA3118D2's shutdown pin and fault output. A short, too much heat or DC at its output makes
// it latch off, and only a shutdown clears that. It is never retried on its own, because each
// attempt would drive a shorted wire again. The rules are in the combined board's DESIGN.md,
// "Firmware requirements".
class SpeakerAmp {
  public:
    // From shutdown to unmuted: about 11 ms for SDZ's RC filter, 10 ms to turn on, then the input
    // capacitors' charging.
    static constexpr uint32_t kStartMs = 200;

    // How soon after it is enabled the fault output means anything.
    static constexpr uint32_t kFaultValidMs = 50;

    // The send's 20 ms fade and SPK_MUTE's filter come first.
    static constexpr uint32_t kMuteMs = 50;

    // SLOS708 7.3.10 shows more than 1.4 s of SDZ low.
    static constexpr uint32_t kShutdownMs = 1500;

    // Call once per 1 ms audio block. reset is one request to clear a fault, ignored without one.
    void Update(bool powered, bool fault_pin_low, bool reset) noexcept {
        if (!powered) {
            Enter(State::Unpowered);
            fault_input_ = Debounce(kFaultReadings);
            reset_pending_ = false;
            return;
        }

        if (state_ == State::Unpowered)
            Enter(State::Starting);
        ++elapsed_ms_;
        const bool enabled = state_ == State::Playing || (state_ == State::Starting && elapsed_ms_ > kFaultValidMs);
        if (fault_input_.Update(enabled && fault_pin_low) && enabled) {
            Enter(State::Fault);
            return;
        }

        switch (state_) {
        case State::Unpowered:
            break;
        case State::Starting:
            if (elapsed_ms_ >= kStartMs)
                Enter(State::Playing);
            break;
        case State::Playing:
            break;
        case State::Fault:
            reset_pending_ = reset_pending_ || reset;
            if (reset_pending_ && elapsed_ms_ >= kMuteMs) {
                reset_pending_ = false;
                Enter(State::Shutdown);
            }
            break;
        case State::Shutdown:
            if (elapsed_ms_ >= kShutdownMs)
                Enter(State::Starting);
            break;
        }
    }

    bool Ready() const noexcept { return state_ == State::Playing; }

    bool Faulted() const noexcept { return state_ == State::Fault; }

    bool Powered() const noexcept { return state_ != State::Unpowered; }

    // Whether AMP_READY is held low.
    bool ShutDown() const noexcept { return state_ == State::Shutdown || !Powered(); }

  private:
    enum class State : uint8_t { Unpowered, Starting, Playing, Fault, Shutdown };

    static constexpr uint32_t kFaultReadings = 3;

    void Enter(State state) noexcept {
        state_ = state;
        elapsed_ms_ = 0;
    }

    State state_ = State::Unpowered;
    uint32_t elapsed_ms_ = 0;
    Debounce fault_input_{kFaultReadings};
    bool reset_pending_ = false;
};
