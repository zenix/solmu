/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "esp_err.h"

/*
 * OTA configuration update via MQTT.
 *
 * Subscribes to "config/update" topic on the cloud MQTT broker.
 * Incoming messages contain:
 *   { "json": {...}, "version": N, "hmac": "hex-string" }
 *
 * Flow:
 * 1. Verify HMAC using ATECC608C slot 1
 * 2. Check version > stored version (monotonic replay protection)
 * 3. Validate JSON structure
 * 4. Write to NVS (OTA namespace, chunked)
 * 5. Trigger pipeline_router_reload()
 * 6. Persist new version counter to NVS
 * 7. Publish ack to "config/ack" topic
 */
esp_err_t ota_config_init(const char *broker_uri);
void      ota_config_stop(void);
