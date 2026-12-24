#pragma once

#include <cstdint>

// Smooths BATT_SENSE, because loud playing pulls the battery's voltage down for a moment.
class BatterySense {
  public:
    // VBAT / 11 reads 0.82 V from an empty pack (9 V). USB or a bench supply on J6 leaves the pin at 0 V.
    static constexpr float kPresentVolts = 0.5f;

    // Lets the voltage finish rising after the switch is turned on.
    static constexpr uint32_t kSettleReadings = 50;

    // A 1 s time constant.
    static constexpr float kSmoothing = 0.001f;

    // Call once per 1 ms audio block.
    void Update(float sense_volts) noexcept {
        // Written so that a NaN reading counts as no battery.
        if (!(sense_volts >= kPresentVolts)) {
            present_readings_ = 0;
            sense_volts_ = 0.0f;
        } else if (present_readings_ < kSettleReadings) {
            if (++present_readings_ == kSettleReadings)
                sense_volts_ = sense_volts;
        } else {
            sense_volts_ += (sense_volts - sense_volts_) * kSmoothing;
        }
    }

    // At the pin; 0 without a battery.
    float SenseVolts() const noexcept { return sense_volts_; }

  private:
    float sense_volts_ = 0.0f;
    uint32_t present_readings_ = 0;
};
