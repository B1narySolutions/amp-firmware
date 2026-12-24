#pragma once
#include "lvgl.h"

// Call once, after the display is up.
void ui_main_init(void);

// Called by the other ui_* widgets, so they needn't know about each other or hold app state.
void ui_main_on_chip_tapped(uint8_t fx_index);
void ui_main_on_chip_reordered(lv_obj_t *rail);
void ui_main_on_knob_tapped(uint8_t fx_index, uint8_t knob_index);
void ui_main_mark_dirty(void);

void ui_main_on_knob_changed(uint8_t fx_index, uint8_t knob_index);
void ui_main_on_aux_changed(void);
void ui_main_on_aux_closed(void);

// Safe to read from any task.
uint8_t ui_main_selected_fx(void);
