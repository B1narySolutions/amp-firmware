#pragma once
#include "lvgl.h"

// The sponsor's core requirement: no knob is ever adjusted by dragging it directly. Every
// adjustment goes through this one popup.
void ui_vertical_slider_init(lv_obj_t *screen);

void ui_vertical_slider_show(uint8_t fx_index, uint8_t knob_index);
void ui_vertical_slider_hide(void);

// Safe from any task. Returns false while the popup is closed.
bool ui_vertical_slider_target(uint8_t *fx_index, uint8_t *knob_index);
// LVGL task only.
void ui_vertical_slider_refresh(void);
