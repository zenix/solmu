/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Step 2: Write SlotConfig + KeyConfig to ATECC608B config zone.
 * This is REVERSIBLE — config zone is not locked yet.
 * You can re-flash and re-run this step to try different configs.
 * Run step1 afterwards to verify the config was written correctly. */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "cryptoauthlib.h"

static const char *TAG = "step2";

/* SlotConfig for slots 0-15 (2 bytes each, 32 bytes total, config bytes 20-51) */
static const uint8_t slot_config[32] = {
    0x83, 0x20, /* Slot  0: ECC priv — ExtSig=1,IntSig=1,IsSecret=1               */
    0x80, 0xB0, /* Slot  1: HMAC — IsSecret=1, WriteConfig=0xB(Never)              */
    0x00, 0x00, /* Slot  2: P256 pub — not secret, always writable                 */
    0x87, 0x20, /* Slot  3: ECC priv — ExtSig=1,IntSig=1,ECDH=1,IsSecret=1        */
    0x80, 0xB0, /* Slot  4: HMAC — IsSecret=1, WriteConfig=0xB(Never)              */
    0x80, 0xB0, /* Slot  5: HMAC — IsSecret=1, WriteConfig=0xB(Never)              */
    0x80, 0xA0, /* Slot  6: AES-128 — IsSecret=1, WriteConfig=0xA(Never)           */
    0x80, 0xA0, /* Slot  7: AES-128 rotate — IsSecret=1, WriteConfig=0xA(Never)    */
    0x00, 0x00, /* Slot  8: Certificate data — not secret, always writable          */
    0x00, 0x00, /* Slot  9: Signer CA cert — not secret, always writable            */
    0x00, 0x00, /* Slot 10: OTA verify pubkey — not secret, always writable         */
    0x00, 0x00, /* Slot 11: Root CA / general — not secret, always writable         */
    0x00, 0x00, /* Slot 12: General data — not secret, always writable              */
    0x80, 0xB0, /* Slot 13: KDF master HMAC — IsSecret=1, WriteConfig=0xB(Never)   */
    0x00, 0x00, /* Slot 14: General data — not secret, always writable              */
    0x80, 0xB0, /* Slot 15: Future auth HMAC — IsSecret=1, WriteConfig=0xB(Never)  */
};

/* KeyConfig for slots 0-15 (2 bytes each, 32 bytes total, config bytes 96-127) */
static const uint8_t key_config[32] = {
    0x33, 0x00, /* Slot  0: Private=1 PubInfo=1 KeyType=P256(4) Lockable=1         */
    0x3C, 0x00, /* Slot  1: Private=0 PubInfo=0 KeyType=SHA(7)  Lockable=1         */
    0x32, 0x00, /* Slot  2: Private=0 PubInfo=1 KeyType=P256(4) Lockable=1         */
    0x33, 0x00, /* Slot  3: Private=1 PubInfo=1 KeyType=P256(4) Lockable=1         */
    0x3C, 0x00, /* Slot  4: Private=0 PubInfo=0 KeyType=SHA(7)  Lockable=1         */
    0x3C, 0x00, /* Slot  5: Private=0 PubInfo=0 KeyType=SHA(7)  Lockable=1         */
    0x38, 0x00, /* Slot  6: Private=0 PubInfo=0 KeyType=AES(6)  Lockable=1         */
    0x38, 0x00, /* Slot  7: Private=0 PubInfo=0 KeyType=AES(6)  Lockable=1         */
    0x3C, 0x00, /* Slot  8: Private=0 PubInfo=0 KeyType=SHA(7)  Lockable=1         */
    0x3C, 0x00, /* Slot  9: Private=0 PubInfo=0 KeyType=SHA(7)  Lockable=1         */
    0x32, 0x00, /* Slot 10: Private=0 PubInfo=1 KeyType=P256(4) Lockable=1         */
    0x3C, 0x00, /* Slot 11: Private=0 PubInfo=0 KeyType=SHA(7)  Lockable=1         */
    0x3C, 0x00, /* Slot 12: Private=0 PubInfo=0 KeyType=SHA(7)  Lockable=1         */
    0x3C, 0x00, /* Slot 13: Private=0 PubInfo=0 KeyType=SHA(7)  Lockable=1         */
    0x3C, 0x00, /* Slot 14: Private=0 PubInfo=0 KeyType=SHA(7)  Lockable=1         */
    0x3C, 0x00, /* Slot 15: Private=0 PubInfo=0 KeyType=SHA(7)  Lockable=1         */
};

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(2000));

    printf("\n============================================================\n");
    printf("  Step 2: Write Config Zone (reversible until locked)\n");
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

    bool config_locked = false;
    atcab_is_locked(LOCK_ZONE_CONFIG, &config_locked);
    if (config_locked) {
        printf("  Config zone is already LOCKED. Cannot write.\n");
        printf("  (This is expected if you already ran step 3.)\n");
        goto done;
    }

    /* Read current config (preserves factory bytes 0-15) */
    uint8_t config[128];
    s = atcab_read_config_zone(config);
    if (s != ATCA_SUCCESS) { printf("FAILED: read config 0x%02X\n", s); goto done; }

    /* Verify AES_Enable (byte 13, bit 0). Factory TrustCustom ships with 0x01.
     * atcab_write_config_zone() skips bytes 0-15, so we use write_bytes_zone
     * to set it if it's missing. */
    if (!(config[13] & 0x01)) {
        printf("  WARNING: AES_Enable (byte 13) is 0x%02X! Attempting to set...\n", config[13]);
        uint8_t word[4];
        ATCA_STATUS ws = atcab_read_bytes_zone(ATCA_ZONE_CONFIG, 0, 12, word, 4);
        if (ws == ATCA_SUCCESS) {
            word[1] |= 0x01;  /* byte 13 = offset 12 + 1 */
            ws = atcab_write_bytes_zone(ATCA_ZONE_CONFIG, 0, 12, word, 4);
            if (ws != ATCA_SUCCESS) {
                printf("  WARNING: Could not write byte 13: 0x%02X\n", ws);
            } else {
                printf("  AES_Enable set successfully.\n");
            }
        } else {
            printf("  WARNING: Could not read bytes 12-15: 0x%02X\n", ws);
        }
    } else {
        printf("  AES_Enable (byte 13): 0x%02X [OK]\n", config[13]);
    }

    /* ChipMode byte 19, bit 2 = WDG_LONG (watchdog ~1.3s → ~13s).
     * NOTE: This is NOT AES_Enable — that is byte 13 bit 0.
     * Longer watchdog is useful for I2C retries with slow commands. */
    config[19] |= 0x04;  /* Set WDG_LONG = 1 */

    /* Patch SlotConfig (bytes 20-51) and KeyConfig (bytes 96-127) */
    memcpy(&config[20], slot_config, 32);
    memcpy(&config[96], key_config, 32);

    /* Enable KDF-AES mode (ChipOptions byte 90, bit 2) */
    config[90] |= 0x04;  /* KDF_AES_EN = 1 */

    s = atcab_write_config_zone(config);
    if (s != ATCA_SUCCESS) { printf("FAILED: write config 0x%02X\n", s); goto done; }

    /* Read back and verify */
    uint8_t verify[128];
    s = atcab_read_config_zone(verify);
    if (s != ATCA_SUCCESS) { printf("FAILED: verify read 0x%02X\n", s); goto done; }

    if (memcmp(&verify[20], slot_config, 32) != 0) {
        printf("FAILED: SlotConfig read-back mismatch!\n");
        goto done;
    }
    if (memcmp(&verify[96], key_config, 32) != 0) {
        printf("FAILED: KeyConfig read-back mismatch!\n");
        goto done;
    }

    printf("  Config zone written and verified OK.\n\n");
    printf("  Slot summary:\n");
    printf("    Slot  0: ECC P-256 private  (identity ECDSA signing)\n");
    printf("    Slot  1: SHA/HMAC key       (config HMAC / Azure SAS)\n");
    printf("    Slot  2: ECC P-256 public   (FW signature verify)\n");
    printf("    Slot  3: ECC P-256 private  (ephemeral TLS / ECDH)\n");
    printf("    Slot  4: SHA/HMAC key       (PSK device auth primary)\n");
    printf("    Slot  5: SHA/HMAC key       (PSK device auth backup)\n");
    printf("    Slot  6: AES-128 key        (credential encryption)\n");
    printf("    Slot  7: AES-128 key        (AES key rotation / second domain)\n");
    printf("    Slot  8: Data blob          (device certificate, writable)\n");
    printf("    Slot  9: Data blob          (signer CA cert, writable)\n");
    printf("    Slot 10: ECC P-256 public   (OTA signature verify)\n");
    printf("    Slot 11: Data blob          (root CA / general, writable)\n");
    printf("    Slot 12: Data blob          (general purpose, writable)\n");
    printf("    Slot 13: SHA/HMAC key       (KDF master key)\n");
    printf("    Slot 14: Data blob          (general purpose, writable)\n");
    printf("    Slot 15: SHA/HMAC key       (future auth, reserved)\n");
    printf("\n  Next: flash step1 again to double-check, then step3.\n");

done:
    atcab_release();
    printf("\n============================================================\n");
    while (1) vTaskDelay(pdMS_TO_TICKS(10000));
}
