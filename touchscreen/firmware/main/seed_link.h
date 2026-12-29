#pragma once
#include <stdbool.h>
#include <stdint.h>

// Nothing here blocks: callers in the LVGL task only copy counters or raise flags.
typedef struct {
    bool     connected;
    uint32_t packets_tx;
    uint32_t packets_rx;
    uint32_t link_errors;        // bad COBS, CRC, length or version
    float    rtt_ms;             // 0 until measured
    char     dsp_fw_version[17];
    uint32_t sample_rate_hz;
    uint16_t block_size;
    float    dsp_cpu_pct;        // of the audio block budget
    char     nam_model[40];
    float    input_peak_dbfs;
    float    output_peak_dbfs;
    uint32_t clip_count;

    bool     peer_mock;          // STATUS and METERS are simulated
    bool     meters_valid;
    bool     status_valid;       // else the DSP and model fields mean nothing
    uint32_t peer_boot_id;
    uint32_t uart_overruns;      // bytes lost in the UART driver before the decoder saw them
    uint32_t snapshots_sent;
    uint16_t snapshot_applied;
    uint32_t dsp_overruns;       // since the Seed's boot
    float    dsp_cpu_peak_pct;
    uint8_t  status_flags;       // SLP_STATUS_*
    uint8_t  active_kind;        // SLP_MODEL_*
    uint8_t  active_builtin;     // AmpId
    uint32_t active_hash;        // CRC32
    bool     battery_valid;
    uint16_t battery_mv;         // the amp's battery; 0 = none connected
    uint8_t  upload_state;       // SEED_UPLOAD_*
    uint8_t  upload_pct;
    uint32_t upload_hash;
    char     upload_note[48];    // the profile's name while running, the reason after a failure
} seed_link_stats_t;

enum { SEED_UPLOAD_NONE, SEED_UPLOAD_RUNNING, SEED_UPLOAD_DONE, SEED_UPLOAD_FAILED };

// Call once, after rig_state holds the boot state.
void seed_link_init(void);

void seed_link_get_stats(seed_link_stats_t *out);
// False if not connected. rtt_ms updates when the reply arrives.
bool seed_link_ping(void);
// Asks the Seed to turn its speaker amp back on after a fault
// (SLP_STATUS_SPEAKER_FAULT). False if not connected.
bool seed_link_reset_speaker(void);
void seed_link_reset_counters(void);
const char *seed_link_transport(void);

// In AmpId order. The version changes whenever the list does.
#define SEED_LINK_MAX_BUILTINS 8
typedef struct {
    uint8_t id;
    char name[25];
} seed_link_builtin_t;
int seed_link_get_builtins(seed_link_builtin_t *out, int max, uint32_t *version);

// Any task. While hidden, every effect but the AMP and the CAB
// is sent to the Seed as off; the rig keeps their settings.
void seed_link_set_effects_hidden(bool hidden);

// Any task. A Seed that stops hearing the repeats turns
// its tuner off and unmutes (SLP_TUNER_TIMEOUT_MS).
void seed_link_set_tuner(bool on, bool mute);
typedef struct {
    bool  connected;
    bool  supported;
    bool  fresh;       // a reading arrived within the last 300 ms
    float freq_hz;     // 0 = no clear pitch
    float level_dbfs;  // input RMS
    uint8_t clarity;   // 0..100
    bool  mock;
    uint32_t seq;      // a new value means a new reading
} seed_link_tuner_t;
void seed_link_get_tuner(seed_link_tuner_t *out);
