/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "esp_err.h"
#include "esp_http_server.h"
#include "message.h"
#include "ingress_auth.h"

typedef struct {
    char      device_id[32];
    uint8_t   device_flags;
} http_auth_result_t;

/*
 * Authenticate an HTTP request against the ingress auth store.
 *
 * Extraction order (first match wins):
 *   1. Authorization: Bearer <token>  + X-Device-Id header
 *   2. Authorization: Basic base64(device_id:secret)
 *   3. X-Device-Id + X-Device-Token headers
 *   4. X-Device-Id + X-Device-Signature + X-Device-Timestamp (HMAC)
 *
 * On success, populates out->device_id and out->device_flags.
 *
 * Returns ESP_OK            --- authentication succeeded
 *         ESP_ERR_NOT_FOUND --- unknown device / no identifying headers
 *         ESP_ERR_INVALID_STATE --- bad credentials
 *         ESP_ERR_INVALID_ARG   --- malformed auth header
 */
esp_err_t http_auth_authenticate(httpd_req_t *req,
                                 const ingress_auth_store_t *auth_store,
                                 http_auth_result_t *out);
