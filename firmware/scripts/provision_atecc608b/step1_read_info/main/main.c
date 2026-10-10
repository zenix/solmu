/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Step 1: Read ATECC608B chip info (READ-ONLY — no writes) */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "cryptoauthlib.h"

static const char *TAG = "step1";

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
    printf("  Step 1: Read ATECC608B Chip Info (read-only)\n");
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
        printf("FAILED: atcab_init error 0x%02X\n", s);
        return;
    }

    uint8_t rev[4];
    s = atcab_info(rev);
    if (s != ATCA_SUCCESS) { printf("FAILED: atcab_info error 0x%02X\n", s); goto done; }
    print_hex("  Revision:      ", rev, 4);
    printf("  Chip type:     ATECC608%c (rev byte 0x%02X)\n",
           rev[3] == 0x03 ? 'B' : rev[3] == 0x02 ? 'A' : '?', rev[3]);

    uint8_t serial[9];
    s = atcab_read_serial_number(serial);
    if (s != ATCA_SUCCESS) { printf("FAILED: read serial error 0x%02X\n", s); goto done; }
    print_hex("  Serial Number: ", serial, 9);

    bool config_locked = false, data_locked = false;
    atcab_is_locked(LOCK_ZONE_CONFIG, &config_locked);
    atcab_is_locked(LOCK_ZONE_DATA, &data_locked);
    printf("  Config Zone:   %s\n", config_locked ? "LOCKED" : "UNLOCKED");
    printf("  Data Zone:     %s\n", data_locked   ? "LOCKED" : "UNLOCKED");

    /* Dump full 128-byte config zone */
    uint8_t config[128];
    s = atcab_read_config_zone(config);
    if (s != ATCA_SUCCESS) { printf("FAILED: read config zone error 0x%02X\n", s); goto done; }

    printf("\n  Config zone (128 bytes):\n");
    for (int i = 0; i < 128; i += 16) {
        printf("    [%3d] ", i);
        for (int j = 0; j < 16; j++) printf("%02X ", config[i + j]);
        printf("\n");
    }

    printf("\n  SlotConfig (bytes 20-51):\n");
    for (int slot = 0; slot < 16; slot++) {
        int off = 20 + slot * 2;
        printf("    Slot %2d: 0x%02X 0x%02X\n", slot, config[off], config[off + 1]);
    }

    printf("\n  KeyConfig (bytes 96-127):\n");
    for (int slot = 0; slot < 16; slot++) {
        int off = 96 + slot * 2;
        printf("    Slot %2d: 0x%02X 0x%02X\n", slot, config[off], config[off + 1]);
    }

    printf("\n  Key config-zone fields:\n");
    printf("    AES_Enable  (byte 13):    0x%02X %s\n", config[13],
           (config[13] & 0x01) ? "[OK: AES enabled]" : "[WARNING: AES disabled!]");
    printf("    ChipMode    (byte 19):    0x%02X", config[19]);
    if (config[19] & 0x04) printf(" [WDG_LONG=1]");
    if (config[19] & 0x02) printf(" [TTL_Enable=1]");
    if (config[19] & 0x01) printf(" [I2C_Extra=1]");
    printf("\n");
    printf("    ChipOptions (byte 90-91): 0x%02X 0x%02X", config[90], config[91]);
    if (config[90] & 0x04) printf(" [KDF_AES_EN=1]");
    if (config[90] & 0x02) printf(" [IO_PROT_EN=1]");
    if (config[90] & 0x01) printf(" [POST_EN=1]");
    printf("\n");

    printf("\n  Done. This firmware made ZERO writes to the chip.\n");

done:
    atcab_release();
    printf("\n============================================================\n");
    while (1) vTaskDelay(pdMS_TO_TICKS(10000));
}
