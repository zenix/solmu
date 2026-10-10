/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Step 7: Write an X.509 device certificate (DER) to ATECC608B slot 8.
 * Slot 8 is always-writable, so this can be re-run anytime — even after
 * the data zone is locked.
 *
 * Usage:
 *   1. Flash this firmware and open the serial monitor.
 *   2. Paste the DER certificate as a hex string (e.g. "3082...").
 *   3. Press Enter.  The firmware writes it to slot 8, then reads it back
 *      and compares.
 *
 * Also prints the slot 0 public key so you can generate the certificate
 * externally (openssl, step-ca, etc.) before pasting it here. */
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "cryptoauthlib.h"

static const char *TAG = "step7";

/* ATECC608B slot 8: 416 bytes max (13 blocks of 32 bytes) */
#define SLOT8_MAX_BYTES  416
#define BLOCK_SIZE       32

static void print_hex(const char *label, const uint8_t *data, size_t len)
{
    printf("%s", label);
    for (size_t i = 0; i < len; i++) printf("%02X%s", data[i], i < len - 1 ? " " : "");
    printf("\n");
}

/* Read a line from serial (blocking).  Returns length excluding '\0'. */
static int read_line(char *buf, size_t size)
{
    int idx = 0;
    while (idx < (int)size - 1) {
        int c = getchar();
        if (c == EOF) { vTaskDelay(pdMS_TO_TICKS(10)); continue; }
        if (c == '\n' || c == '\r') {
            if (idx == 0) continue;          /* skip leading CR/LF */
            putchar('\n'); fflush(stdout);
            break;
        }
        putchar(c); fflush(stdout);
        buf[idx++] = (char)c;
    }
    buf[idx] = '\0';
    return idx;
}

/* Decode a hex string into bytes.  Returns decoded length, or -1 on error. */
static int hex_decode(const char *hex, uint8_t *out, size_t out_max)
{
    size_t hlen = strlen(hex);
    /* Skip optional spaces / separators */
    int n = 0;
    for (size_t i = 0; i < hlen; ) {
        /* Skip whitespace and common separators */
        while (i < hlen && (hex[i] == ' ' || hex[i] == ':' || hex[i] == '-'))
            i++;
        if (i >= hlen) break;
        if (i + 1 >= hlen) return -1;          /* odd trailing nibble */
        if ((size_t)n >= out_max) return -1;    /* overflow */

        char hi = hex[i], lo = hex[i + 1];
        if (!isxdigit((unsigned char)hi) || !isxdigit((unsigned char)lo))
            return -1;

        unsigned int byte;
        char tmp[3] = { hi, lo, '\0' };
        sscanf(tmp, "%x", &byte);
        out[n++] = (uint8_t)byte;
        i += 2;
    }
    return n;
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(2000));

    printf("\n============================================================\n");
    printf("  Step 7: Write Device Certificate to Slot 8\n");
    printf("============================================================\n\n");

    ATCAIfaceCfg cfg = {
        .iface_type = ATCA_I2C_IFACE,
        .devtype    = ATECC608B,
        .atcai2c    = { .address = 0xC0, .bus = 0, .baud = 100000 },
        .wake_delay = 1500,
        .rx_retries = 20,
    };

    ATCA_STATUS s = atcab_init(&cfg);
    if (s != ATCA_SUCCESS) { printf("FAILED: atcab_init 0x%02X\n", s); return; }

    bool config_locked = false, data_locked = false;
    atcab_is_locked(LOCK_ZONE_CONFIG, &config_locked);
    atcab_is_locked(LOCK_ZONE_DATA, &data_locked);

    if (!config_locked) {
        printf("  Config zone UNLOCKED — run steps 2-3 first.\n");
        goto done;
    }

    /* Print slot 0 public key so user can generate the certificate */
    uint8_t pubkey[64];
    s = atcab_get_pubkey(0, pubkey);
    if (s == ATCA_SUCCESS) {
        printf("  Slot 0 public key (use this to generate your certificate):\n");
        printf("    X: ");
        for (int i = 0; i < 32; i++) printf("%02X", pubkey[i]);
        printf("\n    Y: ");
        for (int i = 32; i < 64; i++) printf("%02X", pubkey[i]);
        printf("\n\n");
    } else {
        printf("  Warning: could not read slot 0 pubkey (0x%02X).\n", s);
        printf("  (This is OK if you have the key from step 4 output.)\n\n");
    }

    /* Read current slot 8 contents */
    printf("  Current slot 8 (first 32 bytes): ");
    uint8_t peek[32];
    s = atcab_read_zone(ATCA_ZONE_DATA, 8, 0, 0, peek, 32);
    if (s == ATCA_SUCCESS) {
        int empty = 1;
        for (int i = 0; i < 32; i++) { if (peek[i] != 0x00 && peek[i] != 0xFF) { empty = 0; break; } }
        if (empty) printf("(empty)\n");
        else print_hex("", peek, 32);
    } else {
        printf("(read error 0x%02X)\n", s);
    }

    printf("\n  Paste DER certificate as hex (max %d bytes = %d hex chars).\n",
           SLOT8_MAX_BYTES, SLOT8_MAX_BYTES * 2);
    printf("  Example: 3082016A30820111A003020102...\n");
    printf("  Press Enter when done.\n\n");
    printf("  HEX> ");
    fflush(stdout);

    /* Read hex input — allow up to 416*2 + some separators */
    char hexbuf[SLOT8_MAX_BYTES * 3 + 64];
    int len = read_line(hexbuf, sizeof(hexbuf));
    if (len == 0) {
        printf("  No input. Aborted.\n");
        goto done;
    }

    uint8_t cert[SLOT8_MAX_BYTES];
    int cert_len = hex_decode(hexbuf, cert, SLOT8_MAX_BYTES);
    if (cert_len <= 0) {
        printf("  Invalid hex input. Aborted.\n");
        goto done;
    }

    printf("\n  Decoded %d bytes of DER certificate.\n", cert_len);

    /* Basic DER sanity check: must start with SEQUENCE tag (0x30) */
    if (cert[0] != 0x30) {
        printf("  Warning: first byte is 0x%02X, expected 0x30 (SEQUENCE).\n", cert[0]);
        printf("  This may not be a valid DER certificate.\n");
    }

    /* Pad to full 32-byte block boundary (zeros) */
    int padded_len = cert_len;
    if (padded_len % BLOCK_SIZE != 0)
        padded_len = ((padded_len / BLOCK_SIZE) + 1) * BLOCK_SIZE;
    if (padded_len > SLOT8_MAX_BYTES) {
        printf("  Certificate too large (%d bytes, max %d).\n", cert_len, SLOT8_MAX_BYTES);
        goto done;
    }
    memset(&cert[cert_len], 0, padded_len - cert_len);

    /* Write 32-byte blocks to slot 8 */
    int num_blocks = padded_len / BLOCK_SIZE;
    printf("  Writing %d blocks (%d bytes padded) to slot 8...\n", num_blocks, padded_len);

    for (int block = 0; block < num_blocks; block++) {
        s = atcab_write_zone(ATCA_ZONE_DATA, 8, block, 0,
                             &cert[block * BLOCK_SIZE], BLOCK_SIZE);
        if (s != ATCA_SUCCESS) {
            printf("  FAILED: write block %d error 0x%02X\n", block, s);
            goto done;
        }
    }
    printf("  Write OK.\n");

    /* Read back and verify */
    uint8_t verify[SLOT8_MAX_BYTES];
    memset(verify, 0, sizeof(verify));
    for (int block = 0; block < num_blocks; block++) {
        s = atcab_read_zone(ATCA_ZONE_DATA, 8, block, 0,
                            &verify[block * BLOCK_SIZE], BLOCK_SIZE);
        if (s != ATCA_SUCCESS) {
            printf("  FAILED: verify read block %d error 0x%02X\n", block, s);
            goto done;
        }
    }

    if (memcmp(cert, verify, padded_len) != 0) {
        printf("  FAILED: read-back mismatch!\n");
        goto done;
    }

    printf("  Verified: slot 8 matches.\n");
    printf("\n  Certificate (%d bytes DER) written to slot 8 successfully.\n", cert_len);
    printf("  The gateway firmware can now read it via security_mgr_get_device_cert().\n");

done:
    atcab_release();
    printf("\n============================================================\n");
    while (1) vTaskDelay(pdMS_TO_TICKS(10000));
}
