#include "battery_level.h"

#include <stddef.h>

static const struct { uint16_t millivolts; uint8_t pct; } k_curve[] = {
    { 9000, 0 }, { 10350, 5 }, { 11040, 10 }, { 11220, 20 }, { 11370, 40 }, { 11610, 60 }, { 11940, 80 }, { 12600, 100 },
};
#define CURVE_POINTS (sizeof(k_curve) / sizeof(k_curve[0]))

int battery_fill_pct(uint16_t millivolts) {
    if (millivolts <= k_curve[0].millivolts) return 0;
    for (size_t i = 1; i < CURVE_POINTS; i++) {
        if (millivolts > k_curve[i].millivolts) continue;
        const int above = millivolts - k_curve[i - 1].millivolts;
        const int span = k_curve[i].millivolts - k_curve[i - 1].millivolts;
        return k_curve[i - 1].pct + (k_curve[i].pct - k_curve[i - 1].pct) * above / span;
    }
    return 100;
}

bool battery_is_low(uint16_t millivolts, bool was_low) {
    return millivolts < (was_low ? BATTERY_RECOVERED_MV : BATTERY_LOW_MV);
}
