#include "ui_vertical_slider.h"
#include "amp_encoder.h"
#include "ui_effects_data.h"
#include "ui_theme.h"
#include "ui_main.h"
#include "rig_state.h"

static lv_obj_t *s_backdrop;
static lv_obj_t *s_card;
static lv_obj_t *s_label;
static lv_obj_t *s_value_label;
static lv_obj_t *s_slider;
static uint8_t s_target_fx;
static uint8_t s_target_knob;
static bool s_target_aux;   // then the two above mean nothing
static bool s_visible;

static int32_t target_value(void) {
    return s_target_aux ? rig()->aux_volume : g_knob_values[s_target_fx][s_target_knob];
}

static void set_target(int32_t value, rig_src_t src) {
    if (s_target_aux) rig_set_aux_volume(value, src);
    else rig_set_knob(s_target_fx, s_target_knob, value, src);
}

static void set_value_text(int32_t value) {
    char text[16];
    if (s_target_aux) lv_snprintf(text, sizeof(text), "%d%%", (int)value);
    else ui_knob_value_text(s_target_fx, s_target_knob, value, text, sizeof(text));
    lv_label_set_text(s_value_label, text);
}

static void apply_value(int32_t value) {
    value = value < 0 ? 0 : (value > 100 ? 100 : value);
    set_target(value, RIG_SRC_UI);
    set_value_text(value);
    lv_slider_set_value(s_slider, value, LV_ANIM_OFF);
    if (s_target_aux) ui_main_on_aux_changed();
    else ui_main_on_knob_changed(s_target_fx, s_target_knob);
}

static void backdrop_event_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) ui_vertical_slider_hide();
}

static void close_btn_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) ui_vertical_slider_hide();
}

static void slider_value_changed_cb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_VALUE_CHANGED) return;
    apply_value(lv_slider_get_value(s_slider));
}

static void minus_btn_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED)
        apply_value(target_value() - 1);
}

static void plus_btn_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED)
        apply_value(target_value() + 1);
}

void ui_vertical_slider_init(lv_obj_t *screen) {
    s_backdrop = lv_obj_create(screen);
    lv_obj_remove_style_all(s_backdrop);
    lv_obj_set_size(s_backdrop, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_backdrop, UI_COLOR_BACKDROP, 0);
    lv_obj_set_style_bg_opa(s_backdrop, 160, 0);
    lv_obj_add_flag(s_backdrop, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_backdrop, backdrop_event_cb, LV_EVENT_CLICKED, NULL);

    // Sized to fit its content: if that grows, grow the
    // card rather than let the popup scroll under a finger.
    s_card = lv_obj_create(s_backdrop);
    lv_obj_set_size(s_card, 220, 430);
    lv_obj_center(s_card);
    lv_obj_clear_flag(s_card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s_card, UI_COLOR_CARD, 0);
    lv_obj_set_style_radius(s_card, 22, 0);
    lv_obj_set_style_border_width(s_card, 1, 0);
    lv_obj_set_style_border_color(s_card, UI_COLOR_BORDER, 0);
    lv_obj_set_flex_flow(s_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(s_card, 14, 0);
    lv_obj_set_style_pad_ver(s_card, 22, 0);
    lv_obj_set_style_pad_hor(s_card, 16, 0);
    // Clickable with no handler, to absorb taps: LVGL's hit-test otherwise falls through to the
    // card's clickable parent, the backdrop, and closes the popup.
    lv_obj_add_flag(s_card, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *close_btn = lv_button_create(s_card);
    lv_obj_set_size(close_btn, 40, 40);
    // lv_obj_align is ignored inside a flex column.
    lv_obj_add_flag(close_btn, LV_OBJ_FLAG_FLOATING);
    lv_obj_align(close_btn, LV_ALIGN_TOP_RIGHT, 8, -14);
    lv_obj_set_style_bg_opa(close_btn, 0, 0);
    lv_obj_add_event_cb(close_btn, close_btn_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *close_label = lv_label_create(close_btn);
    lv_label_set_text(close_label, LV_SYMBOL_CLOSE);
    lv_obj_center(close_label);

    s_label = lv_label_create(s_card);
    lv_obj_set_style_text_color(s_label, UI_COLOR_TEXT_DIM, 0);
    lv_obj_set_style_text_font(s_label, &lv_font_montserrat_14, 0);

    s_value_label = lv_label_create(s_card);
    lv_obj_set_style_text_font(s_value_label, &lv_font_montserrat_24, 0);

    s_slider = lv_slider_create(s_card);
    lv_slider_set_range(s_slider, 0, 100);
    lv_obj_set_size(s_slider, 58, 220);
    lv_obj_set_style_bg_color(s_slider, UI_COLOR_TRACK, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_slider, UI_COLOR_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_slider, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_border_width(s_slider, 4, LV_PART_KNOB);
    lv_obj_set_style_border_color(s_slider, UI_COLOR_ACCENT, LV_PART_KNOB);
    lv_obj_add_event_cb(s_slider, slider_value_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *btn_row = lv_obj_create(s_card);
    lv_obj_remove_style_all(btn_row);
    lv_obj_set_size(btn_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(btn_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(btn_row, 14, 0);

    lv_obj_t *minus_btn = lv_button_create(btn_row);
    lv_obj_set_size(minus_btn, 44, 44);
    lv_obj_set_style_radius(minus_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(minus_btn, UI_COLOR_DIVIDER, 0);
    lv_obj_add_event_cb(minus_btn, minus_btn_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *minus_label = lv_label_create(minus_btn);
    lv_label_set_text(minus_label, "-");
    lv_obj_center(minus_label);

    lv_obj_t *plus_btn = lv_button_create(btn_row);
    lv_obj_set_size(plus_btn, 44, 44);
    lv_obj_set_style_radius(plus_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(plus_btn, UI_COLOR_DIVIDER, 0);
    lv_obj_add_event_cb(plus_btn, plus_btn_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *plus_label = lv_label_create(plus_btn);
    lv_label_set_text(plus_label, "+");
    lv_obj_center(plus_label);

    lv_obj_t *hint = lv_label_create(s_card);
    lv_label_set_text(hint, "tap outside to close");
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(hint, UI_COLOR_TEXT_MUTED, 0);
}

static void show(const char *label, lv_color_t color) {
    lv_label_set_text(s_label, label);
    set_value_text(target_value());
    lv_obj_set_style_text_color(s_value_label, color, 0);
    lv_slider_set_value(s_slider, target_value(), LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s_slider, color, LV_PART_INDICATOR);
    lv_obj_set_style_border_color(s_slider, color, LV_PART_KNOB);

    lv_obj_clear_flag(s_backdrop, LV_OBJ_FLAG_HIDDEN);
    s_visible = true;
    amp_encoder_set_popup(true);
}

void ui_vertical_slider_show(uint8_t fx_index, uint8_t knob_index) {
    s_target_aux = false;
    s_target_fx = fx_index;
    s_target_knob = knob_index;
    show(ui_knob_label(fx_index, knob_index), g_effects[fx_index].color);
}

void ui_vertical_slider_show_aux(void) {
    s_target_aux = true;
    show("AUX VOLUME", UI_COLOR_ACCENT);
}

void ui_vertical_slider_hide(void) {
    lv_obj_add_flag(s_backdrop, LV_OBJ_FLAG_HIDDEN);
    s_visible = false;
    amp_encoder_set_popup(false);
    if (s_target_aux) ui_main_on_aux_closed();
}

void ui_vertical_slider_turn(int32_t delta) {
    if (s_visible) set_target(target_value() + delta, RIG_SRC_KNOB);
}

void ui_vertical_slider_refresh(void) {
    if (!s_visible) return;
    const int32_t value = target_value();
    set_value_text(value);
    lv_slider_set_value(s_slider, value, LV_ANIM_OFF); // emits no VALUE_CHANGED: no echo
}
