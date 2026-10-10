/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "brownout_diag.h"

#include "esp_attr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_brownout.h"
#include "wifi_prov.h"

static const char *TAG = "bod_diag";

#define BOD_MAGIC 0xB0DB0DB0u

/* Brownout diagnostics — preserved across resets in RTC RAM.
 * Magic guards against first-boot garbage.  All fields are written
 * either at boot or from the brownout ISR (single writer each). */
RTC_NOINIT_ATTR static uint32_t s_bod_magic;
RTC_NOINIT_ATTR static uint32_t s_bod_count;
RTC_NOINIT_ATTR static uint32_t s_bod_last_uptime_ms;
RTC_NOINIT_ATTR static uint8_t  s_bod_last_wifi_state;

IRAM_ATTR static void on_brownout_isr(void)
{
    s_bod_last_uptime_ms  = (uint32_t)(esp_timer_get_time() / 1000);
    s_bod_last_wifi_state = g_wifi_prov_bod_state;
}

void brownout_diag_boot_check(void)
{
    if (s_bod_magic != BOD_MAGIC) {
        s_bod_magic           = BOD_MAGIC;
        s_bod_count           = 0;
        s_bod_last_uptime_ms  = 0;
        s_bod_last_wifi_state = WIFI_PROV_BOD_NONE;
    }
    esp_reset_reason_t rr = esp_reset_reason();
    if (rr == ESP_RST_BROWNOUT) {
        s_bod_count++;
        ESP_LOGE(TAG, "BROWNOUT #%lu — prev uptime=%lu ms, wifi_state=0x%02x",
                 (unsigned long)s_bod_count,
                 (unsigned long)s_bod_last_uptime_ms,
                 (unsigned)s_bod_last_wifi_state);
    } else {
        ESP_LOGI(TAG, "reset_reason=%d lifetime_brownouts=%lu",
                 (int)rr, (unsigned long)s_bod_count);
    }
}

void brownout_diag_register(void)
{
    esp_err_t err = esp_brownout_register_callback(on_brownout_isr);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Failed to register brownout callback: %s",
                 esp_err_to_name(err));
    }
}
