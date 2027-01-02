#pragma once

#include <cstdint>

// For work the main loop does every so often. The times are daisy::System::GetNow's, and may wrap.
class Interval {
  public:
    explicit constexpr Interval(uint32_t period_ms) : period_ms_(period_ms) {}

    void Restart(uint32_t now_ms) { last_ms_ = now_ms; }

    // Starts the next period when it returns true.
    bool Due(uint32_t now_ms) {
        if (now_ms - last_ms_ < period_ms_)
            return false;
        last_ms_ = now_ms;
        return true;
    }

  private:
    uint32_t period_ms_;
    uint32_t last_ms_ = 0;
};
