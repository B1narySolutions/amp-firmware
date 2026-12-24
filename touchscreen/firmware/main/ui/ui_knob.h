#pragma once
#include "lvgl.h"

// Never dragged: a tap opens the vertical slider.
lv_obj_t *ui_knob_create(lv_obj_t *parent, uint8_t fx_index, uint8_t knob_index, int32_t diameter);

// Matches the preview's knobSize().
static inline int32_t ui_knob_diameter_for(uint8_t knob_count) {
    return knob_count <= 2 ? 148 : knob_count == 3 ? 132 : knob_count == 4 ? 118 : 104;
}

void ui_knob_set_value(lv_obj_t *knob, int32_t value);
