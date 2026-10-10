/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * test_ble_decoders.c -- Unit tests for BLE advertisement decoders.
 *
 * Tests cover:
 *   - RuuviTag DF5: typical sensor values
 *   - RuuviTag DF5: negative temperature
 *   - RuuviTag DF5: invalid sentinel values are omitted
 *   - RuuviTag DF5: short payload rejected
 *   - RuuviTag DF5: wrong data format byte rejected
 *   - Dispatch: unknown manufacturer ID returns 0
 *   - Dispatch: RuuviTag company ID dispatches correctly
 */

#include "unity.h"
#include "ble_decoders.h"
#include <string.h>
#include <math.h>

/* ------------------------------------------------------------------ */
/* Helper: build a RuuviTag DF5 24-byte payload                        */
/* ------------------------------------------------------------------ */

static void build_df5(uint8_t *buf,
                      int16_t temp, uint16_t humid, uint16_t press,
                      int16_t ax, int16_t ay, int16_t az,
                      uint16_t batt_tx, uint8_t move, uint16_t seq)
{
    buf[0] = 0x05; /* data format */
    buf[1] = (uint8_t)(temp >> 8);
    buf[2] = (uint8_t)(temp & 0xFF);
    buf[3] = (uint8_t)(humid >> 8);
    buf[4] = (uint8_t)(humid & 0xFF);
    buf[5] = (uint8_t)(press >> 8);
    buf[6] = (uint8_t)(press & 0xFF);
    buf[7] = (uint8_t)(ax >> 8);
    buf[8] = (uint8_t)(ax & 0xFF);
    buf[9] = (uint8_t)(ay >> 8);
    buf[10] = (uint8_t)(ay & 0xFF);
    buf[11] = (uint8_t)(az >> 8);
    buf[12] = (uint8_t)(az & 0xFF);
    buf[13] = (uint8_t)(batt_tx >> 8);
    buf[14] = (uint8_t)(batt_tx & 0xFF);
    buf[15] = move;
    buf[16] = (uint8_t)(seq >> 8);
    buf[17] = (uint8_t)(seq & 0xFF);
    /* bytes 18-23: MAC address (zeroed) */
    memset(&buf[18], 0, 6);
}

/* ================================================================== */
/* RuuviTag DF5 direct decoder tests                                   */
/* ================================================================== */

TEST_CASE("ruuvi_df5: typical sensor values", "[ble_decoders]")
{
    /*
     * Temperature: 24.30 °C → 24.30 / 0.005 = 4860 = 0x12FC
     * Humidity:    53.49 %  → 53.49 / 0.0025 = 21396 = 0x5394
     * Pressure:    1005.44 hPa → (100544 - 50000) = 50544 = 0xC570
     * Accel X:     4 mG → 0x0004
     * Accel Y:     -4 mG → 0xFFFC
     * Accel Z:     1036 mG → 0x040C
     * Battery:     2977 mV → (2977 - 1600) = 1377 → batt_bits = 1377 << 5
     * TX power:    4 dBm → (4 + 40) / 2 = 22 → tx_bits = 22
     * batt_tx:     (1377 << 5) | 22 = 44066 = 0xAC22... let me calc
     *   Actually: batt_tx = ((battery_mV - 1600) << 5) | ((tx_dBm + 40) / 2)
     *   = (1377 << 5) | 22 = 44064 + 22 = 0xAC36
     *   Wait: 1377 << 5 = 44064. 44064 | 22 = 44086 (0xAC36)
     * Movement:    66
     * Sequence:    205
     */
    uint8_t buf[24];
    /* Use simpler values for a cleaner test */
    /* temp=4860 (24.30°C), humid=21396 (53.49%), press=50544 (1005.44hPa) */
    /* ax=4, ay=-4, az=1036 */
    /* battery=2977mV: raw_batt_bits = 2977-1600 = 1377 */
    /* tx_power=4dBm: raw_tx_bits = (4+40)/2 = 22 */
    /* batt_tx = (1377 << 5) | 22 = 44086 */
    build_df5(buf,
              4860, 21396, 50544,      /* temp, humid, press */
              4, -4, 1036,             /* ax, ay, az */
              44086, 66, 205);         /* batt_tx, move, seq */

    char out[512];
    int ret = ble_decode_ruuvitag_df5(buf, 24, -67, out, sizeof(out));
    TEST_ASSERT_GREATER_THAN(0, ret);

    /* Verify key fields are present */
    TEST_ASSERT_NOT_NULL(strstr(out, "\"type\":\"ruuvitag\""));
    TEST_ASSERT_NOT_NULL(strstr(out, "\"format\":5"));
    TEST_ASSERT_NOT_NULL(strstr(out, "\"temperature\":24.30"));
    TEST_ASSERT_NOT_NULL(strstr(out, "\"humidity\":53.49"));
    TEST_ASSERT_NOT_NULL(strstr(out, "\"acc_x\":4"));
    TEST_ASSERT_NOT_NULL(strstr(out, "\"acc_y\":-4"));
    TEST_ASSERT_NOT_NULL(strstr(out, "\"acc_z\":1036"));
    TEST_ASSERT_NOT_NULL(strstr(out, "\"movement\":66"));
    TEST_ASSERT_NOT_NULL(strstr(out, "\"sequence\":205"));
    TEST_ASSERT_NOT_NULL(strstr(out, "\"rssi\":-67"));
}

TEST_CASE("ruuvi_df5: negative temperature", "[ble_decoders]")
{
    /* Temperature: -1.69 °C → -1.69 / 0.005 = -338 = 0xFEAE (signed) */
    uint8_t buf[24];
    int16_t raw_temp = -338;
    build_df5(buf,
              raw_temp, 21396, 50544,
              0, 0, 1000,
              44086, 10, 100);

    char out[512];
    int ret = ble_decode_ruuvitag_df5(buf, 24, -50, out, sizeof(out));
    TEST_ASSERT_GREATER_THAN(0, ret);
    TEST_ASSERT_NOT_NULL(strstr(out, "\"temperature\":-1.69"));
}

TEST_CASE("ruuvi_df5: invalid sentinel values omitted", "[ble_decoders]")
{
    /* All fields set to their invalid sentinel values */
    uint8_t buf[24];
    /* temp=0x8000, humid=0xFFFF, press=0xFFFF, ax/ay/az=0x8000 */
    /* batt_tx: batt=0x07FF (11-bit max), tx=0x1F (5-bit max) */
    /*   batt_tx = (0x07FF << 5) | 0x1F = 0xFFFF */
    /* move=0xFF, seq=0xFFFF */
    build_df5(buf,
              (int16_t)0x8000, 0xFFFF, 0xFFFF,
              (int16_t)0x8000, (int16_t)0x8000, (int16_t)0x8000,
              0xFFFF, 0xFF, 0xFFFF);

    char out[512];
    int ret = ble_decode_ruuvitag_df5(buf, 24, -80, out, sizeof(out));
    TEST_ASSERT_GREATER_THAN(0, ret);

    /* Only type, format, and rssi should be present */
    TEST_ASSERT_NOT_NULL(strstr(out, "\"type\":\"ruuvitag\""));
    TEST_ASSERT_NOT_NULL(strstr(out, "\"format\":5"));
    TEST_ASSERT_NOT_NULL(strstr(out, "\"rssi\":-80"));

    /* All sensor fields should be absent */
    TEST_ASSERT_NULL(strstr(out, "\"temperature\""));
    TEST_ASSERT_NULL(strstr(out, "\"humidity\""));
    TEST_ASSERT_NULL(strstr(out, "\"pressure\""));
    TEST_ASSERT_NULL(strstr(out, "\"acc_x\""));
    TEST_ASSERT_NULL(strstr(out, "\"acc_y\""));
    TEST_ASSERT_NULL(strstr(out, "\"acc_z\""));
    TEST_ASSERT_NULL(strstr(out, "\"battery\""));
    TEST_ASSERT_NULL(strstr(out, "\"tx_power\""));
    TEST_ASSERT_NULL(strstr(out, "\"movement\""));
    TEST_ASSERT_NULL(strstr(out, "\"sequence\""));
}

TEST_CASE("ruuvi_df5: short payload rejected", "[ble_decoders]")
{
    uint8_t buf[24];
    build_df5(buf, 4860, 21396, 50544, 0, 0, 1000, 44086, 10, 100);

    char out[512];
    /* Only 23 bytes — one short */
    int ret = ble_decode_ruuvitag_df5(buf, 23, -50, out, sizeof(out));
    TEST_ASSERT_EQUAL(-1, ret);

    /* Zero-length payload */
    ret = ble_decode_ruuvitag_df5(buf, 0, -50, out, sizeof(out));
    TEST_ASSERT_EQUAL(-1, ret);
}

TEST_CASE("ruuvi_df5: wrong data format byte rejected", "[ble_decoders]")
{
    uint8_t buf[24];
    build_df5(buf, 4860, 21396, 50544, 0, 0, 1000, 44086, 10, 100);

    /* Change format byte from 0x05 to 0x03 */
    buf[0] = 0x03;

    char out[512];
    int ret = ble_decode_ruuvitag_df5(buf, 24, -50, out, sizeof(out));
    TEST_ASSERT_EQUAL(-1, ret);
}

TEST_CASE("ruuvi_df5: NULL input rejected", "[ble_decoders]")
{
    char out[512];
    int ret = ble_decode_ruuvitag_df5(NULL, 24, -50, out, sizeof(out));
    TEST_ASSERT_EQUAL(-1, ret);
}

/* ================================================================== */
/* Dispatch table tests                                                */
/* ================================================================== */

TEST_CASE("ble_decoder_decode: unknown manufacturer returns 0", "[ble_decoders]")
{
    uint8_t dummy[24] = {0};
    char out[256];
    int ret = ble_decoder_decode(0x1234, dummy, sizeof(dummy), -50,
                                 out, sizeof(out));
    TEST_ASSERT_EQUAL(0, ret);
}

TEST_CASE("ble_decoder_decode: RuuviTag company ID dispatches correctly", "[ble_decoders]")
{
    uint8_t buf[24];
    build_df5(buf, 4860, 21396, 50544, 0, 0, 1000, 44086, 10, 100);

    char out[512];
    int ret = ble_decoder_decode(0x0499, buf, sizeof(buf), -55,
                                  out, sizeof(out));
    TEST_ASSERT_GREATER_THAN(0, ret);
    TEST_ASSERT_NOT_NULL(strstr(out, "\"type\":\"ruuvitag\""));
    TEST_ASSERT_NOT_NULL(strstr(out, "\"rssi\":-55"));
}
