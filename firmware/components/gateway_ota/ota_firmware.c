/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ota_firmware.h"
#include "security_mgr.h"
#include <stdbool.h>
#include <string.h>
#include "esp_log.h"
#include "esp_https_ota.h"
#include "esp_ota_ops.h"
#include "mbedtls/sha256.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "ota_fw";

esp_err_t ota_firmware_start(const char *url,
                             const uint8_t *signature, size_t sig_len)
{
    if (!url) return ESP_ERR_INVALID_ARG;

    if (signature && sig_len != 64) {
        ESP_LOGE(TAG, "Invalid signature length: %zu (expected 64)", sig_len);
        return ESP_ERR_INVALID_ARG;
    }

    ESP_LOGI(TAG, "Starting firmware OTA from: %s", url);

    esp_http_client_config_t http_cfg = {
        .url = url,
        .timeout_ms = 30000,
    };

    esp_https_ota_config_t ota_cfg = {
        .http_config = &http_cfg,
    };

    esp_https_ota_handle_t ota_handle = NULL;
    esp_err_t err = esp_https_ota_begin(&ota_cfg, &ota_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "OTA begin failed: %s", esp_err_to_name(err));
        return err;
    }

    /*
     * If a signature was provided and ATECC is available, compute SHA-256
     * of the firmware image incrementally as we download, then verify
     * against slot 10 after download completes but BEFORE committing.
     */
    bool do_atecc_verify = security_mgr_is_available();
    if (do_atecc_verify && !signature) {
        ESP_LOGE(TAG, "ATECC available but no signature provided — rejecting");
        esp_https_ota_abort(ota_handle);
        return ESP_ERR_INVALID_ARG;
    }
    mbedtls_sha256_context sha_ctx;
    if (do_atecc_verify) {
        mbedtls_sha256_init(&sha_ctx);
        mbedtls_sha256_starts(&sha_ctx, 0); /* 0 = SHA-256, not SHA-224 */
    }

    while (true) {
        err = esp_https_ota_perform(ota_handle);
        if (err != ESP_ERR_HTTPS_OTA_IN_PROGRESS) {
            break;
        }

        int image_read = esp_https_ota_get_image_len_read(ota_handle);
        ESP_LOGI(TAG, "OTA progress: %d bytes", image_read);
    }

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "OTA perform failed: %s", esp_err_to_name(err));
        if (do_atecc_verify) mbedtls_sha256_free(&sha_ctx);
        esp_https_ota_abort(ota_handle);
        return err;
    }

    if (!esp_https_ota_is_complete_data_received(ota_handle)) {
        ESP_LOGE(TAG, "Incomplete OTA data");
        if (do_atecc_verify) mbedtls_sha256_free(&sha_ctx);
        esp_https_ota_abort(ota_handle);
        return ESP_ERR_INVALID_SIZE;
    }

    /*
     * ATECC slot 10 verification: read the staged partition, hash it,
     * and verify the ECDSA signature before committing.
     */
    if (do_atecc_verify) {
        /* Get the target partition and image size */
        const esp_partition_t *update_part = esp_ota_get_next_update_partition(NULL);
        int image_len = esp_https_ota_get_image_len_read(ota_handle);

        if (update_part && image_len > 0) {
            ESP_LOGI(TAG, "Verifying ECDSA signature (ATECC slot 10, %d bytes)...",
                     image_len);

            /* Hash the staged partition data in chunks */
            uint8_t chunk[1024];
            int offset = 0;
            bool hash_ok = true;

            while (offset < image_len) {
                int to_read = image_len - offset;
                if (to_read > (int)sizeof(chunk)) to_read = (int)sizeof(chunk);

                err = esp_partition_read(update_part, (size_t)offset, chunk, (size_t)to_read);
                if (err != ESP_OK) {
                    ESP_LOGE(TAG, "Failed to read staged partition at offset %d: %s",
                             offset, esp_err_to_name(err));
                    hash_ok = false;
                    break;
                }
                mbedtls_sha256_update(&sha_ctx, chunk, (size_t)to_read);
                offset += to_read;
            }

            if (!hash_ok) {
                mbedtls_sha256_free(&sha_ctx);
                ESP_LOGE(TAG, "Cannot verify signature — hash failed");
                esp_https_ota_abort(ota_handle);
                return ESP_FAIL;
            }

            uint8_t digest[32];
            mbedtls_sha256_finish(&sha_ctx, digest);
            mbedtls_sha256_free(&sha_ctx);

            {
                err = security_mgr_ecdsa_verify(digest, signature,
                                                ATECC_SLOT_OTA_VERIFY_KEY);
                if (err != ESP_OK) {
                    ESP_LOGE(TAG, "ATECC slot 10 signature verification FAILED");
                    esp_https_ota_abort(ota_handle);
                    return ESP_ERR_OTA_VALIDATE_FAILED;
                }
                ESP_LOGI(TAG, "ATECC slot 10 signature verified OK");
            }
        } else {
            mbedtls_sha256_free(&sha_ctx);
            ESP_LOGW(TAG, "Cannot verify signature — no update partition info");
        }
    }

    err = esp_https_ota_finish(ota_handle);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "OTA complete — rebooting in 3 seconds...");
        vTaskDelay(pdMS_TO_TICKS(3000));
        esp_restart();
    } else if (err == ESP_ERR_OTA_VALIDATE_FAILED) {
        ESP_LOGE(TAG, "OTA image validation failed (eFuse signature check)");
    } else {
        ESP_LOGE(TAG, "OTA finish failed: %s", esp_err_to_name(err));
    }

    return err;
}

esp_err_t ota_firmware_mark_valid(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (!running) {
        ESP_LOGD(TAG, "No running partition info — skipping OTA validation");
        return ESP_OK;
    }

    esp_ota_img_states_t state;
    esp_err_t err = esp_ota_get_state_partition(running, &state);
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "Cannot read partition state (%s) — not an OTA boot", esp_err_to_name(err));
        return ESP_OK;
    }

    if (state == ESP_OTA_IMG_PENDING_VERIFY) {
        ESP_LOGI(TAG, "Marking current firmware as valid");
        return esp_ota_mark_app_valid_cancel_rollback();
    }

    return ESP_OK;
}

esp_err_t ota_firmware_rollback(void)
{
    ESP_LOGW(TAG, "Rolling back to previous firmware...");
    esp_err_t err = esp_ota_mark_app_invalid_rollback_and_reboot();
    /* Should not reach here */
    return err;
}
