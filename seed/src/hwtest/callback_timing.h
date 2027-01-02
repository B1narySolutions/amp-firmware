#pragma once

#include "audio/audio_format.h"
#include <atomic>
#include <cstdint>

// How long the audio callbacks of a capture took.
class CallbackTiming {
  public:
    // Main loop, between captures.
    void Reset() {
        callbacks_.store(0, std::memory_order_relaxed);
        max_us_.store(0, std::memory_order_relaxed);
        overruns_.store(0, std::memory_order_relaxed);
    }

    // Audio callback.
    void Record(uint32_t elapsed_us) noexcept {
        // A plain store is enough, because the main loop can't interrupt the callback to Reset.
        if (elapsed_us > MaxUs())
            max_us_.store(elapsed_us, std::memory_order_relaxed);
        if (elapsed_us >= audio_format::kBlockBudgetUs)
            overruns_.fetch_add(1, std::memory_order_relaxed);
        callbacks_.fetch_add(1, std::memory_order_relaxed);
    }

    uint32_t Callbacks() const { return callbacks_.load(std::memory_order_relaxed); }
    uint32_t MaxUs() const { return max_us_.load(std::memory_order_relaxed); }
    uint32_t Overruns() const { return overruns_.load(std::memory_order_relaxed); }

  private:
    std::atomic<uint32_t> callbacks_{0};
    std::atomic<uint32_t> max_us_{0};
    std::atomic<uint32_t> overruns_{0};
};
