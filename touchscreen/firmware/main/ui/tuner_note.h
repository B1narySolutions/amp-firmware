#pragma once
// Free of LVGL, so the host tests can run it.
//
// The median of the last five readings means one stray reading (a pick's attack runs a few cents
// sharp) never moves the needle. A reading more than 70 cents from it starts a new note at once, so
// moving to the next string doesn't drag through the old one.
#include <stdbool.h>
#include <stdint.h>

#define TUNER_A4_HZ       440.0f
#define TUNER_HISTORY     5
#define TUNER_HOLD_MS     600
#define TUNER_STALE_MS    250   // readings come every 50 ms: five missed means the string has faded
#define TUNER_IN_TUNE_CENTS 3.0f  // the green zone: +-3 cents, as most clip-on and pedal tuners

typedef struct {
    float hist[TUNER_HISTORY];
    int n, pos;
    float cents_shown;
    int midi_shown;
    bool showing;
    uint32_t last_ms;
} tuner_smooth_t;

typedef struct {
    bool note;
    int midi;          // 69 = A4
    const char *name;
    int octave;        // scientific pitch notation: the low E string is E2
    float cents;       // eased, -50 .. +50
    float hz;          // the median reading
    bool in_tune;
    bool held;         // no reading for TUNER_STALE_MS
} tuner_view_t;

// hz must be > 0.
int tuner_nearest(float hz, float *cents);
const char *tuner_note_name(int midi);
int tuner_note_octave(int midi);

void tuner_smooth_reset(tuner_smooth_t *s);
// hz is 0 when there is no pitch.
void tuner_smooth_feed(tuner_smooth_t *s, float hz, uint32_t now_ms, tuner_view_t *out);
// Between readings: only the hold timeout runs.
void tuner_smooth_view(const tuner_smooth_t *s, uint32_t now_ms, tuner_view_t *out);
