#pragma once
#include <stdbool.h>
#include <stdint.h>

/* UI task only. */
void amp_encoder_set_popup(bool open);
void amp_encoder_process(void);
/* Hardware worker: enqueues only, never touches LVGL. Encoder 0 is master, 1 the popup. */
bool amp_encoder_turn(unsigned encoder, int32_t detents);
bool amp_encoder_press(unsigned encoder);
