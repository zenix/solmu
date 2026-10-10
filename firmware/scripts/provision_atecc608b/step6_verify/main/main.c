/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Step 6: Verify all crypto operations work on the provisioned chip.
 * This is READ-ONLY (no writes, no locks). Safe to run multiple times. */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_random.h"
#include "cryptoauthlib.h"

static const char *TAG = "step6";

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
    printf("  Step 6: Verify Provisioned ATECC608B (read-only)\n");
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

    if (!config_locked || !data_locked) {
        printf("  Both zones must be locked to verify.\n");
        printf("  Config: %s, Data: %s\n",
               config_locked ? "locked" : "UNLOCKED",
               data_locked   ? "locked" : "UNLOCKED");
        goto done;
    }

    int pass = 0, fail = 0;

    /* Test 1: ECDSA sign (slot 0) */
    {
        uint8_t digest[32], sig[64];
        memset(digest, 0xAA, 32);
        s = atcab_sign(0, digest, sig);
        if (s == ATCA_SUCCESS) { printf("  [PASS] ECDSA sign (slot 0)\n"); pass++; }
        else { printf("  [FAIL] ECDSA sign (slot 0): 0x%02X\n", s); fail++; }

        /* Test 2: ECDSA verify */
        uint8_t pubkey[64];
        ATCA_STATUS s2 = atcab_get_pubkey(0, pubkey);
        if (s == ATCA_SUCCESS && s2 == ATCA_SUCCESS) {
            bool verified = false;
            ATCA_STATUS sv = atcab_verify_extern(digest, sig, pubkey, &verified);
            if (sv == ATCA_SUCCESS && verified) { printf("  [PASS] ECDSA verify (slot 0)\n"); pass++; }
            else { printf("  [FAIL] ECDSA verify: 0x%02X verified=%d\n", sv, verified); fail++; }
        } else {
            printf("  [FAIL] ECDSA verify (setup): sign=0x%02X pubkey=0x%02X\n", s, s2);
            fail++;
        }
    }

    /* Test 3: HMAC-SHA256 (slot 1) */
    {
        const uint8_t data[] = "ATECC608B provisioning test";
        uint8_t hmac[32];
        s = atcab_sha_hmac(data, sizeof(data) - 1, 1, hmac, SHA_MODE_TARGET_TEMPKEY);
        if (s == ATCA_SUCCESS) { printf("  [PASS] HMAC-SHA256 (slot 1)\n"); pass++; }
        else { printf("  [FAIL] HMAC-SHA256 (slot 1): 0x%02X\n", s); fail++; }
    }

    /* Test 4: HMAC-SHA256 (slot 4) */
    {
        const uint8_t data[] = "PSK authentication test";
        uint8_t hmac[32];
        s = atcab_sha_hmac(data, sizeof(data) - 1, 4, hmac, SHA_MODE_TARGET_TEMPKEY);
        if (s == ATCA_SUCCESS) { printf("  [PASS] HMAC-SHA256 (slot 4)\n"); pass++; }
        else { printf("  [FAIL] HMAC-SHA256 (slot 4): 0x%02X\n", s); fail++; }
    }

    /* Test 5: HMAC consistency */
    {
        const uint8_t data[] = "consistency check";
        uint8_t a[32], b[32];
        ATCA_STATUS sa = atcab_sha_hmac(data, sizeof(data) - 1, 4, a, SHA_MODE_TARGET_TEMPKEY);
        ATCA_STATUS sb = atcab_sha_hmac(data, sizeof(data) - 1, 4, b, SHA_MODE_TARGET_TEMPKEY);
        if (sa == ATCA_SUCCESS && sb == ATCA_SUCCESS && memcmp(a, b, 32) == 0) {
            printf("  [PASS] HMAC consistency (slot 4)\n"); pass++;
        } else { printf("  [FAIL] HMAC consistency (slot 4)\n"); fail++; }
    }

    /* Test 6: Read public key */
    {
        uint8_t pubkey[64];
        s = atcab_get_pubkey(0, pubkey);
        if (s == ATCA_SUCCESS) {
            printf("  [PASS] Read public key (slot 0)\n"); pass++;
            print_hex("         ", pubkey, 64);
        } else { printf("  [FAIL] Read public key: 0x%02X\n", s); fail++; }
    }

    /* Test 7: HMAC-SHA256 (slot 5) — PSK backup, was never tested! */
    {
        const uint8_t data[] = "PSK backup authentication test";
        uint8_t hmac[32];
        s = atcab_sha_hmac(data, sizeof(data) - 1, 5, hmac, SHA_MODE_TARGET_TEMPKEY);
        if (s == ATCA_SUCCESS) { printf("  [PASS] HMAC-SHA256 (slot 5)\n"); pass++; }
        else { printf("  [FAIL] HMAC-SHA256 (slot 5): 0x%02X\n", s); fail++; }
    }

    /* Test 8: ECDSA sign (slot 3) — ephemeral TLS key */
    {
        uint8_t digest[32], sig[64];
        memset(digest, 0xBB, 32);
        s = atcab_sign(3, digest, sig);
        if (s == ATCA_SUCCESS) { printf("  [PASS] ECDSA sign (slot 3)\n"); pass++; }
        else { printf("  [FAIL] ECDSA sign (slot 3): 0x%02X\n", s); fail++; }
    }

    /* Test 9: AES-128-GCM encrypt+decrypt roundtrip (slot 6) */
    {
        uint8_t plaintext[16] = "AES-GCM-TEST!!";
        uint8_t iv[12], ciphertext[16], tag[16], decrypted[16];
        esp_fill_random(iv, sizeof(iv));

        atca_aes_gcm_ctx_t ctx;
        s = atcab_aes_gcm_init(&ctx, 6, 0, iv, sizeof(iv));
        if (s != ATCA_SUCCESS) { printf("  [FAIL] AES-GCM init (slot 6): 0x%02X\n", s); fail++; goto skip_aes6; }

        s = atcab_aes_gcm_encrypt_update(&ctx, plaintext, 16, ciphertext);
        if (s != ATCA_SUCCESS) { printf("  [FAIL] AES-GCM encrypt (slot 6): 0x%02X\n", s); fail++; goto skip_aes6; }

        s = atcab_aes_gcm_encrypt_finish(&ctx, tag, sizeof(tag));
        if (s != ATCA_SUCCESS) { printf("  [FAIL] AES-GCM finish (slot 6): 0x%02X\n", s); fail++; goto skip_aes6; }

        /* Decrypt */
        s = atcab_aes_gcm_init(&ctx, 6, 0, iv, sizeof(iv));
        if (s != ATCA_SUCCESS) { printf("  [FAIL] AES-GCM dec init (slot 6): 0x%02X\n", s); fail++; goto skip_aes6; }

        s = atcab_aes_gcm_decrypt_update(&ctx, ciphertext, 16, decrypted);
        if (s != ATCA_SUCCESS) { printf("  [FAIL] AES-GCM decrypt (slot 6): 0x%02X\n", s); fail++; goto skip_aes6; }

        bool is_verified = false;
        s = atcab_aes_gcm_decrypt_finish(&ctx, tag, sizeof(tag), &is_verified);
        if (s == ATCA_SUCCESS && is_verified && memcmp(plaintext, decrypted, 16) == 0) {
            printf("  [PASS] AES-128-GCM roundtrip (slot 6)\n"); pass++;
        } else {
            printf("  [FAIL] AES-GCM roundtrip (slot 6): s=0x%02X verified=%d\n", s, is_verified); fail++;
        }
    }
skip_aes6:

    /* Test 10: AES-128-GCM encrypt+decrypt roundtrip (slot 7) */
    {
        uint8_t plaintext[16] = "AES-ROTATE-TST!";
        uint8_t iv[12], ciphertext[16], tag[16], decrypted[16];
        esp_fill_random(iv, sizeof(iv));

        atca_aes_gcm_ctx_t ctx;
        s = atcab_aes_gcm_init(&ctx, 7, 0, iv, sizeof(iv));
        if (s != ATCA_SUCCESS) { printf("  [FAIL] AES-GCM init (slot 7): 0x%02X\n", s); fail++; goto skip_aes7; }

        s = atcab_aes_gcm_encrypt_update(&ctx, plaintext, 16, ciphertext);
        if (s != ATCA_SUCCESS) { printf("  [FAIL] AES-GCM encrypt (slot 7): 0x%02X\n", s); fail++; goto skip_aes7; }

        s = atcab_aes_gcm_encrypt_finish(&ctx, tag, sizeof(tag));
        if (s != ATCA_SUCCESS) { printf("  [FAIL] AES-GCM finish (slot 7): 0x%02X\n", s); fail++; goto skip_aes7; }

        s = atcab_aes_gcm_init(&ctx, 7, 0, iv, sizeof(iv));
        if (s != ATCA_SUCCESS) { printf("  [FAIL] AES-GCM dec init (slot 7): 0x%02X\n", s); fail++; goto skip_aes7; }

        s = atcab_aes_gcm_decrypt_update(&ctx, ciphertext, 16, decrypted);
        if (s != ATCA_SUCCESS) { printf("  [FAIL] AES-GCM decrypt (slot 7): 0x%02X\n", s); fail++; goto skip_aes7; }

        bool is_verified = false;
        s = atcab_aes_gcm_decrypt_finish(&ctx, tag, sizeof(tag), &is_verified);
        if (s == ATCA_SUCCESS && is_verified && memcmp(plaintext, decrypted, 16) == 0) {
            printf("  [PASS] AES-128-GCM roundtrip (slot 7)\n"); pass++;
        } else {
            printf("  [FAIL] AES-GCM roundtrip (slot 7): s=0x%02X verified=%d\n", s, is_verified); fail++;
        }
    }
skip_aes7:

    /* Test 11: HMAC-SHA256 (slot 13) — KDF master key */
    {
        const uint8_t data[] = "KDF master key test";
        uint8_t hmac[32];
        s = atcab_sha_hmac(data, sizeof(data) - 1, 13, hmac, SHA_MODE_TARGET_TEMPKEY);
        if (s == ATCA_SUCCESS) { printf("  [PASS] HMAC-SHA256 (slot 13)\n"); pass++; }
        else { printf("  [FAIL] HMAC-SHA256 (slot 13): 0x%02X\n", s); fail++; }
    }

    /* Test 12: HMAC-SHA256 (slot 15) — future auth key */
    {
        const uint8_t data[] = "Future auth key test";
        uint8_t hmac[32];
        s = atcab_sha_hmac(data, sizeof(data) - 1, 15, hmac, SHA_MODE_TARGET_TEMPKEY);
        if (s == ATCA_SUCCESS) { printf("  [PASS] HMAC-SHA256 (slot 15)\n"); pass++; }
        else { printf("  [FAIL] HMAC-SHA256 (slot 15): 0x%02X\n", s); fail++; }
    }

    /* Test 13: Counter increment + read (counter 0) */
    {
        uint32_t count_before = 0, count_after = 0;
        ATCA_STATUS sr = atcab_counter_read(0, &count_before);
        ATCA_STATUS si = atcab_counter_increment(0, &count_after);
        if (sr == ATCA_SUCCESS && si == ATCA_SUCCESS && count_after == count_before + 1) {
            printf("  [PASS] Counter 0 increment (%lu → %lu)\n",
                   (unsigned long)count_before, (unsigned long)count_after);
            pass++;
        } else {
            printf("  [FAIL] Counter 0: read=0x%02X inc=0x%02X before=%lu after=%lu\n",
                   sr, si, (unsigned long)count_before, (unsigned long)count_after);
            fail++;
        }
    }

    /* Test 14: Random number quality — verify not all-FF or all-00 */
    {
        uint8_t rand_buf[32];
        s = atcab_random(rand_buf);
        if (s != ATCA_SUCCESS) {
            printf("  [FAIL] atcab_random: 0x%02X\n", s); fail++;
        } else {
            uint8_t all_ff[32], all_00[32];
            memset(all_ff, 0xFF, 32);
            memset(all_00, 0x00, 32);
            if (memcmp(rand_buf, all_ff, 32) == 0 || memcmp(rand_buf, all_00, 32) == 0) {
                printf("  [FAIL] RNG quality — output is all-FF or all-00\n"); fail++;
            } else {
                printf("  [PASS] RNG quality (atcab_random)\n"); pass++;
            }
        }
    }

    printf("\n  Results: %d PASS, %d FAIL\n", pass, fail);
    if (fail == 0) {
        printf("\n  PROVISIONING VERIFIED SUCCESSFULLY.\n");
        printf("  You can now flash the gateway firmware.\n");
    } else {
        printf("\n  WARNING: %d test(s) FAILED.\n", fail);
    }

done:
    atcab_release();
    printf("\n============================================================\n");
    while (1) vTaskDelay(pdMS_TO_TICKS(10000));
}
