#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Positive is clockwise unless reversed: the 5880's raw count was checked by hand on the 7B. */
int32_t qt_encoder_detents(const uint8_t bytes[4], bool reverse);
uint32_t qt_encoder_u32(const uint8_t bytes[4]);

typedef struct {
    bool initialized, raw_pressed, stable_pressed;
    uint32_t changed_ms;
} qt_encoder_button_t;

/* One event after a stable 20 ms press; holding doesn't repeat it. */
bool qt_encoder_button_update(qt_encoder_button_t *button, bool pressed, uint32_t now_ms);
