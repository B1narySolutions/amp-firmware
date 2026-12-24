#include "battery_level.h"
#include "test.h"

void test_battery_level(void) {
    CHECK_EQ(battery_fill_pct(0), 0);
    CHECK_EQ(battery_fill_pct(9000), 0);
    CHECK_EQ(battery_fill_pct(11370), 40);
    CHECK_EQ(battery_fill_pct(11490), 50);
    CHECK_EQ(battery_fill_pct(12600), 100);
    CHECK_EQ(battery_fill_pct(65535), 100);
    for (int mv = 1, last = 0; mv <= 13000; mv++) {
        const int pct = battery_fill_pct((uint16_t)mv);
        CHECK(pct >= last);
        last = pct;
    }

    CHECK(!battery_is_low(BATTERY_LOW_MV, false));
    CHECK(battery_is_low(BATTERY_LOW_MV - 1, false));
    CHECK(battery_is_low(BATTERY_RECOVERED_MV - 1, true));
    CHECK(!battery_is_low(BATTERY_RECOVERED_MV, true));
}
