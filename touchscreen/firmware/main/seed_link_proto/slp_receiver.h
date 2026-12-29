/*
 * Call everything from the Seed's main loop, not from the UART DMA callback: that should only copy
 * bytes into a ring buffer that the main loop hands to slp_rx_feed().
 */
#ifndef SLP_RECEIVER_H
#define SLP_RECEIVER_H

#include "seed_link_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    void (*send)(void *ctx, const uint8_t *bytes, size_t len); // may block briefly
    uint32_t (*now_ms)(void *ctx);
    void *ctx;

    uint32_t boot_id;               // random per boot
    const char *fw_version;
    uint32_t sample_rate_hz;
    uint16_t block_size;
    const slp_builtin_t *builtins;  // in AmpId order
    uint8_t builtin_count;
    uint8_t role;                   // 0 means SLP_ROLE_SEED

    // Uploaded models are received into this buffer (at least 7484 bytes for A2-Lite). It is a
    // staging buffer: the next upload overwrites it, so on_select_model must copy the weights
    // into the buffer the engine runs from. NULL = refuse uploads.
    uint8_t *model_buf;
    uint32_t model_buf_size;

    // Called from slp_rx_feed(). Any may be NULL.
    void (*on_param)(void *ctx, uint16_t id, int16_t value);      // UI units, knobs 0..100
    void (*on_fx)(void *ctx, uint8_t fx, bool on, uint8_t model);  // SLP_FX_*
    void (*on_chain)(void *ctx, const uint8_t *fx, uint8_t len);   // CAB is implied last
    void (*on_master)(void *ctx, uint8_t volume, bool muted);      // mute must apply at once
    // weights: the received model when m->kind is SLP_MODEL_UPLOADED and it was stored with
    // that CRC32; NULL if the Seed doesn't hold it: keep the current model, and the ESP32
    // selects it again once it has uploaded it.
    void (*on_select_model)(void *ctx, const slp_select_model_t *m, const uint8_t *weights);
    void (*on_link)(void *ctx, bool up);
    void (*on_reset_speaker)(void *ctx);
#ifdef SLP_RX_TUNER
    // Repeated each second while the tuner page is open.
    void (*on_tuner)(void *ctx, bool on, bool mute);
#endif
} slp_rx_config_t;

typedef struct {
    slp_rx_config_t cfg;
    slp_decoder_t dec;
    uint8_t seq;
    bool peer_heard, peer_known;
    uint32_t peer_boot_id;
    uint32_t last_rx_ms, next_hello_ms, next_heartbeat_ms;
    bool in_snapshot;
    uint16_t snap_id, applied_snapshot;
    uint8_t snap_frames;
    bool up_active;
    uint8_t up_transfer;
    uint32_t up_size, up_crc;
    bool stored_valid;
    uint32_t stored_hash;
} slp_receiver_t;

void slp_rx_init(slp_receiver_t *r, const slp_rx_config_t *cfg);
void slp_rx_feed(slp_receiver_t *r, const uint8_t *data, size_t len);
// Call on every main-loop pass.
void slp_rx_poll(slp_receiver_t *r);
// STATUS at about 2 Hz, METERS at about 30 Hz. applied_snapshot_id
// is filled in from the receiver's own record.
void slp_rx_send_status(slp_receiver_t *r, const slp_status_t *st);
void slp_rx_send_meters(slp_receiver_t *r, const slp_meters_t *m);
// About 20 times a second while the tuner is on.
void slp_rx_send_tuner(slp_receiver_t *r, const slp_tuner_t *m);
// Every SLP_BATTERY_PERIOD_MS.
void slp_rx_send_battery(slp_receiver_t *r, const slp_battery_t *m);
void slp_rx_send_log(slp_receiver_t *r, const char *text);
bool slp_rx_link_up(const slp_receiver_t *r);

#ifdef __cplusplus
}
#endif
#endif
