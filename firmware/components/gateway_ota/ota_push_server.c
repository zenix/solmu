/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ota_push_server.h"
#include "security_mgr.h"
#include "tls_helper.h"
#include "pipeline_router.h"
#include "config_manager.h"
#include "esp_log.h"
#include "esp_http_server.h"
#include "esp_https_server.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "mbedtls/sha256.h"
#include "mbedtls/base64.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <sys/param.h>
#include <string.h>

static const char *TAG = "ota_push";

#define TFLITE_PARTITION_LABEL  "tflite_model"

typedef struct {
    httpd_handle_t server;
    bool           is_https;
    char          *server_cert_pem;
    char           fw_uri[64];
    char           model_uri[64];
} ota_push_ctx_t;

static ota_push_ctx_t *s_ctx = NULL;

/* Utility: base64 decode */
static int base64_decode_sig(const char *in, uint8_t *out, size_t out_cap)
{
    size_t in_len = strlen(in);
    size_t out_len = 0;
    if (mbedtls_base64_decode(out, out_cap, &out_len, (const unsigned char *)in, in_len) != 0) {
        return -1;
    }
    return (int)out_len;
}

/* Utility: hex to bytes */
static int hex_to_bytes(const char *hex, uint8_t *out, size_t out_len)
{
    size_t hex_len = strlen(hex);
    if (hex_len / 2 > out_len) return -1;

    for (size_t i = 0; i < hex_len / 2; i++) {
        unsigned int byte;
        if (sscanf(&hex[i * 2], "%2x", &byte) != 1) return -1;
        out[i] = (uint8_t)byte;
    }
    return (int)(hex_len / 2);
}

/* ── Firmware Handler ────────────────────────────────────────────────────── */

static esp_err_t firmware_push_handler(httpd_req_t *req)
{
    char sig_b64[128] = {0};
    if (httpd_req_get_hdr_value_str(req, "X-Signature", sig_b64, sizeof(sig_b64)) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing X-Signature header");
        return ESP_FAIL;
    }

    uint8_t signature[64];
    if (base64_decode_sig(sig_b64, signature, sizeof(signature)) != 64) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid X-Signature");
        return ESP_FAIL;
    }

    if (!security_mgr_is_available()) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Security HW unavailable");
        return ESP_FAIL;
    }

    const esp_partition_t *update_part = esp_ota_get_next_update_partition(NULL);
    if (!update_part) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "No update partition");
        return ESP_FAIL;
    }

    esp_ota_handle_t ota_handle;
    esp_err_t err = esp_ota_begin(update_part, OTA_WITH_SEQUENTIAL_WRITES, &ota_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_begin failed: %s", esp_err_to_name(err));
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA begin failed");
        return ESP_FAIL;
    }

    mbedtls_sha256_context sha_ctx;
    mbedtls_sha256_init(&sha_ctx);
    mbedtls_sha256_starts(&sha_ctx, 0);

    char buf[1024];
    int remaining = req->content_len;
    while (remaining > 0) {
        int recv_len = httpd_req_recv(req, buf, MIN(remaining, sizeof(buf)));
        if (recv_len <= 0) {
            if (recv_len == HTTPD_SOCK_ERR_TIMEOUT) continue;
            ESP_LOGE(TAG, "Receive failed");
            esp_ota_abort(ota_handle);
            mbedtls_sha256_free(&sha_ctx);
            return ESP_FAIL;
        }

        err = esp_ota_write(ota_handle, buf, recv_len);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "esp_ota_write failed: %s", esp_err_to_name(err));
            esp_ota_abort(ota_handle);
            mbedtls_sha256_free(&sha_ctx);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA write failed");
            return ESP_FAIL;
        }
        
        mbedtls_sha256_update(&sha_ctx, (const uint8_t *)buf, recv_len);
        remaining -= recv_len;
    }

    uint8_t digest[32];
    mbedtls_sha256_finish(&sha_ctx, digest);
    mbedtls_sha256_free(&sha_ctx);

    err = security_mgr_ecdsa_verify(digest, signature, ATECC_SLOT_OTA_VERIFY_KEY);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Firmware signature verification failed");
        esp_ota_abort(ota_handle);
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Invalid signature");
        return ESP_FAIL;
    }

    err = esp_ota_end(ota_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_end failed: %s", esp_err_to_name(err));
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA end failed");
        return ESP_FAIL;
    }

    err = esp_ota_set_boot_partition(update_part);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_set_boot_partition failed: %s", esp_err_to_name(err));
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Set boot partition failed");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Firmware OTA successful. Rebooting...");
    httpd_resp_sendstr(req, "OK\n");

    vTaskDelay(pdMS_TO_TICKS(1000));
    esp_restart();
    return ESP_OK;
}

/* ── Model Handler ───────────────────────────────────────────────────────── */

static esp_err_t model_push_handler(httpd_req_t *req)
{
    char hmac_hex[128] = {0};
    if (httpd_req_get_hdr_value_str(req, "X-HMAC", hmac_hex, sizeof(hmac_hex)) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing X-HMAC header");
        return ESP_FAIL;
    }

    uint8_t expected_hmac[32];
    if (hex_to_bytes(hmac_hex, expected_hmac, sizeof(expected_hmac)) != 32) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid X-HMAC format");
        return ESP_FAIL;
    }

    if (!security_mgr_is_available()) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Security HW unavailable");
        return ESP_FAIL;
    }

    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, TFLITE_PARTITION_LABEL);
    if (!part) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Model partition not found");
        return ESP_FAIL;
    }

    if (req->content_len == 0 || req->content_len > part->size) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid model size");
        return ESP_FAIL;
    }

    /* Allocate buffer with 4 bytes padding capacity */
    size_t alloc_size = req->content_len;
    if (alloc_size % 4 != 0) {
        alloc_size += (4 - (alloc_size % 4));
    }
    
    uint8_t *staging = malloc(alloc_size);
    if (!staging) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
        return ESP_FAIL;
    }

    mbedtls_sha256_context sha_ctx;
    mbedtls_sha256_init(&sha_ctx);
    mbedtls_sha256_starts(&sha_ctx, 0);

    size_t written = 0;
    int remaining = req->content_len;
    while (remaining > 0) {
        int recv_len = httpd_req_recv(req, (char *)(staging + written), remaining);
        if (recv_len <= 0) {
            if (recv_len == HTTPD_SOCK_ERR_TIMEOUT) continue;
            free(staging);
            mbedtls_sha256_free(&sha_ctx);
            return ESP_FAIL;
        }
        mbedtls_sha256_update(&sha_ctx, staging + written, recv_len);
        written += recv_len;
        remaining -= recv_len;
    }

    uint8_t computed_hash[32];
    mbedtls_sha256_finish(&sha_ctx, computed_hash);
    mbedtls_sha256_free(&sha_ctx);

    esp_err_t err = security_mgr_hmac_verify(ATECC_SLOT_CONFIG_HMAC, computed_hash, 32, expected_hmac);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Model HMAC verification failed");
        free(staging);
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Invalid HMAC");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Model HMAC verified — writing to flash");
    pipeline_router_stop();

    err = esp_partition_erase_range(part, 0, part->size);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Model erase failed");
        free(staging);
        cJSON *cfg = config_manager_get();
        if (cfg) { pipeline_router_reload(cfg); pipeline_router_start(); cJSON_Delete(cfg); }
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Erase failed");
        return ESP_FAIL;
    }

    /* Pad to 4 bytes */
    size_t write_len = written;
    if (write_len % 4 != 0) {
        size_t pad = 4 - (write_len % 4);
        memset(staging + write_len, 0xFF, pad);
        write_len += pad;
    }

    err = esp_partition_write(part, 0, staging, write_len);
    free(staging);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Model write failed");
        cJSON *cfg = config_manager_get();
        if (cfg) { pipeline_router_reload(cfg); pipeline_router_start(); cJSON_Delete(cfg); }
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Write failed");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Model write successful. Reloading pipeline.");
    cJSON *cfg = config_manager_get();
    if (cfg) {
        pipeline_router_reload(cfg);
        pipeline_router_start();
        cJSON_Delete(cfg);
    }

    httpd_resp_sendstr(req, "OK\n");
    return ESP_OK;
}

/* ── Public API ──────────────────────────────────────────────────────────── */

esp_err_t ota_push_server_init(const cJSON *config)
{
    if (!config) return ESP_ERR_INVALID_ARG;
    if (s_ctx) return ESP_ERR_INVALID_STATE;

    s_ctx = calloc(1, sizeof(ota_push_ctx_t));
    if (!s_ctx) return ESP_ERR_NO_MEM;

    const cJSON *j_https = cJSON_GetObjectItem(config, "https");
    s_ctx->is_https = cJSON_IsTrue(j_https);

    const cJSON *j_port = cJSON_GetObjectItem(config, "port");
    uint16_t port = cJSON_IsNumber(j_port) ? (uint16_t)j_port->valueint : (s_ctx->is_https ? 8444 : 8081);

    const cJSON *j_fw = cJSON_GetObjectItem(config, "firmware_uri");
    strncpy(s_ctx->fw_uri, cJSON_IsString(j_fw) ? j_fw->valuestring : "/ota/firmware", sizeof(s_ctx->fw_uri) - 1);

    const cJSON *j_mdl = cJSON_GetObjectItem(config, "model_uri");
    strncpy(s_ctx->model_uri, cJSON_IsString(j_mdl) ? j_mdl->valuestring : "/ota/model", sizeof(s_ctx->model_uri) - 1);

    httpd_uri_t fw_uri = {
        .uri      = s_ctx->fw_uri,
        .method   = HTTP_POST,
        .handler  = firmware_push_handler,
        .user_ctx = NULL
    };

    httpd_uri_t mdl_uri = {
        .uri      = s_ctx->model_uri,
        .method   = HTTP_POST,
        .handler  = model_push_handler,
        .user_ctx = NULL
    };

    esp_err_t err;
    if (s_ctx->is_https) {
        httpd_ssl_config_t ssl_cfg = HTTPD_SSL_CONFIG_DEFAULT();
        ssl_cfg.port_secure = port;

        if (security_mgr_is_available()) {
            s_ctx->server_cert_pem = malloc(TLS_HELPER_PEM_CERT_MAX);
            if (s_ctx->server_cert_pem) {
                size_t pem_len = 0;
                if (tls_helper_get_device_cert_pem(s_ctx->server_cert_pem, TLS_HELPER_PEM_CERT_MAX, &pem_len) == ESP_OK) {
                    ssl_cfg.servercert = (const uint8_t *)s_ctx->server_cert_pem;
                    ssl_cfg.servercert_len = pem_len;
                    ssl_cfg.use_secure_element = true;
                    ESP_LOGI(TAG, "OTA push server loaded ATECC cert");
                } else {
                    ESP_LOGW(TAG, "Failed to load ATECC cert for OTA push");
                    free(s_ctx->server_cert_pem);
                    s_ctx->server_cert_pem = NULL;
                }
            }
        }
        
        err = httpd_ssl_start(&s_ctx->server, &ssl_cfg);
    } else {
        httpd_config_t http_cfg = HTTPD_DEFAULT_CONFIG();
        http_cfg.server_port = port;
        err = httpd_start(&s_ctx->server, &http_cfg);
    }

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start OTA push server: %s", esp_err_to_name(err));
        if (s_ctx->server_cert_pem) free(s_ctx->server_cert_pem);
        free(s_ctx);
        s_ctx = NULL;
        return err;
    }

    httpd_register_uri_handler(s_ctx->server, &fw_uri);
    httpd_register_uri_handler(s_ctx->server, &mdl_uri);

    ESP_LOGI(TAG, "OTA push server started on port %u (%s)", port, s_ctx->is_https ? "HTTPS" : "HTTP");
    return ESP_OK;
}

void ota_push_server_stop(void)
{
    if (s_ctx) {
        if (s_ctx->server) {
            if (s_ctx->is_https) {
                httpd_ssl_stop(s_ctx->server);
            } else {
                httpd_stop(s_ctx->server);
            }
        }
        if (s_ctx->server_cert_pem) {
            free(s_ctx->server_cert_pem);
        }
        free(s_ctx);
        s_ctx = NULL;
        ESP_LOGI(TAG, "OTA push server stopped");
    }
}
