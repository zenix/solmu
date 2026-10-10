/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Step 4: Generate ECC keys and write HMAC keys.
 * Requires config zone locked (step 3).
 * SAVE ALL KEY MATERIAL — it is printed once and cannot be recovered. */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_random.h"
#include "cryptoauthlib.h"

static const char *TAG = "step4";

static void print_hex(const char *label, const uint8_t *data, size_t len)
{
    printf("%s", label);
    for (size_t i = 0; i < len; i++) printf("%02X%s", data[i], i < len - 1 ? " " : "");
    printf("\n");
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(2000));

    printf("\n============================================================\n");
    printf("  Step 4: Generate ECC Keys + Write HMAC Keys\n");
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
        printf("  Config zone is UNLOCKED. Run step3 first.\n");
        goto done;
    }
    if (data_locked) {
        printf("  Data zone is already LOCKED. Keys already provisioned.\n");
        goto done;
    }

    printf("  IMPORTANT: SAVE ALL KEY MATERIAL PRINTED BELOW.\n");
    printf("  After step5 (lock data), keys CANNOT be recovered.\n\n");

    /* Slot 0: Generate ECC P-256 identity key */
    uint8_t pubkey0[64];
    s = atcab_genkey(0, pubkey0);
    if (s != ATCA_SUCCESS) { printf("FAILED: genkey slot 0: 0x%02X\n", s); goto done; }
    printf("  Slot 0 — ECDSA identity key generated.\n");
    print_hex("  Slot 0 public key (SAVE THIS):\n    ", pubkey0, 64);
    printf("\n");

    /* Slot 3: Generate ECC P-256 ephemeral TLS key */
    uint8_t pubkey3[64];
    s = atcab_genkey(3, pubkey3);
    if (s != ATCA_SUCCESS) { printf("FAILED: genkey slot 3: 0x%02X\n", s); goto done; }
    printf("  Slot 3 — Ephemeral TLS key generated.\n");
    print_hex("  Slot 3 public key:\n    ", pubkey3, 64);
    printf("\n");

    /* Slot 1: Write random 32-byte HMAC key */
    uint8_t hmac1[32];
    esp_fill_random(hmac1, 32);
    s = atcab_write_zone(ATCA_ZONE_DATA, 1, 0, 0, hmac1, 32);
    if (s != ATCA_SUCCESS) { printf("FAILED: write slot 1: 0x%02X\n", s); goto done; }
    printf("  Slot 1 — HMAC key written (config auth / Azure SAS).\n");
    print_hex("  Slot 1 HMAC key (SAVE THIS):\n    ", hmac1, 32);
    printf("\n");

    /* Slot 4: Write random 32-byte HMAC key */
    uint8_t hmac4[32];
    esp_fill_random(hmac4, 32);
    s = atcab_write_zone(ATCA_ZONE_DATA, 4, 0, 0, hmac4, 32);
    if (s != ATCA_SUCCESS) { printf("FAILED: write slot 4: 0x%02X\n", s); goto done; }
    printf("  Slot 4 — HMAC key written (PSK auth primary).\n");
    print_hex("  Slot 4 HMAC key (SAVE THIS):\n    ", hmac4, 32);
    printf("\n");

    /* Slot 5: Write random 32-byte HMAC key */
    uint8_t hmac5[32];
    esp_fill_random(hmac5, 32);
    s = atcab_write_zone(ATCA_ZONE_DATA, 5, 0, 0, hmac5, 32);
    if (s != ATCA_SUCCESS) { printf("FAILED: write slot 5: 0x%02X\n", s); goto done; }
    printf("  Slot 5 — HMAC key written (PSK auth backup).\n");
    print_hex("  Slot 5 HMAC key (SAVE THIS):\n    ", hmac5, 32);
    printf("\n");

    /* Slot 6: Write random AES-128 key for credential encryption.
     * Key never leaves chip after data lock — NOT printed. */
    {
        uint8_t aes_key[32] = {0};
        esp_fill_random(aes_key, 16);       /* hardware TRNG, first 16 bytes only */
        ATCA_STATUS s = atcab_write_zone(ATCA_ZONE_DATA, 6, 0, 0, aes_key, 32);
        if (s != ATCA_SUCCESS) {
            printf("FAILED: write slot 6 AES key: 0x%02X\n", s);
            memset(aes_key, 0, sizeof(aes_key));
            goto done;
        }
        printf("  Slot 6 — AES-128 key written (credential encryption, NOT printed).\n\n");
        memset(aes_key, 0, sizeof(aes_key));
    }

    /* Slot 7: Write random AES-128 key for key rotation / second domain.
     * Key never leaves chip after data lock — NOT printed. */
    {
        uint8_t rand_buf[32] = {0};
        s = atcab_random(rand_buf);         /* ATECC TRNG */
        if (s != ATCA_SUCCESS) { printf("FAILED: atcab_random for slot 7: 0x%02X\n", s); goto done; }
        memset(&rand_buf[16], 0, 16);       /* AES-128 = first 16 bytes only */
        s = atcab_write_zone(ATCA_ZONE_DATA, 7, 0, 0, rand_buf, 32);
        if (s != ATCA_SUCCESS) {
            printf("FAILED: write slot 7 AES key: 0x%02X\n", s);
            memset(rand_buf, 0, sizeof(rand_buf));
            goto done;
        }
        printf("  Slot 7 — AES-128 rotation key written (NOT printed).\n\n");
        memset(rand_buf, 0, sizeof(rand_buf));
    }

    /* Slot 13: Write random 32-byte HMAC key (KDF master) */
    {
        uint8_t key13[32];
        s = atcab_random(key13);
        if (s != ATCA_SUCCESS) { printf("FAILED: atcab_random for slot 13: 0x%02X\n", s); goto done; }
        s = atcab_write_zone(ATCA_ZONE_DATA, 13, 0, 0, key13, 32);
        if (s != ATCA_SUCCESS) {
            printf("FAILED: write slot 13: 0x%02X\n", s);
            memset(key13, 0, sizeof(key13));
            goto done;
        }
        printf("  Slot 13 — KDF master HMAC key written.\n");
        print_hex("  Slot 13 HMAC key (SAVE THIS):\n    ", key13, 32);
        printf("\n");
        memset(key13, 0, sizeof(key13));
    }

    /* Slot 15: Write random 32-byte HMAC key (future auth) */
    {
        uint8_t key15[32];
        s = atcab_random(key15);
        if (s != ATCA_SUCCESS) { printf("FAILED: atcab_random for slot 15: 0x%02X\n", s); goto done; }
        s = atcab_write_zone(ATCA_ZONE_DATA, 15, 0, 0, key15, 32);
        if (s != ATCA_SUCCESS) {
            printf("FAILED: write slot 15: 0x%02X\n", s);
            memset(key15, 0, sizeof(key15));
            goto done;
        }
        printf("  Slot 15 — Future auth HMAC key written.\n");
        print_hex("  Slot 15 HMAC key (SAVE THIS):\n    ", key15, 32);
        printf("\n");
        memset(key15, 0, sizeof(key15));
    }

    printf("  All keys generated/written successfully.\n");
    printf("\n  Next: SAVE ALL OUTPUT ABOVE, then flash step5_lock_data.\n");

done:
    atcab_release();
    printf("\n============================================================\n");
    while (1) vTaskDelay(pdMS_TO_TICKS(10000));
}
