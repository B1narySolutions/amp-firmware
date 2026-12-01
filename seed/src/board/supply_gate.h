#pragma once

#include <cstdint>

// Decides whether the outputs may carry audio, from the rev 2 board's
// 5V_SENSE. On USB alone the Daisy runs while +5V is off, and audio would
// then reach the unpowered headphone amp's inputs, past their rating. The
// thresholds are the board's DESIGN.md, "Firmware requirements".
class SupplyGate {
  public:
    // +5V at 4.7 V to start and 4.4 V to stop, halved by R18/R19.
    static constexpr float kOpenVolts = 2.35f;
    static constexpr float kCloseVolts = 2.2f;

    // Readings in a row above kOpenVolts needed to open: one per 1 ms block,
    // so the first and last of them are 10 ms apart.
    static constexpr uint32_t kOpenReadings = 11;

    // Takes the latest 5V_SENSE voltage; call it once per 1 ms audio block.
    // Returns whether audio may play in this block. Closes on the first low
    // reading.
    bool Update(float sense_volts) noexcept {
        // Written so that a NaN reading counts as low.
        if (!(sense_volts >= kCloseVolts))
            open_ = false;

        // While closed, count good readings; any other starts again.
        if (!open_) {
            good_readings_ = sense_volts >= kOpenVolts ? good_readings_ + 1 : 0;
            if (good_readings_ >= kOpenReadings) {
                open_ = true;
                good_readings_ = 0;
            }
        }
        return open_;
    }

  private:
    bool open_ = false;
    uint32_t good_readings_ = 0;
};
