/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "esp_err.h"
#include "cJSON.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initialize and start the OTA push server.
 *
 * This server exposes HTTP(S) endpoints for pushing firmware and ML model
 * updates directly to the gateway, without needing an external MQTT broker.
 *
 * The configuration JSON should contain:
 * {
 *   "enabled": true,
 *   "https": true,
 *   "port": 8444,
 *   "firmware_uri": "/ota/firmware",
 *   "model_uri": "/ota/model"
 * }
 *
 * @param config The ota_push configuration object from the system config.
 * @return ESP_OK on success, ESP_FAIL or other error otherwise.
 */
esp_err_t ota_push_server_init(const cJSON *config);

/**
 * @brief Stop the OTA push server and free resources.
 */
void ota_push_server_stop(void);

#ifdef __cplusplus
}
#endif
