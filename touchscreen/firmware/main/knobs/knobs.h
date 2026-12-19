#pragma once

// Pot: 10k linear on the J8 header (3V3, GND, GP6).
// Encoders (Adafruit STEMMA QT, I2C header): 0x36 is master volume, 0x37 the open slider. Close A0
// on the second board to select 0x37.
void knobs_init(void);
