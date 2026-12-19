#pragma once
#include "lvgl.h"

// Darkest to lightest. Near-black values (0x101013 background, 0x1b1b1f cards) crushed together on
// the 7B's panel even at full backlight.
#define UI_COLOR_BG        lv_color_hex(0x1b1b21)
#define UI_COLOR_INSET     lv_color_hex(0x222229)
#define UI_COLOR_RAIL      lv_color_hex(0x1f1f25)
#define UI_COLOR_PANEL     lv_color_hex(0x25252c)
#define UI_COLOR_CARD      lv_color_hex(0x2c2c34)
#define UI_COLOR_RAISED    lv_color_hex(0x35353e)
#define UI_COLOR_PRESSED   lv_color_hex(0x40404a)
#define UI_COLOR_DIVIDER   lv_color_hex(0x393942)
#define UI_COLOR_BORDER    lv_color_hex(0x4a4a55)
#define UI_COLOR_TRACK     lv_color_hex(0x41414b)
#define UI_COLOR_OFF       lv_color_hex(0x6a6872)
#define UI_COLOR_BACKDROP  lv_color_hex(0x06060a)

// Text tiers. Contrast ratios are measured against UI_COLOR_CARD (and stay >= 5.5:1 on
// UI_COLOR_RAISED); keep text at 4.5:1 or above and icons at 3:1 or above - the panel is
// viewed dimmed and off-axis, so greys that look fine on a desktop monitor disappear on the 7B.
#define UI_COLOR_TEXT       lv_color_hex(0xf4efe6) // 12.1:1
#define UI_COLOR_TEXT_DIM   lv_color_hex(0xcdc9bf) // 8.4:1
#define UI_COLOR_TEXT_MUTED lv_color_hex(0xb3afa5) // 6.3:1
#define UI_COLOR_GLYPH      lv_color_hex(0x98969f) // 4.7:1, for icons only
#define UI_COLOR_ON_ACCENT  lv_color_hex(0x161409) // 9.8:1 on ACCENT
#define UI_COLOR_ACCENT    lv_color_hex(0xe8b463)
#define UI_COLOR_OK        lv_color_hex(0x7fd9a8)
#define UI_COLOR_WARN      lv_color_hex(0xe8c463)
#define UI_COLOR_MUTE      lv_color_hex(0xe2705c)

#define UI_CHIP_W   118
#define UI_CHIP_H   82
#define UI_MAX_KNOBS 5
#define UI_EFFECT_COUNT 12
