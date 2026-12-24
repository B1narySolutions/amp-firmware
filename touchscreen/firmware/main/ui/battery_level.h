#pragma once
// Free of LVGL, so the host tests can run it.
#include <stdbool.h>
#include <stdint.h>

// For a three-cell lithium-ion pack: 9.0 V empty, 12.6 V full.
#define BATTERY_LOW_MV       10500
#define BATTERY_RECOVERED_MV 10800

// An estimate from a typical cell's resting voltage; this pack's own curve hasn't been measured.
int battery_fill_pct(uint16_t millivolts);

// Starts below BATTERY_LOW_MV and ends above BATTERY_RECOVERED_MV, so the warning doesn't flicker.
bool battery_is_low(uint16_t millivolts, bool was_low);
