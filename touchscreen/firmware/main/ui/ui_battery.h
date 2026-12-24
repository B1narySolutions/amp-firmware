#pragma once
#include "lvgl.h"

// The amp's battery as the Seed measures it, not the touchscreen board's own battery input.
void ui_battery_create(lv_obj_t *parent);
// LVGL task only.
void ui_battery_refresh(void);
