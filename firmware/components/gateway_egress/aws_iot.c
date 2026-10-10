/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"
#include "message.h"
#include "tls_helper.h"
#include "security_mgr.h"
#include "esp_log.h"
#include "esp_http_client.h"
#ifdef CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
#include "esp_crt_bundle.h"
#endif
#include "cJSON.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "aws_iot";

typedef struct {
    char endpoint[128];    /* e.g. xxxx-ats.iot.us-east-1.amazonaws.com */
    char thing_name[64];
    char topic_prefix[64];
    bool include_device_id;
    char ca_cert_pem[2048];     /* custom CA cert PEM (testing / private PKI) */
    char client_key_pem[2048];  /* EC private key PEM for mTLS handshake */
} aws_iot_ctx_t;

static esp_err_t aws_iot_init(const cJSON *config, void **ctx)
{
    aws_iot_ctx_t *c = calloc(1, sizeof(aws_iot_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *j;
    j = cJSON_GetObjectItem(config, "endpoint");
    if (cJSON_IsString(j)) strncpy(c->endpoint, j->valuestring, sizeof(c->endpoint) - 1);

    j = cJSON_GetObjectItem(config, "thing_name");
    if (cJSON_IsString(j)) strncpy(c->thing_name, j->valuestring, sizeof(c->thing_name) - 1);

    j = cJSON_GetObjectItem(config, "topic_prefix");
    if (cJSON_IsString(j)) strncpy(c->topic_prefix, j->valuestring, sizeof(c->topic_prefix) - 1);

    j = cJSON_GetObjectItem(config, "include_device_id");
    c->include_device_id = cJSON_IsTrue(j);

    j = cJSON_GetObjectItem(config, "ca_cert_pem");
    if (cJSON_IsString(j))
        strncpy(c->ca_cert_pem, j->valuestring, sizeof(c->ca_cert_pem) - 1);

    j = cJSON_GetObjectItem(config, "client_key_pem");
    if (cJSON_IsString(j))
        strncpy(c->client_key_pem, j->valuestring, sizeof(c->client_key_pem) - 1);

    ESP_LOGI(TAG, "AWS IoT: endpoint=%s thing=%s", c->endpoint, c->thing_name);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t aws_iot_send(void *ctx, const message_envelope_t *msg)
{
    aws_iot_ctx_t *c = (aws_iot_ctx_t *)ctx;

    /*
     * AWS IoT HTTPS publish API:
     * POST https://{endpoint}:8443/topics/{topic}?qos=1
     * Auth: mTLS (client certificate from ATECC608C slot 8 + private key)
     *
     * AWS requires TLS 1.2+ with ECDHE-ECDSA cipher suites and SNI.
     * esp_http_client sends SNI automatically when given a hostname URL.
     */
    char topic[128];
    if (c->include_device_id && msg->device_id[0]) {
        snprintf(topic, sizeof(topic), "%s/%s", c->topic_prefix, msg->device_id);
    } else {
        strncpy(topic, c->topic_prefix, sizeof(topic) - 1);
    }

    /*
     * ATECC opaque key path: when client_key_pem is empty and ATECC is
     * available, use tls_helper_https_post_atecc() which performs mTLS with
     * the slot 0 private key (never leaves the chip).
     */
#ifdef CONFIG_ATCA_MBEDTLS_ECDSA
    if (!c->client_key_pem[0] && security_mgr_is_available()) {
        char path[256];
        snprintf(path, sizeof(path), "/topics/%s?qos=1", topic);

        int http_status = 0;
        esp_err_t err = tls_helper_https_post_atecc(
            c->endpoint, "8443", path,
            c->ca_cert_pem[0] ? c->ca_cert_pem : NULL,
            "application/octet-stream",
            NULL,   /* no Authorization header — mTLS is the auth */
            msg->payload, msg->payload_len,
            &http_status, NULL, 0, NULL);

        if (err == ESP_OK && (http_status < 200 || http_status >= 300)) {
            ESP_LOGW(TAG, "AWS returned HTTP %d", http_status);
            err = ESP_FAIL;
        }
        return err;
    }
#endif

    /* Fallback: PEM key from config (for testing or when ATECC not available). */
    char url[384];
    snprintf(url, sizeof(url), "https://%s:8443/topics/%s?qos=1",
             c->endpoint, topic);

    /* Read device cert from ATECC slot 8 for mTLS (heap-allocated per-call). */
    char *cert_pem = NULL;
    size_t cert_len = 0;
    if (c->client_key_pem[0] && security_mgr_is_available()) {
        cert_pem = malloc(TLS_HELPER_PEM_CERT_MAX);
        if (cert_pem) {
            esp_err_t cerr = tls_helper_get_device_cert_pem(cert_pem,
                                 TLS_HELPER_PEM_CERT_MAX, &cert_len);
            if (cerr != ESP_OK) {
                ESP_LOGW(TAG, "Failed to read ATECC cert: %s", esp_err_to_name(cerr));
                free(cert_pem);
                cert_pem = NULL;
            }
        }
    }

    esp_http_client_config_t http_cfg = {
        .url            = url,
        .method         = HTTP_METHOD_POST,
        .timeout_ms     = 10000,
        .transport_type = HTTP_TRANSPORT_OVER_SSL,
    };

    /* Server cert verification: custom CA or built-in bundle. */
    if (c->ca_cert_pem[0]) {
        http_cfg.cert_pem = c->ca_cert_pem;
        http_cfg.cert_len = strlen(c->ca_cert_pem) + 1;
    } else {
#ifdef CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
        http_cfg.crt_bundle_attach = esp_crt_bundle_attach;
#endif
    }

    /* mTLS client certificate + key. */
    if (cert_pem) {
        http_cfg.client_cert_pem = cert_pem;
        http_cfg.client_cert_len = cert_len;
        http_cfg.client_key_pem  = c->client_key_pem;
        http_cfg.client_key_len  = 0;  /* 0 → strlen for null-terminated PEM */
    }

    esp_http_client_handle_t client = esp_http_client_init(&http_cfg);
    if (!client) {
        free(cert_pem);
        return ESP_FAIL;
    }

    esp_http_client_set_header(client, "Content-Type", "application/octet-stream");
    esp_http_client_set_post_field(client, (const char *)msg->payload, msg->payload_len);

    esp_err_t err = esp_http_client_perform(client);
    if (err == ESP_OK) {
        int status = esp_http_client_get_status_code(client);
        if (status < 200 || status >= 300) {
            ESP_LOGW(TAG, "AWS returned HTTP %d", status);
            err = ESP_FAIL;
        }
    } else {
        ESP_LOGE(TAG, "AWS publish failed: %s", esp_err_to_name(err));
    }

    esp_http_client_cleanup(client);
    free(cert_pem);
    return err;
}

static void aws_iot_stop(void *ctx)
{
    if (ctx) {
        memset(ctx, 0, sizeof(aws_iot_ctx_t));
        free(ctx);
    }
}

const module_descriptor_t aws_iot_descriptor = {
    .name = "aws_iot",
    .type = MODULE_EGRESS,
    .init = aws_iot_init,
    .send = aws_iot_send,
    .stop = aws_iot_stop,
};

