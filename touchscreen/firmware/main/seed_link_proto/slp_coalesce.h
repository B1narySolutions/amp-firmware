/*
 * At most one SET_PARAMS frame goes out per interval, carrying only slots whose latest value
 * differs from what was last sent. The first change after a quiet period goes out at once, so a
 * single tap has no added latency.
 */
#ifndef SLP_COALESCE_H
#define SLP_COALESCE_H

#include "seed_link_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SLP_COAL_SLOTS 64

typedef struct {
    uint16_t id[SLP_COAL_SLOTS];
    int16_t value[SLP_COAL_SLOTS];
    int16_t sent[SLP_COAL_SLOTS];
    uint64_t pending;                  // value != sent, or never sent
    uint64_t sent_valid;
    uint32_t interval_ms;
    uint32_t last_take_ms;
    bool taken_once;
} slp_coalescer_t;

void slp_coal_init(slp_coalescer_t *c, uint32_t interval_ms);
// Returns false for an out-of-range slot.
bool slp_coal_set(slp_coalescer_t *c, unsigned slot, uint16_t id, int16_t value);
bool slp_coal_due(const slp_coalescer_t *c, uint32_t now_ms);
// 0 = now; UINT32_MAX if nothing is pending.
uint32_t slp_coal_wait_ms(const slp_coalescer_t *c, uint32_t now_ms);
// Takes up to SLP_MAX_PARAMS slots, lowest first, marks them sent and restarts the interval.
unsigned slp_coal_take(slp_coalescer_t *c, uint32_t now_ms, slp_set_params_t *out);
// For a peer that rebooted: every slot with a value becomes pending again.
void slp_coal_invalidate(slp_coalescer_t *c);
// For after a full snapshot, which carries every value.
void slp_coal_mark_all_sent(slp_coalescer_t *c);

#ifdef __cplusplus
}
#endif
#endif
