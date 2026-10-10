/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * ble_decoders.h -- Pluggable BLE advertisement decoder interface.
 *
 * Each decoder handles a specific BT SIG manufacturer ID and parses
 * the manufacturer-specific data from a BLE advertisement into a JSON
 * payload string.  Decoders are pure C data parsers with no NimBLE
 * dependencies, making them independently unit-testable.
 */

#pragma once

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Decoder function prototype.
 *
 * @param mfr_data   Manufacturer-specific data (after the 2-byte company ID).
 * @param mfr_len    Length of mfr_data in bytes.
 * @param rssi       RSSI of the advertisement (dBm).
 * @param out_buf    Output buffer for the JSON payload string.
 * @param out_size   Size of out_buf.
 * @return           Number of bytes written (excluding NUL), or -1 on error.
 */
typedef int (*ble_decoder_fn_t)(const uint8_t *mfr_data, size_t mfr_len,
                                int8_t rssi,
                                char *out_buf, size_t out_size);

/**
 * Static decoder table entry.
 */
typedef struct {
    uint16_t          company_id;   /**< BT SIG company ID (little-endian) */
    const char       *name;         /**< Human-readable decoder name */
    ble_decoder_fn_t  decode;       /**< Decoder function */
} ble_decoder_entry_t;

/**
 * Look up a decoder by company ID and invoke it.
 *
 * @param company_id  BT SIG manufacturer company ID.
 * @param mfr_data    Manufacturer data after the company ID bytes.
 * @param mfr_len     Length of mfr_data.
 * @param rssi        RSSI of the advertisement.
 * @param out_buf     Output buffer for JSON payload.
 * @param out_size    Size of out_buf.
 * @return            Bytes written (excl. NUL), 0 if no decoder matched,
 *                    or -1 on decode error.
 */
int ble_decoder_decode(uint16_t company_id,
                       const uint8_t *mfr_data, size_t mfr_len,
                       int8_t rssi,
                       char *out_buf, size_t out_size);

/* ------------------------------------------------------------------ */
/* Individual decoders (for direct testing)                            */
/* ------------------------------------------------------------------ */

/**
 * RuuviTag Data Format 5 (RAWv2) decoder.
 * Expects 24 bytes of manufacturer data (after company ID 0x0499).
 */
int ble_decode_ruuvitag_df5(const uint8_t *mfr_data, size_t mfr_len,
                            int8_t rssi,
                            char *out_buf, size_t out_size);

#ifdef __cplusplus
}
#endif
