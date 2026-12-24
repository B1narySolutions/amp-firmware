#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "ui_effects_data.h"

// The setters can be called from any task. rig() is for the LVGL task; other tasks take a
// consistent copy with rig_get_full(). Only rig_state writes g_knob_values.

typedef enum {
    RIG_SRC_UI,
    RIG_SRC_PRESET,
    RIG_SRC_BOOT,
    RIG_SRC_KNOB,
    RIG_SRC_SD,
    RIG_SRC_COUNT,
} rig_src_t;

enum {
    RIG_DIRTY_CHAIN    = 1u << 0,
    RIG_DIRTY_FX       = 1u << 1,
    RIG_DIRTY_PARAMS   = 1u << 2,
    RIG_DIRTY_MASTER   = 1u << 3,
    RIG_DIRTY_MUTE_NOW = 1u << 4,  // send at once, never wait for coalescing
    RIG_DIRTY_SNAPSHOT = 1u << 5,
    RIG_DIRTY_AUX      = 1u << 6,
};

typedef struct {
    uint8_t chain[UI_CHAIN_MAX];       // in processing order; CAB is implied last
    uint8_t chain_len;
    bool on[UI_EFFECT_COUNT];          // CAB is always on
    uint8_t model[UI_EFFECT_COUNT];    // index into g_effects[fx].models
    int32_t master_volume;             // 0..100, kept while muted so un-muting restores it
    bool muted;
    int32_t aux_volume;                // 0..100; the player's setting, not part of a preset
    // Non-zero: the CRC32 of an SD amp profile's packed weights, which replaces model[FX_AMP]. A
    // hash, not a list index, so it survives SD rescans and reboots.
    uint32_t amp_sd_hash;
} rig_t;

typedef struct {
    rig_t r;
    int32_t knobs[UI_EFFECT_COUNT][UI_MAX_KNOBS];
} rig_full_t;

const rig_t *rig(void);
void rig_get_full(rig_full_t *out);

// The setters return whether the value changed.
bool rig_set_knob(uint8_t fx, uint8_t knob, int32_t value, rig_src_t src);
bool rig_set_fx_on(uint8_t fx, bool on, rig_src_t src);
// values (may be NULL) are the knob values the model brings. For the AMP this clears amp_sd_hash.
bool rig_set_model(uint8_t fx, uint8_t model, const int8_t *values, rig_src_t src);
bool rig_set_chain(const uint8_t *chain, uint8_t len, rig_src_t src);
// 0 goes back to the built-in in model[FX_AMP].
bool rig_set_amp_sd(uint32_t hash, rig_src_t src);
bool rig_set_master_volume(int32_t volume, rig_src_t src);
bool rig_set_muted(bool muted, rig_src_t src);
bool rig_set_aux_volume(int32_t volume, rig_src_t src);
// Asks for exactly one snapshot.
void rig_replace(const rig_full_t *full, rig_src_t src);

// Link task only. Clears what it returns. Bit (fx *
// UI_MAX_KNOBS + knob) of *knob_mask is a changed knob.
uint32_t rig_take_dirty(uint64_t *knob_mask);
// Called from the changing task, so it must not block. NULL = nobody.
void rig_set_notify(void (*fn)(void));

// Only for RIG_SRC_KNOB and RIG_SRC_SD changes, from the changing task. It must not block or call
// LVGL: record the change and let the LVGL task apply it.
typedef void (*rig_observer_t)(uint32_t dirty, rig_src_t src);
void rig_set_observer(rig_observer_t cb);

// "amp.gain" style: the key the wire parameter table uses.
void rig_knob_name(uint8_t fx, uint8_t knob, char *buf, size_t len);

void rig_init(void);
