#pragma once

#include <cstdint>

// Follows a switch input, changing only once the input has held its new state
// for a number of readings in a row.
class Debounce {
  public:
    constexpr explicit Debounce(uint32_t readings, bool initial = false) : readings_(readings), state_(initial) {}

    bool Update(bool reading) noexcept {
        if (reading == state_) {
            count_ = 0;
            return state_;
        }

        if (++count_ >= readings_) {
            state_ = reading;
            count_ = 0;
        }
        return state_;
    }

  private:
    uint32_t readings_;
    uint32_t count_ = 0;
    bool state_;
};
