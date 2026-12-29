#pragma once

#include <algorithm>

// The speaker amp's full-scale level, as a gain on the speaker send.
namespace speaker_level {
// 5 dB below full scale: under the clipping point of a 9 V battery.
constexpr float kFixedGain = 0.5623413f;

// The Daisy's 1 Vrms full scale, 0.2 dB lost in the send's filter, then 20 dB in the speaker amp.
constexpr float kFullScalePeakVolts = 13.7f;

// The speaker amp clips at 11 V peak into 4 ohms from 12 V, calculated from its and the output
// filter's resistance, not measured.
constexpr float kClipPerBatteryVolt = 11.0f / 12.0f;

// A full Talentcell pack. A bench supply above it gets no more level.
constexpr float kFullBatteryVolts = 12.6f;

// battery_volts is 0 while it isn't known.
constexpr float ForBattery(float battery_volts) noexcept {
    // Written so that a NaN reading counts as unknown.
    if (!(battery_volts > 0.0f))
        return kFixedGain;
    return std::max(kFixedGain, std::min(battery_volts, kFullBatteryVolts) * kClipPerBatteryVolt / kFullScalePeakVolts);
}
static_assert(ForBattery(kFullBatteryVolts) < 1.0f, "A full battery still clips below the Daisy's full scale");
}
