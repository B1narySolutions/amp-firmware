#pragma once
#include <stdbool.h>
#include <stdint.h>

// The Seed's built-in amps first (AmpId order), then
// the SD card's profiles. Readable from any task.

#define AMP_MODELS_MAX_SD 24

typedef struct {
    char name[40];
    char desc[72];
    bool builtin;
    uint8_t builtin_id;     // the Seed's AmpId
    uint32_t sd_hash;       // CRC32 of the packed weights
    bool rejected;          // can't run on the Seed; desc says why
    char file[48];
} amp_model_t;

// Call once, before anything else.
void amp_models_init(void);

int amp_models_count(void);
int amp_models_builtin_count(void);
bool amp_models_get(int index, amp_model_t *out);
// Returns -1 if there is none.
int amp_models_find_sd(uint32_t hash);
// Changes whenever the list or a name does.
uint32_t amp_models_version(void);

void amp_models_sync_from_seed(void);
void amp_models_set_sd(const amp_model_t *list, int count);
