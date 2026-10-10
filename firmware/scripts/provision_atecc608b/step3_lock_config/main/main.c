/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Step 3: Lock the ATECC608B config zone.
 * WARNING: This is PERMANENT and IRREVERSIBLE.
 * Requires typing "LOCK CONFIG" over serial to proceed. */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "cryptoauthlib.h"

static const char *TAG = "step3";

static int read_line(char *buf, size_t size)
{
    int idx = 0;
    while (idx < (int)size - 1) {
        int c = getchar();
        if (c == EOF) { vTaskDelay(pdMS_TO_TICKS(10)); continue; }
        if (c == '\n' || c == '\r') { putchar('\n'); fflush(stdout); break; }
        putchar(c); fflush(stdout);
        buf[idx++] = (char)c;
    }
    buf[idx] = '\0';
    return idx;
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(2000));

    printf("\n============================================================\n");
    printf("  Step 3: Lock Config Zone (IRREVERSIBLE)\n");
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
        printf("  Config zone is already LOCKED. Nothing to do.\n");
        goto done;
    }

    printf("  !!! WARNING: THIS IS PERMANENT AND IRREVERSIBLE !!!\n");
    printf("  !!! The slot configuration can NEVER be changed  !!!\n");
    printf("  !!! after locking.                               !!!\n\n");
    printf("  Make sure you ran step1 and verified the config\n");
    printf("  zone looks correct before proceeding.\n\n");
    printf("  Type exactly 'LOCK CONFIG' to proceed: ");
    fflush(stdout);

    char input[64];
    read_line(input, sizeof(input));

    if (strcmp(input, "LOCK CONFIG") != 0) {
        printf("  Aborted. (got '%s')\n", input);
        goto done;
    }

    s = atcab_lock_config_zone();
    if (s != ATCA_SUCCESS) { printf("FAILED: lock config 0x%02X\n", s); goto done; }

    atcab_is_locked(LOCK_ZONE_CONFIG, &config_locked);
    if (!config_locked) {
        printf("FAILED: config zone still unlocked after lock command!\n");
        goto done;
    }

    printf("  Config zone locked successfully.\n");
    printf("\n  Next: flash step4_generate_keys.\n");

done:
    atcab_release();
    printf("\n============================================================\n");
    while (1) vTaskDelay(pdMS_TO_TICKS(10000));
}
