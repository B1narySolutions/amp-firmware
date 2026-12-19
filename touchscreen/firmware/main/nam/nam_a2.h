/*
 * Pure C99, no allocation, no ESP-IDF, so the host tests run the exact code the ESP32 runs.
 *
 * Accept/reject decisions follow the Python semantics of seed/scripts/convert_a2.py, including its
 * equality rules (1 == 1.0 == true, dict key order irrelevant, last duplicate key wins).
 *
 * The JSON is walked in place: a TONE3000 A2 container is ~300 KB with ~14,000 numbers, and a DOM
 * would cost megabytes.
 */
#ifndef NAM_A2_H
#define NAM_A2_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "nam_a2_expected.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    NAM_OK = 0,
    NAM_ERR_JSON,
    NAM_ERR_NOT_MODEL,
    NAM_ERR_CONTAINER,     // not exactly one Lite (0.5) submodel
    NAM_ERR_ARCH,          // e.g. LSTM
    NAM_ERR_VERSION,       // e.g. an A1 / standard model
    NAM_ERR_SAMPLE_RATE,   // not 48 kHz
    NAM_ERR_CONFIG,
    NAM_ERR_WEIGHT_COUNT,
    NAM_ERR_WEIGHT_VALUE,
    NAM_ERR_HEAD_SCALE,    // config.head_scale disagrees with the weight stream
    NAM_ERR_TOO_DEEP,
} nam_err_t;

typedef struct {
    float weights[NAM_A2_WEIGHT_COUNT];  // in the engine's packed order
    uint32_t crc32;                      // zlib's, over the packed bytes
    char name[64];                       // metadata.name, or ""
} nam_a2_t;

// json must be NUL-terminated at json[len]: the parser relies on it as a sentinel.
nam_err_t nam_a2_load(const char *json, size_t len, nam_a2_t *out, char *reason, size_t reason_len);

#ifdef __cplusplus
}
#endif
#endif
