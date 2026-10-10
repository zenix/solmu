/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Step 8: Write OTA Verification Public Key to Slot 10.
 * Slot 10 is always writable (even after Data Zone is locked).
 */
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "cryptoauthlib.h"

static int parse_hex(const char *hex, uint8_t *out, size_t max_len)
{
    size_t len = strlen(hex);
    if (len % 2 != 0) return -1;
    if (len / 2 > max_len) return -1;

    for (size_t i = 0; i < len; i += 2) {
        char buf[3] = { hex[i], hex[i+1], '\0' };
        char *endptr;
        long val = strtol(buf, &endptr, 16);
        if (*endptr != '\0') return -1;
        out[i/2] = (uint8_t)val;
    }
    return len / 2;
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(2000));

    printf("\n============================================================\n");
    printf("  Step 8: Write OTA Verification Key to Slot 10\n");
    printf("============================================================\n\n");

    ATCAIfaceCfg cfg = {
        .iface_type = ATCA_I2C_IFACE,
        .devtype    = ATECC608B,
        .atcai2c    = { .address = 0xC0, .bus = 0, .baud = 100000 },
        .wake_delay = 1500,
        .rx_retries = 20,
    };

    ATCA_STATUS s = atcab_init(&cfg);
    if (s != ATCA_SUCCESS) {
        printf("FAILED: atcab_init 0x%02X\n", s);
        return;
    }

    bool config_locked = false;
    atcab_is_locked(LOCK_ZONE_CONFIG, &config_locked);
    if (!config_locked) {
        printf("  Config zone UNLOCKED — run steps 2-3 first.\n");
        goto done;
    }

    /* Read current slot 10 contents */
    uint8_t current[64];
    s = atcab_read_pubkey(10, current);
    if (s == ATCA_SUCCESS) {
        int empty = 1;
        for (int i = 0; i < 64; i++) {
            if (current[i] != 0x00 && current[i] != 0xFF) { empty = 0; break; }
        }
        if (empty) {
            printf("  Slot 10 is currently empty.\n\n");
        } else {
            printf("  Slot 10 already contains a key (will be overwritten).\n\n");
        }
    }

    printf("Please paste the 128-hex-char public key (from generate_ota_key.sh):\n");
    printf("HEX> ");
    fflush(stdout);

    char hex_buf[256];
    int pos = 0;
    while (pos < sizeof(hex_buf) - 1) {
        int c = getchar();
        if (c == EOF) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        if (c == '\n' || c == '\r') {
            if (pos > 0) break;
            continue;
        }
        if (isspace(c)) continue;
        hex_buf[pos++] = (char)c;
    }
    hex_buf[pos] = '\0';
    printf("\n\n");

    uint8_t pubkey[64];
    int len = parse_hex(hex_buf, pubkey, sizeof(pubkey));
    if (len != 64) {
        printf("FAILED: Expected exactly 128 hex chars (64 bytes), got %d chars (%d bytes)\n", pos, len);
        goto done;
    }

    printf("  Writing public key to Slot 10...\n");

    /* atcab_write_pubkey assumes uncompressed X, Y coordinate array of 64 bytes */
    s = atcab_write_pubkey(10, pubkey);
    if (s != ATCA_SUCCESS) {
        printf("FAILED: atcab_write_pubkey 0x%02X\n", s);
        goto done;
    }

    printf("  Write successful! Verifying...\n");

    uint8_t verify[64];
    s = atcab_read_pubkey(10, verify);
    if (s != ATCA_SUCCESS) {
        printf("FAILED: atcab_read_pubkey 0x%02X\n", s);
        goto done;
    }

    if (memcmp(pubkey, verify, 64) != 0) {
        printf("FAILED: Read-back verification mismatch!\n");
        goto done;
    }

    printf("  Verification OK. Slot 10 successfully provisioned.\n");
    printf("\n============================================================\n");
    printf("  You can now run ST069 and ST083 to test firmware OTA!\n");
    printf("============================================================\n");

done:
    atcab_release();
    while (1) vTaskDelay(pdMS_TO_TICKS(10000));
}
