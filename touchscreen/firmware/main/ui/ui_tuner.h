#pragma once
#include <stdbool.h>
#include "lvgl.h"

// Built when it opens and deleted when it closes, to spare internal RAM. Open it only when
// seed_link_get_tuner() reports the Seed supports it.
void ui_tuner_open(void);
void ui_tuner_close(void);
bool ui_tuner_is_open(void);
