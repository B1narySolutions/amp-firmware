#pragma once
#include "lvgl.h"

// A button in the top bar while the Seed reports a speaker amp fault, and the card it opens.
void ui_speaker_fault_create(lv_obj_t *bar, lv_obj_t *screen);
// LVGL task only.
void ui_speaker_fault_refresh(void);
