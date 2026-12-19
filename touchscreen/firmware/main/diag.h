#pragma once
#include <stdint.h>
#include "lvgl.h"

// Sampled once a second by the diag task, never from the LVGL task: the battery read goes over the
// I2C bus the GT911 touch controller also lives on.
typedef struct {
    uint32_t    uptime_s;
    const char *reset_reason;
    const char *fw_version;
    char        fw_elf[9];
    float       cpu_load_pct[2]; // NAN if run-time stats are off
    uint32_t    heap_free;
    uint32_t    heap_min_free;
    uint32_t    heap_largest_block;
    uint32_t    psram_free;
    uint32_t    psram_total;
    float       chip_temp_c;     // NAN if the sensor failed
    float       battery_v;       // negative if the expander ADC read failed
    float       battery_v_min;   // over the last DIAG_BATT_WINDOW_S readings; a wide
    float       battery_v_max;   // swing usually means no battery is attached
    uint8_t     backlight_pct;
    int16_t     exio_pins;       // -1 if the read failed
    uint32_t    exio_recoveries;
    uint32_t    lvgl_stuck_s;
    uint32_t    rgb_restarts;
    float       panel_refresh_hz;
    uint32_t    redraws_per_s;
    float       frame_avg_ms;    // 0 when nothing was redrawn
    float       frame_max_ms;
    float       tap_ms;          // touch press to the end of the next rendered frame, worst case; 0 if no tap
    uint32_t    touches;
    int16_t     last_touch_x;    // -1 until the first touch
    int16_t     last_touch_y;
} diag_snapshot_t;

#define DIAG_BATT_WINDOW_S 10

void diag_init(lv_display_t *disp);
// No hardware access, so safe to call from the LVGL task.
void diag_take(diag_snapshot_t *out);
void diag_note_touch(int16_t x, int16_t y);
void diag_reset_touches(void);
void diag_start_serial_stream(void);
