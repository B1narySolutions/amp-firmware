#pragma once
#include "lvgl.h"

// Marks rail children that are effect chips (as opposed to the "+" add button).
#define UI_CHIP_FLAG LV_OBJ_FLAG_USER_1

// The chip stores fx_index as its user_data, so it keeps its identity wherever it is dragged.
lv_obj_t *ui_effect_chip_create(lv_obj_t *parent, uint8_t fx_index);

void ui_effect_chip_refresh(lv_obj_t *chip, bool is_on, bool is_selected);
