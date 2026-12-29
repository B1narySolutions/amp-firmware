#pragma once

#include "audio/constexpr_math.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

// The TPA6130A2 headphone amp, which stays silent until it is set up over I2C (SLOS488F). Poll is
// the main loop's; UpdateEnable and Gain are the audio callback's.
//
// Its own volume does most of the attenuation, so a quiet setting also turns down the Daisy's
// noise. The callback makes up the rest digitally (HeadphoneMakeup).
class HeadphoneAmp {
  public:
    using WriteRegister = bool (*)(uint8_t reg, uint8_t value);

    static constexpr uint8_t kAddress = 0x60;
    static constexpr uint8_t kControlRegister = 1;
    static constexpr uint8_t kVolumeRegister = 2;
    // Both channels on, stereo.
    static constexpr uint8_t kControlOn = 0xC0;

    // The volume register's words, in tenths of a dB (SLOS488F Table 2), up to the highest used:
    // 0.1 dB, about 0.9 Vrms or 50 mW into 16 ohms at full scale, where the datasheet gives 138 mW.
    static constexpr std::array<int16_t, 54> kWordDeciDb = {-595, -535, -500, -475, -455, -439, -414, -395, -365, -353, -333, -317, -304, -286, -271, -263, -247, -237, -225, -217, -205, -196, -188, -178, -170, -162, -152, -145, -137, -130, -123, -116, -109, -103, -97, -90, -85, -78, -72, -67, -61, -56, -51, -45, -41, -35, -31, -26, -21, -17, -12, -8, -3, 1};
    static constexpr uint8_t kLoudestWord = kWordDeciDb.size() - 1;

    // Below this the words are too far apart, and the rest of the attenuation is digital.
    static constexpr uint8_t kQuietestWord = 8;

    // The volume is this far above what is asked for, so a mix over full scale has the same digital
    // headroom it had when the whole volume was digital, up to 6 dB.
    static constexpr float kHeadroom = 2.0f;

    // The datasheet gives 5 ms from shutdown. The callback raises the pin up to 1 ms late, and a
    // tick may be about to change.
    static constexpr uint32_t kWakeMs = 7;
    static constexpr uint32_t kRetryMs = 1000;

    static constexpr float WordGain(uint8_t word) noexcept { return kWordGains[word]; }

    static constexpr uint8_t WordFor(float volume) noexcept {
        uint8_t word = kQuietestWord;
        while (word < kLoudestWord && WordGain(word) < volume * kHeadroom)
            ++word;
        return word;
    }

    explicit HeadphoneAmp(WriteRegister write) : write_(write) {}

    // Call on every pass. volume is a linear gain in [0, 1].
    void Poll(uint32_t now_ms, float volume) {
        // The callback pulled the pin low, which cleared the registers.
        if ((state_ == State::Waking || state_ == State::On) && !enabled_.load(std::memory_order_acquire))
            Enter(State::Off, now_ms);

        switch (state_) {
        case State::Off:
            if (powered_.load(std::memory_order_acquire)) {
                enabled_.store(true, std::memory_order_release);
                Enter(State::Waking, now_ms);
            }
            break;
        case State::Waking:
            if (now_ms - since_ms_ < kWakeMs)
                break;
            if (SetWord(0) && write_(kControlRegister, kControlOn)) {
                failed_ = false;
                Enter(State::On, now_ms);
            } else {
                Fail(now_ms);
            }
            break;
        case State::On: {
            // One word a millisecond.
            const uint8_t target = WordFor(volume);
            if (word_ == target || now_ms == since_ms_)
                break;
            since_ms_ = now_ms;
            if (!SetWord(word_ < target ? word_ + 1 : word_ - 1))
                Fail(now_ms);
            break;
        }
        case State::Failed:
            if (now_ms - since_ms_ >= kRetryMs)
                Enter(State::Off, now_ms);
            break;
        }
    }

    // It didn't answer the last time it was set up, or since.
    bool Failed() const { return failed_; }

    // The enable pin's level. Without +5V the pin has to be low from this block on.
    bool UpdateEnable(bool powered) noexcept {
        powered_.store(powered, std::memory_order_release);
        if (!powered)
            enabled_.store(false, std::memory_order_release);
        return enabled_.load(std::memory_order_acquire);
    }

    float Gain() const noexcept { return gain_.load(std::memory_order_relaxed); }

  private:
    enum class State : uint8_t { Off, Waking, On, Failed };

    static constexpr std::array<float, kWordDeciDb.size()> kWordGains = [] {
        constexpr double kLn10 = 2.302585092994046;
        std::array<float, kWordDeciDb.size()> gains{};
        for (std::size_t i = 0; i < gains.size(); ++i) {
            // The series is exact enough only for small arguments: at most 0.86 here.
            const double eighth = constexpr_math::Exp(kWordDeciDb[i] / 200.0 * kLn10 / 8.0);
            const double quarter = eighth * eighth;
            gains[i] = static_cast<float>(quarter * quarter * quarter * quarter);
        }
        return gains;
    }();

    void Enter(State state, uint32_t now_ms) {
        state_ = state;
        since_ms_ = now_ms;
    }

    void Fail(uint32_t now_ms) {
        enabled_.store(false, std::memory_order_release);
        failed_ = true;
        Enter(State::Failed, now_ms);
    }

    bool SetWord(uint8_t word) {
        if (!write_(kVolumeRegister, word))
            return false;
        word_ = word;
        gain_.store(WordGain(word), std::memory_order_relaxed);
        return true;
    }

    WriteRegister write_;
    State state_ = State::Off;
    uint32_t since_ms_ = 0;
    uint8_t word_ = 0;
    bool failed_ = false;
    std::atomic<bool> powered_{false};
    std::atomic<bool> enabled_{false};
    std::atomic<float> gain_{WordGain(0)};
    static_assert(std::atomic<float>::is_always_lock_free && std::atomic<bool>::is_always_lock_free, "Audio atomics must be lock-free");
};

// What to multiply a signal that already has the volume applied by, so that with the amp's own gain
// it comes out at that volume. Never more than undoes the volume, so an amp still ramping up plays
// quietly instead of clipping.
constexpr float HeadphoneMakeup(float amp_gain, float volume) noexcept { return volume * amp_gain > 0.0f ? std::min(1.0f / amp_gain, 1.0f / volume) : 1.0f; }
