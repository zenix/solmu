/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * ble_decoders.c -- BLE advertisement decoder dispatch table
 *                   and RuuviTag Data Format 5 (RAWv2) decoder.
 *
 * The decoder layer is pure C data parsing with no BLE dependencies.
 */

#include "ble_decoders.h"
#include <stdio.h>
#include <string.h>

/* ================================================================== */
/* RuuviTag DF5 (RAWv2) — 24 bytes after company ID 0x0499            */
/*                                                                      */
/* Byte layout:                                                         */
/*   [0]      Data format (0x05)                                        */
/*   [1..2]   Temperature (signed, 0.005 °C per unit)                   */
/*   [3..4]   Humidity    (unsigned, 0.0025 % per unit)                 */
/*   [5..6]   Pressure    (unsigned, + 50000, 1 Pa per unit)            */
/*   [7..8]   Accel X     (signed, mG)                                  */
/*   [9..10]  Accel Y     (signed, mG)                                  */
/*   [11..12] Accel Z     (signed, mG)                                  */
/*   [13..14] Battery+TX  (11 bits battery mV + 5 bits TX power)        */
/*   [15]     Movement counter                                          */
/*   [16..17] Sequence number                                           */
/*   [18..23] MAC address (6 bytes, not parsed into JSON)               */
/*                                                                      */
/* Invalid sentinel values (per RuuviTag spec):                         */
/*   Temperature  = 0x8000                                              */
/*   Humidity     = 0xFFFF                                              */
/*   Pressure     = 0xFFFF                                              */
/*   Accel X/Y/Z  = 0x8000                                              */
/*   Battery      = 0x07FF (11-bit max)                                 */
/*   TX power     = 0x1F   (5-bit max)                                  */
/*   Movement     = 0xFF                                                */
/*   Sequence     = 0xFFFF                                              */
/* ================================================================== */

#define RUUVI_DF5_LEN         24
#define RUUVI_DF5_FORMAT      0x05

#define RUUVI_INVALID_TEMP    ((int16_t)0x8000)
#define RUUVI_INVALID_HUMID   0xFFFFu
#define RUUVI_INVALID_PRESS   0xFFFFu
#define RUUVI_INVALID_ACCEL   ((int16_t)0x8000)
#define RUUVI_INVALID_BATT    0x07FFu
#define RUUVI_INVALID_TX      0x1Fu
#define RUUVI_INVALID_MOVE    0xFFu
#define RUUVI_INVALID_SEQ     0xFFFFu

static inline int16_t read_i16_be(const uint8_t *p)
{
    return (int16_t)((uint16_t)p[0] << 8 | p[1]);
}

static inline uint16_t read_u16_be(const uint8_t *p)
{
    return (uint16_t)(p[0] << 8 | p[1]);
}

int ble_decode_ruuvitag_df5(const uint8_t *mfr_data, size_t mfr_len,
                            int8_t rssi,
                            char *out_buf, size_t out_size)
{
    if (!mfr_data || mfr_len < RUUVI_DF5_LEN || !out_buf || out_size < 8) {
        return -1;
    }

    if (mfr_data[0] != RUUVI_DF5_FORMAT) {
        return -1;
    }

    int16_t  raw_temp  = read_i16_be(&mfr_data[1]);
    uint16_t raw_humid = read_u16_be(&mfr_data[3]);
    uint16_t raw_press = read_u16_be(&mfr_data[5]);
    int16_t  raw_ax    = read_i16_be(&mfr_data[7]);
    int16_t  raw_ay    = read_i16_be(&mfr_data[9]);
    int16_t  raw_az    = read_i16_be(&mfr_data[11]);
    uint16_t batt_tx   = read_u16_be(&mfr_data[13]);
    uint8_t  raw_move  = mfr_data[15];
    uint16_t raw_seq   = read_u16_be(&mfr_data[16]);

    uint16_t raw_batt = (batt_tx >> 5) + 1600;
    int8_t   raw_txpw = (int8_t)((batt_tx & 0x1F) * 2 - 40);

    /* Build JSON incrementally */
    int pos = 0;
    int n;

    n = snprintf(out_buf + pos, out_size - pos,
                 "{\"type\":\"ruuvitag\",\"format\":5");
    if (n < 0) return -1;
    pos += n;

    if (raw_temp != RUUVI_INVALID_TEMP) {
        n = snprintf(out_buf + pos, out_size - pos,
                     ",\"temperature\":%.2f", raw_temp * 0.005);
        if (n < 0) return -1;
        pos += n;
    }

    if (raw_humid != RUUVI_INVALID_HUMID) {
        n = snprintf(out_buf + pos, out_size - pos,
                     ",\"humidity\":%.2f", raw_humid * 0.0025);
        if (n < 0) return -1;
        pos += n;
    }

    if (raw_press != RUUVI_INVALID_PRESS) {
        n = snprintf(out_buf + pos, out_size - pos,
                     ",\"pressure\":%.2f", (raw_press + 50000) / 100.0);
        if (n < 0) return -1;
        pos += n;
    }

    if (raw_ax != RUUVI_INVALID_ACCEL) {
        n = snprintf(out_buf + pos, out_size - pos,
                     ",\"acc_x\":%d", (int)raw_ax);
        if (n < 0) return -1;
        pos += n;
    }

    if (raw_ay != RUUVI_INVALID_ACCEL) {
        n = snprintf(out_buf + pos, out_size - pos,
                     ",\"acc_y\":%d", (int)raw_ay);
        if (n < 0) return -1;
        pos += n;
    }

    if (raw_az != RUUVI_INVALID_ACCEL) {
        n = snprintf(out_buf + pos, out_size - pos,
                     ",\"acc_z\":%d", (int)raw_az);
        if (n < 0) return -1;
        pos += n;
    }

    if ((batt_tx >> 5) != RUUVI_INVALID_BATT) {
        n = snprintf(out_buf + pos, out_size - pos,
                     ",\"battery\":%u", (unsigned)raw_batt);
        if (n < 0) return -1;
        pos += n;
    }

    if ((batt_tx & 0x1F) != RUUVI_INVALID_TX) {
        n = snprintf(out_buf + pos, out_size - pos,
                     ",\"tx_power\":%d", (int)raw_txpw);
        if (n < 0) return -1;
        pos += n;
    }

    if (raw_move != RUUVI_INVALID_MOVE) {
        n = snprintf(out_buf + pos, out_size - pos,
                     ",\"movement\":%u", (unsigned)raw_move);
        if (n < 0) return -1;
        pos += n;
    }

    if (raw_seq != RUUVI_INVALID_SEQ) {
        n = snprintf(out_buf + pos, out_size - pos,
                     ",\"sequence\":%u", (unsigned)raw_seq);
        if (n < 0) return -1;
        pos += n;
    }

    n = snprintf(out_buf + pos, out_size - pos,
                 ",\"rssi\":%d}", (int)rssi);
    if (n < 0) return -1;
    pos += n;

    return pos;
}

/* ================================================================== */
/* Decoder dispatch table                                              */
/* ================================================================== */

static const ble_decoder_entry_t s_decoders[] = {
    { .company_id = 0x0499, .name = "ruuvitag", .decode = ble_decode_ruuvitag_df5 },
    /* Add new decoders here */
};

#define DECODER_COUNT (sizeof(s_decoders) / sizeof(s_decoders[0]))

int ble_decoder_decode(uint16_t company_id,
                       const uint8_t *mfr_data, size_t mfr_len,
                       int8_t rssi,
                       char *out_buf, size_t out_size)
{
    for (size_t i = 0; i < DECODER_COUNT; i++) {
        if (s_decoders[i].company_id == company_id) {
            return s_decoders[i].decode(mfr_data, mfr_len, rssi,
                                        out_buf, out_size);
        }
    }
    return 0; /* No decoder matched */
}
