/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Step 5: Lock the ATECC608B data zone.
 * WARNING: This is PERMANENT and IRREVERSIBLE.
 * After this, HMAC keys in slots 1,4,5 can NEVER be changed.
 * Requires typing "LOCK DATA" over serial to proceed. */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "cryptoauthlib.h"

static const char *TAG = "step5";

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
    printf("  Step 5: Lock Data Zone (IRREVERSIBLE)\n");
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
        printf("  Data zone is already LOCKED. Nothing to do.\n");
        goto done;
    }

    printf("  !!! WARNING: THIS IS PERMANENT AND IRREVERSIBLE !!!\n");
    printf("  !!! Secret keys in slots 0,1,3,4,5,6,7,13,15   !!!\n");
    printf("  !!! can NEVER be read or changed after locking.  !!!\n");
    printf("  !!! Writable slots: 2,8,9,10,11,12,14           !!!\n\n");
    printf("  Make sure you SAVED all key material from step 4.\n\n");
    printf("  Type exactly 'LOCK DATA' to proceed: ");
    fflush(stdout);

    char input[64];
    read_line(input, sizeof(input));

    if (strcmp(input, "LOCK DATA") != 0) {
        printf("  Aborted. (got '%s')\n", input);
        goto done;
    }

    s = atcab_lock_data_zone();
    if (s != ATCA_SUCCESS) { printf("FAILED: lock data 0x%02X\n", s); goto done; }

    atcab_is_locked(LOCK_ZONE_DATA, &data_locked);
    if (!data_locked) {
        printf("FAILED: data zone still unlocked after lock command!\n");
        goto done;
    }

    printf("  Data zone locked successfully.\n");
    printf("\n  Next: flash step6_verify to test all crypto operations.\n");

done:
    atcab_release();
    printf("\n============================================================\n");
    while (1) vTaskDelay(pdMS_TO_TICKS(10000));
}
