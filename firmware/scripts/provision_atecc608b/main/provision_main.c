/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * ATECC608B Provisioning Firmware for IoT Edge Gateway
 *
 * This firmware provisions the ATECC608B secure element connected to the
 * ESP32-C6-DevKitC-1 via I2C (SDA=GPIO6, SCL=GPIO7, address=0x60).
 *
 * WARNING: Locking operations are PERMANENT and IRREVERSIBLE.
 *          The firmware requires explicit typed confirmation before each lock.
 *
 * Slot allocation (matches security_mgr.h):
 *   Slot  0: ECDSA P-256 private  — identity signing
 *   Slot  1: SHA/HMAC key         — config auth / Azure SAS
 *   Slot  2: ECC P-256 public     — FW signature verification
 *   Slot  3: ECDSA P-256 private  — ephemeral TLS / ECDH
 *   Slot  4: SHA/HMAC key         — PSK device auth (primary)
 *   Slot  5: SHA/HMAC key         — PSK device auth (backup)
 *   Slot  6: AES-128 key          — credential encryption
 *   Slot  7: AES-128 key          — AES key rotation / second domain
 *   Slot  8: Data blob            — device certificate (writable)
 *   Slot  9: Data blob            — signer CA cert (writable)
 *   Slot 10: ECC P-256 public     — OTA signature verify
 *   Slot 11: Data blob            — root CA / general (writable)
 *   Slot 12: Data blob            — general purpose (writable)
 *   Slot 13: SHA/HMAC key         — KDF master key
 *   Slot 14: Data blob            — general purpose (writable)
 *   Slot 15: SHA/HMAC key         — future auth (reserved)
 */

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_random.h"
#include "cryptoauthlib.h"

static const char *TAG = "provision";

/* -----------------------------------------------------------------------
 * I2C / ATECC608B interface configuration
 * ----------------------------------------------------------------------- */

#define ATECC_I2C_SDA   6
#define ATECC_I2C_SCL   7
#define ATECC_I2C_ADDR  0xC0   /* 8-bit address: 0x60 << 1 */
#define ATECC_I2C_BUS   0
#define ATECC_I2C_BAUD  100000

/* -----------------------------------------------------------------------
 * Slot configuration tables
 *
 * SlotConfig: 2 bytes per slot (little-endian), bytes 20-51 of config zone
 *   Low byte:  [7] IsSecret, [6] EncryptRead, [5] LimitedUse,
 *              [4] NoMac, [3:0] ReadKey
 *   High byte: [7:4] WriteConfig, [3:0] WriteKey
 *
 * For ECC private key slots (KeyConfig.Private=1), WriteConfig bits mean:
 *   bit 0: External signatures enabled
 *   bit 1: Internal signatures enabled
 *   bit 2: ECDH master secret output enabled
 *   bit 3: ECDH output to next slot
 *
 * For non-ECC slots, WriteConfig values:
 *   0x0: Always writable
 *   0xB: Never writable (after data zone lock)
 *
 * KeyConfig: 2 bytes per slot (little-endian), bytes 96-127 of config zone
 *   [0] Private, [1] PubInfo, [4:2] KeyType, [5] Lockable,
 *   [6] ReqRandom, [7] ReqAuth, [11:8] AuthKey, [15:12] X509/PersistDisable
 *
 * KeyType values: 4=P256 ECC, 7=SHA/HMAC/data
 * ----------------------------------------------------------------------- */

/* SlotConfig for slots 0-15 (2 bytes each, 32 bytes total, config bytes 20-51)
 * Must match step2_write_config exactly. */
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

/* KeyConfig for slots 0-15 (2 bytes each, 32 bytes total, config bytes 96-127)
 * Must match step2_write_config exactly. */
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

/* -----------------------------------------------------------------------
 * Helpers
 * ----------------------------------------------------------------------- */

static void print_hex(const char *label, const uint8_t *data, size_t len)
{
    printf("%s", label);
    for (size_t i = 0; i < len; i++) {
        printf("%02X", data[i]);
        if (i < len - 1) printf(" ");
    }
    printf("\n");
}

/* Read a line from stdin (blocking). Returns length excluding newline. */
static int read_line(char *buf, size_t buf_size)
{
    int idx = 0;
    while (idx < (int)buf_size - 1) {
        int c = getchar();
        if (c == EOF) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        if (c == '\n' || c == '\r') {
            /* Echo newline */
            putchar('\n');
            fflush(stdout);
            break;
        }
        /* Echo character */
        putchar(c);
        fflush(stdout);
        buf[idx++] = (char)c;
    }
    buf[idx] = '\0';
    return idx;
}

/* Wait for user to type an exact confirmation string. Returns true on match. */
static bool wait_for_confirmation(const char *expected)
{
    char input[64];
    printf("    Type exactly '%s' to proceed (or anything else to abort): ", expected);
    fflush(stdout);
    read_line(input, sizeof(input));

    if (strcmp(input, expected) == 0) {
        return true;
    }
    printf("    Aborted (got '%s', expected '%s').\n", input, expected);
    return false;
}

#define CHECK_STATUS(call, msg) do {                                         \
    ATCA_STATUS _s = (call);                                                 \
    if (_s != ATCA_SUCCESS) {                                                \
        ESP_LOGE(TAG, "%s failed: 0x%02X", (msg), _s);                      \
        printf("    FAILED: %s (error 0x%02X)\n", (msg), _s);               \
        return;                                                              \
    }                                                                        \
} while (0)

/* -----------------------------------------------------------------------
 * Provisioning phases
 * ----------------------------------------------------------------------- */

static ATCAIfaceCfg s_cfg;
static uint8_t s_serial[9];
static uint8_t s_pubkey0[64];
static uint8_t s_pubkey3[64];
static uint8_t s_hmac_key1[32];
static uint8_t s_hmac_key4[32];
static uint8_t s_hmac_key5[32];

static void phase1_read_info(void)
{
    printf("\n");
    printf("============================================================\n");
    printf("  ATECC608B Provisioning — IoT Edge Gateway\n");
    printf("============================================================\n");
    printf("\n");
    printf("[Phase 1] Reading chip info...\n");

    /* Initialize CryptoAuthLib */
    memset(&s_cfg, 0, sizeof(s_cfg));
    s_cfg.iface_type             = ATCA_I2C_IFACE;
    s_cfg.devtype                = ATECC608B;
    s_cfg.atcai2c.address        = ATECC_I2C_ADDR;
    s_cfg.atcai2c.bus            = ATECC_I2C_BUS;
    s_cfg.atcai2c.baud           = ATECC_I2C_BAUD;
    s_cfg.wake_delay             = 1500;
    s_cfg.rx_retries             = 20;

    CHECK_STATUS(atcab_init(&s_cfg), "atcab_init");

    /* Read revision */
    uint8_t revision[4];
    CHECK_STATUS(atcab_info(revision), "atcab_info");
    print_hex("    Revision:      ", revision, 4);

    /* Read serial number */
    CHECK_STATUS(atcab_read_serial_number(s_serial), "atcab_read_serial_number");
    print_hex("    Serial Number: ", s_serial, 9);

    /* Check lock status */
    bool config_locked = false, data_locked = false;
    CHECK_STATUS(atcab_is_locked(LOCK_ZONE_CONFIG, &config_locked), "check config lock");
    CHECK_STATUS(atcab_is_locked(LOCK_ZONE_DATA, &data_locked), "check data lock");

    printf("    Config Zone:   %s\n", config_locked ? "LOCKED" : "UNLOCKED");
    printf("    Data Zone:     %s\n", data_locked   ? "LOCKED" : "UNLOCKED");

    if (config_locked && data_locked) {
        printf("\n    Chip is already fully provisioned. Nothing to do.\n");
        printf("    (If you need to re-provision, you need a new ATECC608B chip.)\n");
    }
    printf("\n");
}

static void phase2_write_config(void)
{
    bool config_locked = false;
    atcab_is_locked(LOCK_ZONE_CONFIG, &config_locked);
    if (config_locked) {
        printf("[Phase 2] Config zone already locked — skipping config write.\n\n");
        return;
    }

    printf("[Phase 2] Writing config zone...\n");

    /* Read current config (preserves factory bytes 0-15) */
    uint8_t config[128];
    CHECK_STATUS(atcab_read_config_zone(config), "atcab_read_config_zone");

    /* Verify AES_Enable (byte 13, bit 0). Factory TrustCustom ships with 0x01.
     * atcab_write_config_zone() skips bytes 0-15, so we use write_bytes_zone. */
    if (!(config[13] & 0x01)) {
        printf("    WARNING: AES_Enable (byte 13) is 0x%02X! Attempting to set...\n", config[13]);
        uint8_t word[4];
        ATCA_STATUS ws = atcab_read_bytes_zone(ATCA_ZONE_CONFIG, 0, 12, word, 4);
        if (ws == ATCA_SUCCESS) {
            word[1] |= 0x01;
            ws = atcab_write_bytes_zone(ATCA_ZONE_CONFIG, 0, 12, word, 4);
            if (ws != ATCA_SUCCESS)
                printf("    WARNING: Could not write byte 13: 0x%02X\n", ws);
            else
                printf("    AES_Enable set successfully.\n");
        }
    } else {
        printf("    AES_Enable (byte 13): 0x%02X [OK]\n", config[13]);
    }

    /* ChipMode byte 19, bit 2 = WDG_LONG (watchdog ~1.3s → ~13s).
     * NOTE: This is NOT AES_Enable — that is byte 13 bit 0. */
    config[19] |= 0x04;  /* Set WDG_LONG = 1 */

    /* Patch SlotConfig (bytes 20-51) */
    memcpy(&config[20], slot_config, sizeof(slot_config));

    /* Patch KeyConfig (bytes 96-127) */
    memcpy(&config[96], key_config, sizeof(key_config));

    /* Enable KDF-AES mode (ChipOptions byte 90, bit 2) */
    config[90] |= 0x04;  /* KDF_AES_EN = 1 */

    /* Write config zone (library skips read-only bytes 0-15 and lock bytes) */
    CHECK_STATUS(atcab_write_config_zone(config), "atcab_write_config_zone");

    /* Verify by reading back */
    uint8_t verify[128];
    CHECK_STATUS(atcab_read_config_zone(verify), "verify read config");

    if (memcmp(&verify[20], slot_config, sizeof(slot_config)) != 0) {
        printf("    FAILED: SlotConfig read-back mismatch!\n");
        return;
    }
    if (memcmp(&verify[96], key_config, sizeof(key_config)) != 0) {
        printf("    FAILED: KeyConfig read-back mismatch!\n");
        return;
    }

    printf("    Config zone written and verified.\n");
    printf("\n");
    printf("    Slot configuration summary:\n");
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
    printf("\n");
}

static void phase3_lock_config(void)
{
    bool config_locked = false;
    atcab_is_locked(LOCK_ZONE_CONFIG, &config_locked);
    if (config_locked) {
        printf("[Phase 3] Config zone already locked — skipping.\n\n");
        return;
    }

    printf("[Phase 3] Lock config zone\n");
    printf("\n");
    printf("    !!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!\n");
    printf("    !! WARNING: This is PERMANENT and IRREVERSIBLE. !!\n");
    printf("    !! The slot configuration can NEVER be changed  !!\n");
    printf("    !! after locking.                                !!\n");
    printf("    !!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!\n");
    printf("\n");

    if (!wait_for_confirmation("LOCK CONFIG")) {
        return;
    }

    CHECK_STATUS(atcab_lock_config_zone(), "atcab_lock_config_zone");

    /* Verify */
    atcab_is_locked(LOCK_ZONE_CONFIG, &config_locked);
    if (!config_locked) {
        printf("    FAILED: Config zone is still unlocked after lock command!\n");
        return;
    }
    printf("    Config zone locked successfully.\n\n");
}

static void phase4_generate_keys(void)
{
    bool config_locked = false, data_locked = false;
    atcab_is_locked(LOCK_ZONE_CONFIG, &config_locked);
    atcab_is_locked(LOCK_ZONE_DATA, &data_locked);

    if (!config_locked) {
        printf("[Phase 4] Cannot generate keys — config zone not locked.\n\n");
        return;
    }
    if (data_locked) {
        printf("[Phase 4] Data zone already locked — skipping key generation.\n\n");
        return;
    }

    printf("[Phase 4] Generating and writing keys...\n\n");

    /* Slot 0: Generate ECC P-256 identity key pair */
    printf("    Slot 0 — Generating ECDSA identity key pair...\n");
    CHECK_STATUS(atcab_genkey(0, s_pubkey0), "genkey slot 0");
    printf("    Slot 0 public key (SAVE THIS):\n");
    print_hex("      ", s_pubkey0, 64);
    printf("\n");

    /* Slot 3: Generate ECC P-256 ephemeral TLS key pair */
    printf("    Slot 3 — Generating ephemeral TLS key pair...\n");
    CHECK_STATUS(atcab_genkey(3, s_pubkey3), "genkey slot 3");
    printf("    Slot 3 public key:\n");
    print_hex("      ", s_pubkey3, 64);
    printf("\n");

    /* Slot 1: Write random HMAC key (config/Azure SAS) */
    printf("    Slot 1 — Writing random HMAC key (config auth / Azure SAS)...\n");
    esp_fill_random(s_hmac_key1, sizeof(s_hmac_key1));
    CHECK_STATUS(atcab_write_zone(ATCA_ZONE_DATA, 1, 0, 0, s_hmac_key1, 32),
                 "write slot 1");
    printf("    Slot 1 HMAC key (SAVE THIS — needed for OTA config and Azure):\n");
    print_hex("      ", s_hmac_key1, 32);
    printf("\n");

    /* Slot 4: Write random HMAC key (PSK device auth, primary) */
    printf("    Slot 4 — Writing random HMAC key (PSK auth primary)...\n");
    esp_fill_random(s_hmac_key4, sizeof(s_hmac_key4));
    CHECK_STATUS(atcab_write_zone(ATCA_ZONE_DATA, 4, 0, 0, s_hmac_key4, 32),
                 "write slot 4");
    printf("    Slot 4 HMAC key:\n");
    print_hex("      ", s_hmac_key4, 32);
    printf("\n");

    /* Slot 5: Write random HMAC key (PSK device auth, secondary) */
    printf("    Slot 5 — Writing random HMAC key (PSK auth secondary)...\n");
    esp_fill_random(s_hmac_key5, sizeof(s_hmac_key5));
    CHECK_STATUS(atcab_write_zone(ATCA_ZONE_DATA, 5, 0, 0, s_hmac_key5, 32),
                 "write slot 5");
    printf("    Slot 5 HMAC key:\n");
    print_hex("      ", s_hmac_key5, 32);
    printf("\n");

    /* Slot 6: Write random AES-128 key for credential encryption.
     * Key never leaves chip after data lock — NOT printed. */
    {
        uint8_t aes_key[32] = {0};
        esp_fill_random(aes_key, 16);
        CHECK_STATUS(atcab_write_zone(ATCA_ZONE_DATA, 6, 0, 0, aes_key, 32),
                     "write slot 6 AES key");
        printf("    Slot 6 — AES-128 key written (credential encryption, NOT printed).\n\n");
        memset(aes_key, 0, sizeof(aes_key));
    }

    /* Slot 7: Write random AES-128 key for key rotation / second domain.
     * Key never leaves chip after data lock — NOT printed. */
    {
        uint8_t rand_buf[32] = {0};
        CHECK_STATUS(atcab_random(rand_buf), "atcab_random for slot 7");
        memset(&rand_buf[16], 0, 16);
        CHECK_STATUS(atcab_write_zone(ATCA_ZONE_DATA, 7, 0, 0, rand_buf, 32),
                     "write slot 7 AES key");
        printf("    Slot 7 — AES-128 rotation key written (NOT printed).\n\n");
        memset(rand_buf, 0, sizeof(rand_buf));
    }

    /* Slot 13: Write random 32-byte HMAC key (KDF master) */
    {
        uint8_t key13[32];
        CHECK_STATUS(atcab_random(key13), "atcab_random for slot 13");
        CHECK_STATUS(atcab_write_zone(ATCA_ZONE_DATA, 13, 0, 0, key13, 32),
                     "write slot 13");
        printf("    Slot 13 — KDF master HMAC key written.\n");
        printf("    Slot 13 HMAC key (SAVE THIS):\n");
        print_hex("      ", key13, 32);
        printf("\n");
        memset(key13, 0, sizeof(key13));
    }

    /* Slot 15: Write random 32-byte HMAC key (future auth) */
    {
        uint8_t key15[32];
        CHECK_STATUS(atcab_random(key15), "atcab_random for slot 15");
        CHECK_STATUS(atcab_write_zone(ATCA_ZONE_DATA, 15, 0, 0, key15, 32),
                     "write slot 15");
        printf("    Slot 15 — Future auth HMAC key written.\n");
        printf("    Slot 15 HMAC key (SAVE THIS):\n");
        print_hex("      ", key15, 32);
        printf("\n");
        memset(key15, 0, sizeof(key15));
    }

    /* Slot 8: Skip — certificate can be written later */
    printf("    Slot 8 — Skipped (certificate can be provisioned later).\n\n");
}

static void phase5_lock_data(void)
{
    bool config_locked = false, data_locked = false;
    atcab_is_locked(LOCK_ZONE_CONFIG, &config_locked);
    atcab_is_locked(LOCK_ZONE_DATA, &data_locked);

    if (!config_locked) {
        printf("[Phase 5] Cannot lock data — config zone not locked.\n\n");
        return;
    }
    if (data_locked) {
        printf("[Phase 5] Data zone already locked — skipping.\n\n");
        return;
    }

    printf("[Phase 5] Lock data zone\n");
    printf("\n");
    printf("    !!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!\n");
    printf("    !! WARNING: This is PERMANENT and IRREVERSIBLE.   !!\n");
    printf("    !! Secret keys in slots 0,1,3,4,5,6,7,13,15      !!\n");
    printf("    !! can NEVER be read or changed after locking.    !!\n");
    printf("    !! Writable slots: 2,8,9,10,11,12,14              !!\n");
    printf("    !!                                                 !!\n");
    printf("    !! Make sure you have SAVED all keys displayed    !!\n");
    printf("    !! above before proceeding!                       !!\n");
    printf("    !!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!\n");
    printf("\n");

    if (!wait_for_confirmation("LOCK DATA")) {
        return;
    }

    CHECK_STATUS(atcab_lock_data_zone(), "atcab_lock_data_zone");

    /* Verify */
    atcab_is_locked(LOCK_ZONE_DATA, &data_locked);
    if (!data_locked) {
        printf("    FAILED: Data zone is still unlocked after lock command!\n");
        return;
    }
    printf("    Data zone locked successfully.\n\n");
}

static void phase6_verify(void)
{
    bool config_locked = false, data_locked = false;
    atcab_is_locked(LOCK_ZONE_CONFIG, &config_locked);
    atcab_is_locked(LOCK_ZONE_DATA, &data_locked);

    if (!config_locked || !data_locked) {
        printf("[Phase 6] Cannot verify — both zones must be locked.\n");
        printf("          Config: %s, Data: %s\n\n",
               config_locked ? "locked" : "UNLOCKED",
               data_locked   ? "locked" : "UNLOCKED");
        return;
    }

    printf("[Phase 6] Verification...\n\n");
    int pass = 0, fail = 0;

    /* Test 1: ECDSA sign with slot 0 */
    {
        uint8_t digest[32];
        memset(digest, 0xAA, sizeof(digest));
        uint8_t sig[64];
        ATCA_STATUS s = atcab_sign(0, digest, sig);
        if (s == ATCA_SUCCESS) {
            printf("    [PASS] ECDSA sign (slot 0)\n");
            pass++;
        } else {
            printf("    [FAIL] ECDSA sign (slot 0): error 0x%02X\n", s);
            fail++;
        }

        /* Test 2: ECDSA verify with the public key from slot 0 */
        uint8_t pubkey[64];
        ATCA_STATUS s2 = atcab_get_pubkey(0, pubkey);
        if (s == ATCA_SUCCESS && s2 == ATCA_SUCCESS) {
            bool is_verified = false;
            ATCA_STATUS sv = atcab_verify_extern(digest, sig, pubkey, &is_verified);
            if (sv == ATCA_SUCCESS && is_verified) {
                printf("    [PASS] ECDSA verify (slot 0 pubkey)\n");
                pass++;
            } else {
                printf("    [FAIL] ECDSA verify (slot 0): error 0x%02X, verified=%d\n",
                       sv, is_verified);
                fail++;
            }
        } else {
            printf("    [FAIL] ECDSA verify (could not get pubkey): sign=0x%02X, pubkey=0x%02X\n",
                   s, s2);
            fail++;
        }
    }

    /* Test 3: HMAC-SHA256 with slot 1 */
    {
        const uint8_t test_data[] = "ATECC608B provisioning test";
        uint8_t hmac[32];
        ATCA_STATUS s = atcab_sha_hmac(test_data, sizeof(test_data) - 1,
                                        1, hmac, SHA_MODE_TARGET_TEMPKEY);
        if (s == ATCA_SUCCESS) {
            printf("    [PASS] HMAC-SHA256 (slot 1)\n");
            pass++;
        } else {
            printf("    [FAIL] HMAC-SHA256 (slot 1): error 0x%02X\n", s);
            fail++;
        }
    }

    /* Test 4: HMAC-SHA256 with slot 4 */
    {
        const uint8_t test_data[] = "PSK authentication test";
        uint8_t hmac[32];
        ATCA_STATUS s = atcab_sha_hmac(test_data, sizeof(test_data) - 1,
                                        4, hmac, SHA_MODE_TARGET_TEMPKEY);
        if (s == ATCA_SUCCESS) {
            printf("    [PASS] HMAC-SHA256 (slot 4)\n");
            pass++;
        } else {
            printf("    [FAIL] HMAC-SHA256 (slot 4): error 0x%02X\n", s);
            fail++;
        }
    }

    /* Test 5: HMAC consistency — same input produces same output */
    {
        const uint8_t test_data[] = "consistency check";
        uint8_t hmac_a[32], hmac_b[32];
        ATCA_STATUS sa = atcab_sha_hmac(test_data, sizeof(test_data) - 1,
                                         4, hmac_a, SHA_MODE_TARGET_TEMPKEY);
        ATCA_STATUS sb = atcab_sha_hmac(test_data, sizeof(test_data) - 1,
                                         4, hmac_b, SHA_MODE_TARGET_TEMPKEY);
        if (sa == ATCA_SUCCESS && sb == ATCA_SUCCESS &&
            memcmp(hmac_a, hmac_b, 32) == 0) {
            printf("    [PASS] HMAC consistency (slot 4: same input = same output)\n");
            pass++;
        } else {
            printf("    [FAIL] HMAC consistency (slot 4)\n");
            fail++;
        }
    }

    /* Test 6: GenPubKey — read back slot 0 public key */
    {
        uint8_t pubkey[64];
        ATCA_STATUS s = atcab_get_pubkey(0, pubkey);
        if (s == ATCA_SUCCESS) {
            printf("    [PASS] GenPubKey (slot 0)\n");
            pass++;
        } else {
            printf("    [FAIL] GenPubKey (slot 0): error 0x%02X\n", s);
            fail++;
        }
    }

    /* Test 7: HMAC-SHA256 (slot 5) — PSK backup */
    {
        const uint8_t test_data[] = "PSK backup authentication test";
        uint8_t hmac[32];
        ATCA_STATUS s = atcab_sha_hmac(test_data, sizeof(test_data) - 1,
                                        5, hmac, SHA_MODE_TARGET_TEMPKEY);
        if (s == ATCA_SUCCESS) {
            printf("    [PASS] HMAC-SHA256 (slot 5)\n"); pass++;
        } else {
            printf("    [FAIL] HMAC-SHA256 (slot 5): error 0x%02X\n", s); fail++;
        }
    }

    /* Test 8: ECDSA sign (slot 3) — ephemeral TLS key */
    {
        uint8_t digest[32], sig[64];
        memset(digest, 0xBB, 32);
        ATCA_STATUS s = atcab_sign(3, digest, sig);
        if (s == ATCA_SUCCESS) {
            printf("    [PASS] ECDSA sign (slot 3)\n"); pass++;
        } else {
            printf("    [FAIL] ECDSA sign (slot 3): error 0x%02X\n", s); fail++;
        }
    }

    /* Test 9: AES-128-GCM encrypt+decrypt roundtrip (slot 6) */
    {
        uint8_t plaintext[16] = "AES-GCM-TEST!!";
        uint8_t iv[12], ciphertext[16], tag[16], decrypted[16];
        esp_fill_random(iv, sizeof(iv));

        atca_aes_gcm_ctx_t ctx;
        ATCA_STATUS s = atcab_aes_gcm_init(&ctx, 6, 0, iv, sizeof(iv));
        if (s != ATCA_SUCCESS) { printf("    [FAIL] AES-GCM init (slot 6): 0x%02X\n", s); fail++; goto skip_aes6_m; }

        s = atcab_aes_gcm_encrypt_update(&ctx, plaintext, 16, ciphertext);
        if (s != ATCA_SUCCESS) { printf("    [FAIL] AES-GCM encrypt (slot 6): 0x%02X\n", s); fail++; goto skip_aes6_m; }

        s = atcab_aes_gcm_encrypt_finish(&ctx, tag, sizeof(tag));
        if (s != ATCA_SUCCESS) { printf("    [FAIL] AES-GCM finish (slot 6): 0x%02X\n", s); fail++; goto skip_aes6_m; }

        s = atcab_aes_gcm_init(&ctx, 6, 0, iv, sizeof(iv));
        if (s != ATCA_SUCCESS) { printf("    [FAIL] AES-GCM dec init (slot 6): 0x%02X\n", s); fail++; goto skip_aes6_m; }

        s = atcab_aes_gcm_decrypt_update(&ctx, ciphertext, 16, decrypted);
        if (s != ATCA_SUCCESS) { printf("    [FAIL] AES-GCM decrypt (slot 6): 0x%02X\n", s); fail++; goto skip_aes6_m; }

        bool is_verified6 = false;
        s = atcab_aes_gcm_decrypt_finish(&ctx, tag, sizeof(tag), &is_verified6);
        if (s == ATCA_SUCCESS && is_verified6 && memcmp(plaintext, decrypted, 16) == 0) {
            printf("    [PASS] AES-128-GCM roundtrip (slot 6)\n"); pass++;
        } else {
            printf("    [FAIL] AES-GCM roundtrip (slot 6): 0x%02X verified=%d\n", s, is_verified6); fail++;
        }
    }
skip_aes6_m:

    /* Test 10: AES-128-GCM encrypt+decrypt roundtrip (slot 7) */
    {
        uint8_t plaintext[16] = "AES-ROTATE-TST!";
        uint8_t iv[12], ciphertext[16], tag[16], decrypted[16];
        esp_fill_random(iv, sizeof(iv));

        atca_aes_gcm_ctx_t ctx;
        ATCA_STATUS s = atcab_aes_gcm_init(&ctx, 7, 0, iv, sizeof(iv));
        if (s != ATCA_SUCCESS) { printf("    [FAIL] AES-GCM init (slot 7): 0x%02X\n", s); fail++; goto skip_aes7_m; }

        s = atcab_aes_gcm_encrypt_update(&ctx, plaintext, 16, ciphertext);
        if (s != ATCA_SUCCESS) { printf("    [FAIL] AES-GCM encrypt (slot 7): 0x%02X\n", s); fail++; goto skip_aes7_m; }

        s = atcab_aes_gcm_encrypt_finish(&ctx, tag, sizeof(tag));
        if (s != ATCA_SUCCESS) { printf("    [FAIL] AES-GCM finish (slot 7): 0x%02X\n", s); fail++; goto skip_aes7_m; }

        s = atcab_aes_gcm_init(&ctx, 7, 0, iv, sizeof(iv));
        if (s != ATCA_SUCCESS) { printf("    [FAIL] AES-GCM dec init (slot 7): 0x%02X\n", s); fail++; goto skip_aes7_m; }

        s = atcab_aes_gcm_decrypt_update(&ctx, ciphertext, 16, decrypted);
        if (s != ATCA_SUCCESS) { printf("    [FAIL] AES-GCM decrypt (slot 7): 0x%02X\n", s); fail++; goto skip_aes7_m; }

        bool is_verified7 = false;
        s = atcab_aes_gcm_decrypt_finish(&ctx, tag, sizeof(tag), &is_verified7);
        if (s == ATCA_SUCCESS && is_verified7 && memcmp(plaintext, decrypted, 16) == 0) {
            printf("    [PASS] AES-128-GCM roundtrip (slot 7)\n"); pass++;
        } else {
            printf("    [FAIL] AES-GCM roundtrip (slot 7): 0x%02X verified=%d\n", s, is_verified7); fail++;
        }
    }
skip_aes7_m:

    /* Test 11: HMAC-SHA256 (slot 13) — KDF master key */
    {
        const uint8_t test_data[] = "KDF master key test";
        uint8_t hmac[32];
        ATCA_STATUS s = atcab_sha_hmac(test_data, sizeof(test_data) - 1,
                                        13, hmac, SHA_MODE_TARGET_TEMPKEY);
        if (s == ATCA_SUCCESS) {
            printf("    [PASS] HMAC-SHA256 (slot 13)\n"); pass++;
        } else {
            printf("    [FAIL] HMAC-SHA256 (slot 13): error 0x%02X\n", s); fail++;
        }
    }

    /* Test 12: HMAC-SHA256 (slot 15) — future auth key */
    {
        const uint8_t test_data[] = "Future auth key test";
        uint8_t hmac[32];
        ATCA_STATUS s = atcab_sha_hmac(test_data, sizeof(test_data) - 1,
                                        15, hmac, SHA_MODE_TARGET_TEMPKEY);
        if (s == ATCA_SUCCESS) {
            printf("    [PASS] HMAC-SHA256 (slot 15)\n"); pass++;
        } else {
            printf("    [FAIL] HMAC-SHA256 (slot 15): error 0x%02X\n", s); fail++;
        }
    }

    /* Test 13: Counter increment + read (counter 0) */
    {
        uint32_t count_before = 0, count_after = 0;
        ATCA_STATUS sr = atcab_counter_read(0, &count_before);
        ATCA_STATUS si = atcab_counter_increment(0, &count_after);
        if (sr == ATCA_SUCCESS && si == ATCA_SUCCESS && count_after == count_before + 1) {
            printf("    [PASS] Counter 0 increment (%lu -> %lu)\n",
                   (unsigned long)count_before, (unsigned long)count_after);
            pass++;
        } else {
            printf("    [FAIL] Counter 0: read=0x%02X inc=0x%02X before=%lu after=%lu\n",
                   sr, si, (unsigned long)count_before, (unsigned long)count_after);
            fail++;
        }
    }

    /* Test 14: Random number quality */
    {
        uint8_t rand_buf[32];
        ATCA_STATUS s = atcab_random(rand_buf);
        if (s != ATCA_SUCCESS) {
            printf("    [FAIL] atcab_random: error 0x%02X\n", s); fail++;
        } else {
            uint8_t all_ff[32], all_00[32];
            memset(all_ff, 0xFF, 32);
            memset(all_00, 0x00, 32);
            if (memcmp(rand_buf, all_ff, 32) == 0 || memcmp(rand_buf, all_00, 32) == 0) {
                printf("    [FAIL] RNG quality — output is all-FF or all-00\n"); fail++;
            } else {
                printf("    [PASS] RNG quality (atcab_random)\n"); pass++;
            }
        }
    }

    printf("\n    Results: %d PASS, %d FAIL\n", pass, fail);
    if (fail == 0) {
        printf("\n");
        printf("============================================================\n");
        printf("  PROVISIONING COMPLETE\n");
        printf("============================================================\n");
        printf("\n");
        printf("  Serial Number: ");
        for (int i = 0; i < 9; i++) printf("%02X", s_serial[i]);
        printf("\n\n");
        printf("  SAVE ALL KEY MATERIAL FROM THE OUTPUT ABOVE.\n");
        printf("  These keys CANNOT be recovered from the chip.\n");
        printf("\n");
        printf("  Next steps:\n");
        printf("  1. Flash the gateway firmware back:\n");
        printf("       cd iotesp32 && idf.py -p /dev/ttyACM0 flash monitor\n");
        printf("  2. Run tests:\n");
        printf("       ./run_device_tests.sh --test ST001\n");
        printf("============================================================\n");
    } else {
        printf("\n    WARNING: %d test(s) FAILED. Check wiring and config.\n", fail);
    }
}

/* -----------------------------------------------------------------------
 * Main
 * ----------------------------------------------------------------------- */

void app_main(void)
{
    /* Brief delay to let serial console attach */
    vTaskDelay(pdMS_TO_TICKS(2000));

    phase1_read_info();
    phase2_write_config();
    phase3_lock_config();
    phase4_generate_keys();
    phase5_lock_data();
    phase6_verify();

    /* Clean up */
    atcab_release();

    printf("\nProvisioning firmware done. You may now flash the gateway firmware.\n");

    /* Idle forever */
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}
