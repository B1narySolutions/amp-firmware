#include "ui_speaker_fault.h"

#include <string.h>
#include "seed_link.h"
#include "seed_link_proto.h"
#include "ui_theme.h"

static lv_obj_t *s_button, *s_button_text, *s_backdrop;

static void set_hidden(lv_obj_t *obj, bool hidden) {
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) == hidden) return;
    if (hidden) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static void open_cb(lv_event_t *e) {
    (void)e;
    lv_obj_move_foreground(s_backdrop);
    set_hidden(s_backdrop, false);
}

static void close_cb(lv_event_t *e) {
    (void)e;
    set_hidden(s_backdrop, true);
}

static void reset_cb(lv_event_t *e) {
    seed_link_reset_speaker();
    close_cb(e);
}

static lv_obj_t *make_button(lv_obj_t *parent, const char *text, lv_color_t color, lv_color_t text_color, lv_event_cb_t cb) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_height(b, 40);
    lv_obj_set_style_bg_color(b, color, 0);
    lv_obj_set_style_radius(b, 9, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, text_color, 0);
    lv_obj_center(l);
    return b;
}

static void build_card(lv_obj_t *screen) {
    s_backdrop = lv_obj_create(screen);
    lv_obj_remove_style_all(s_backdrop);
    lv_obj_set_size(s_backdrop, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_backdrop, UI_COLOR_BACKDROP, 0);
    lv_obj_set_style_bg_opa(s_backdrop, 160, 0);
    lv_obj_add_flag(s_backdrop, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_FLOATING);
    lv_obj_clear_flag(s_backdrop, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_backdrop, close_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *card = lv_obj_create(s_backdrop);
    lv_obj_set_size(card, 520, LV_SIZE_CONTENT);
    lv_obj_center(card);
    lv_obj_set_style_bg_color(card, UI_COLOR_CARD, 0);
    lv_obj_set_style_border_color(card, UI_COLOR_BORDER, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_radius(card, 22, 0);
    lv_obj_set_style_pad_all(card, 24, 0);
    lv_obj_set_style_pad_row(card, 18, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *title = lv_label_create(card);
    lv_label_set_text(title, "Speaker off");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(title, UI_COLOR_TEXT, 0);

    lv_obj_t *text = lv_label_create(card);
    lv_label_set_text(text, "The speaker amp shut itself off. The usual causes are speaker wires touching each other or "
                            "metal, or an overheated board.\n\nCheck the speaker wires before turning it back on. "
                            "It takes about 2 seconds.");
    lv_obj_set_width(text, LV_PCT(100));
    lv_label_set_long_mode(text, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(text, UI_COLOR_TEXT_DIM, 0);

    lv_obj_t *row = lv_obj_create(card);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 12, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    make_button(row, "Leave it off", UI_COLOR_TRACK, UI_COLOR_TEXT, close_cb);
    make_button(row, "Turn speaker on", UI_COLOR_ACCENT, UI_COLOR_ON_ACCENT, reset_cb);
}

void ui_speaker_fault_create(lv_obj_t *bar, lv_obj_t *screen) {
    s_button = make_button(bar, "", UI_COLOR_MUTE, UI_COLOR_ON_ACCENT, open_cb);
    s_button_text = lv_obj_get_child(s_button, 0);
    lv_obj_add_flag(s_button, LV_OBJ_FLAG_HIDDEN);
    build_card(screen);
}

void ui_speaker_fault_refresh(void) {
    seed_link_stats_t s;
    seed_link_get_stats(&s);
    const bool fault = s.connected && s.status_valid && (s.status_flags & SLP_STATUS_SPEAKER_FAULT);
    const char *text = s.peer_mock ? "SPEAKER OFF MOCK" : "SPEAKER OFF";
    if (strcmp(lv_label_get_text(s_button_text), text) != 0) lv_label_set_text(s_button_text, text);
    set_hidden(s_button, !fault);
    if (!fault) set_hidden(s_backdrop, true);
}
