#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Profiles come from /sdcard/nam/*.nam. Their packed weights are cached as
// /sdcard/nam/.cache/<sha256 of the file>.a2l, so later boots skip the JSON, and stay in PSRAM, so
// an upload never waits for the card.

void nam_store_start(void);
// Non-blocking; safe from the LVGL task.
void nam_store_rescan(void);

// NULL if no profile has this CRC32. The pointer stays
// valid until the next rescan. name may be NULL.
const float *nam_store_weights(uint32_t hash, char *name, size_t name_len);

typedef struct {
    bool scanning;
    bool card_ok;
    int accepted, rejected;
    char status[96];
} nam_store_status_t;
void nam_store_status(nam_store_status_t *out);
