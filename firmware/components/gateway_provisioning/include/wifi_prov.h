/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

/*
 * Initialize Wi-Fi provisioning.
 *
 * Credential priority:
 *   1. NVS namespace "wifi" (set via serial CLI or OTA)
 *   2. Compile-time CONFIG_ESP_WIFI_SSID / CONFIG_ESP_WIFI_PASSWORD
 *   3. If both empty — stay disconnected
 */
esp_err_t wifi_prov_init(void);

/*
 * Check if Wi-Fi is connected.
 */
bool wifi_prov_is_provisioned(void);

/*
 * Force re-provisioning (factory reset of Wi-Fi credentials).
 */
esp_err_t wifi_prov_reset(void);

/*
 * Block until Wi-Fi is connected (with timeout).
 * Returns ESP_OK if connected, ESP_ERR_TIMEOUT if not.
 */
esp_err_t wifi_prov_wait_connected(uint32_t timeout_ms);

/*
 * Store WiFi credentials in NVS. Password is encrypted via crypto_store
 * if ATECC is available, stored plaintext otherwise.
 * Sets locked=1 in NVS after successful write.
 */
esp_err_t wifi_prov_set_credentials(const char *ssid, const char *password);

/*
 * Read the current SSID from NVS into caller-supplied buffer.
 * Returns ESP_ERR_NOT_FOUND if no NVS credentials are stored.
 */
esp_err_t wifi_prov_get_ssid(char *ssid_buf, size_t buf_len);

/*
 * Erase WiFi credentials from NVS and set locked=0.
 */
esp_err_t wifi_prov_clear_credentials(void);

/*
 * Check if the device is in LOCKED state (credentials have been set).
 */
bool wifi_prov_is_locked(void);

/* ==== Brownout diagnostics ================================================
 * Tracks the Wi-Fi state for brownout snapshots.  Updated by the Wi-Fi
 * event handler; read from an IRAM-safe brownout ISR callback.  Single
 * writer + single reader — no locking.
 */
typedef enum {
    WIFI_PROV_BOD_NONE          = 0x00,
    WIFI_PROV_BOD_INIT          = 0x01,
    WIFI_PROV_BOD_STARTED       = 0x02,
    WIFI_PROV_BOD_CONNECTED     = 0x03,  /* auth/assoc OK, no IP yet */
    WIFI_PROV_BOD_GOT_IP        = 0x04,
    WIFI_PROV_BOD_DISCONNECTED  = 0x05,
} wifi_prov_bod_state_t;

extern volatile uint8_t g_wifi_prov_bod_state;
