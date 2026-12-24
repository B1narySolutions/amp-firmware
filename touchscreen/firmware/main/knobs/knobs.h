#pragma once

// Pot: 10k linear on the J8 header (3V3, GND, GP6).
// Encoders (Adafruit STEMMA QT, I2C header): 0x37 is master volume, 0x36 the open slider. Close A0
// on the master board to select 0x37.
void knobs_init(void);
