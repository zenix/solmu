/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

/* Call very early in app_main — before the first esp_log.
 * Initializes RTC-noinit counters on first boot (magic guard).
 * If the last reset was ESP_RST_BROWNOUT, increments the lifetime
 * counter and emits an ESP_LOGE with the snapshot captured by the
 * ISR; otherwise emits an ESP_LOGI with reset_reason + counter. */
void brownout_diag_boot_check(void);

/* Call after wifi_prov_init() so the ISR can read the Wi-Fi state.
 * Registers an IRAM brownout callback via esp_brownout_register_callback. */
void brownout_diag_register(void);
