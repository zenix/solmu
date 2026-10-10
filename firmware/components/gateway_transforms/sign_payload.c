/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"
#include "message.h"
#include "security_mgr.h"
#include "esp_log.h"
#include "mbedtls/sha256.h"
#include <string.h>

static const char *TAG = "sign_pay";

static esp_err_t sign_payload_init(const cJSON *config, void **ctx)
{
    (void)config;
    *ctx = NULL;
    ESP_LOGI(TAG, "sign_payload initialized");
    return ESP_OK;
}

static esp_err_t sign_payload_process(void *ctx, message_envelope_t *msg)
{
    (void)ctx;

    if (!security_mgr_is_available()) {
        ESP_LOGW(TAG, "ATECC608C not available — skipping signature");
        return ESP_OK;
    }

    /* SHA-256 the payload */
    uint8_t digest[32];
    mbedtls_sha256(msg->payload, msg->payload_len, digest, 0);

    /* ECDSA sign via ATECC608C */
    uint8_t signature[64];
    esp_err_t err = security_mgr_ecdsa_sign(digest, signature);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "ECDSA sign failed: %s", esp_err_to_name(err));
        return err;
    }

    /* Append signature to payload if space permits */
    if (msg->payload_len + 64 <= MSG_PAYLOAD_MAX) {
        memcpy(&msg->payload[msg->payload_len], signature, 64);
        msg->payload_len += 64;
        msg->flags |= MSG_FLAG_SIGNED;
    } else {
        ESP_LOGW(TAG, "No space for signature in payload");
    }

    return ESP_OK;
}

const module_descriptor_t sign_payload_descriptor = {
    .name    = "sign_payload",
    .type    = MODULE_TRANSFORM,
    .init    = sign_payload_init,
    .process = sign_payload_process,
};

