/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "esp_err.h"

/*
 * MQTT trigger for firmware OTA.
 *
 * Subscribes to "config/firmware_update" on the OTA broker.
 * Incoming messages contain:
 *   { "url": "http://...", "signature": "<base64 64-byte ECDSA sig>" }
 *
 * On receipt, calls ota_firmware_start() which:
 * 1. Downloads firmware from URL
 * 2. Verifies ECDSA signature against ATECC slot 10 (mandatory when ATECC present)
 * 3. Writes to inactive OTA partition
 * 4. Reboots into new firmware (bootloader rolls back on failure)
 *
 * Publishes status to "config/firmware_ack":
 *   { "status": "ok|downloading|failed|...", "detail": "..." }
 */
esp_err_t ota_firmware_mqtt_init(const char *broker_uri);
void      ota_firmware_mqtt_stop(void);
