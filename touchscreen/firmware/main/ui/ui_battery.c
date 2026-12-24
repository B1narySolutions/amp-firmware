#include "ui_battery.h"

#include <stdio.h>
#include <string.h>
#include "battery_level.h"
#include "seed_link.h"
#include "ui_theme.h"

#define FILL_W 26
#define AMBER_BELOW_PCT 20

static lv_obj_t *s_fill, *s_text;
static bool s_low;

static lv_obj_t *make_box(lv_obj_t *parent, int32_t w, int32_t h) {
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, h);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return b;
}

void ui_battery_create(lv_obj_t *parent) {
    lv_obj_t *row = make_box(parent, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t *body = make_box(row, FILL_W + 6, 16);
    lv_obj_set_style_border_width(body, 1, 0);
    lv_obj_set_style_border_color(body, UI_COLOR_GLYPH, 0);
    lv_obj_set_style_radius(body, 4, 0);
    lv_obj_set_style_pad_all(body, 2, 0);
    s_fill = make_box(body, 0, LV_PCT(100));
    lv_obj_set_style_bg_opa(s_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_fill, 2, 0);

    lv_obj_t *tip = make_box(row, 3, 6);
    lv_obj_set_style_bg_color(tip, UI_COLOR_GLYPH, 0);
    lv_obj_set_style_bg_opa(tip, LV_OPA_COVER, 0);

    s_text = lv_label_create(row);
    lv_obj_set_style_text_font(s_text, &lv_font_montserrat_14, 0);
    lv_obj_set_style_margin_left(s_text, 8, 0);
    ui_battery_refresh();
}

void ui_battery_refresh(void) {
    seed_link_stats_t s;
    seed_link_get_stats(&s);
    const bool measured = s.battery_valid && s.battery_mv;
    s_low = measured && battery_is_low(s.battery_mv, s_low);

    char text[32];
    if (!s.battery_valid) snprintf(text, sizeof(text), "-");
    else if (!s.battery_mv) snprintf(text, sizeof(text), "No battery%s", s.peer_mock ? " MOCK" : "");
    else snprintf(text, sizeof(text), "%.1f V%s%s", s.battery_mv / 1000.0f, s_low ? " LOW" : "", s.peer_mock ? " MOCK" : "");
    // Setting an unchanged label redraws it, and this runs 20 times a second.
    if (strcmp(lv_label_get_text(s_text), text) == 0) return;
    lv_label_set_text(s_text, text);
    lv_obj_set_style_text_color(s_text, s_low ? UI_COLOR_MUTE : UI_COLOR_TEXT_DIM, 0);

    const int pct = measured ? battery_fill_pct(s.battery_mv) : 0;
    lv_obj_set_width(s_fill, pct * FILL_W / 100);
    lv_obj_set_style_bg_color(s_fill, s_low ? UI_COLOR_MUTE : pct < AMBER_BELOW_PCT ? UI_COLOR_WARN : UI_COLOR_OK, 0);
}
