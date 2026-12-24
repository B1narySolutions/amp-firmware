#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "lvgl.h"
#include "driver/i2c_master.h"

#define BOARD_LCD_H_RES 1024
#define BOARD_LCD_V_RES 600

// After this returns, wrap any LVGL calls in board_lvgl_lock()/board_lvgl_unlock().
lv_display_t *board_init(void);

// GPIO8/9. Add devices to it; never create a second bus on those pins.
i2c_master_bus_handle_t board_i2c_bus(void);

// Never take it at a high rate: that starves the LVGL task and the diag watchdog's probe.
bool board_lvgl_lock(void);
void board_lvgl_unlock(void);
bool board_lvgl_try_lock(int32_t timeout_ms);
esp_err_t board_restart_rgb(void);

void board_set_backlight_pct(uint8_t pct);
uint8_t board_get_backlight_pct(void);

float board_panel_refresh_hz(void);

// The expander resets independently of the ESP32. *recovered says whether it had lost the LCD-reset
// or touch-reset line and its configuration was rewritten.
esp_err_t board_check_expander(uint8_t *pins, bool *recovered);

// Negative if the read failed.
float board_battery_volts(void);
