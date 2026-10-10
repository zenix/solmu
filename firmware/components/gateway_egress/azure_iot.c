/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"
#include "message.h"
#include "security_mgr.h"
#include "esp_log.h"
#include "esp_http_client.h"
#ifdef CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
#include "esp_crt_bundle.h"
#endif
#include "cJSON.h"
#include "mbedtls/base64.h"
#include "mbedtls/sha256.h"
#include <string.h>
#include <stdio.h>
#include <time.h>

static const char *TAG = "azure_iot";

typedef struct {
    char   hub_hostname[128];
    char   device_id[64];
    uint32_t sas_ttl_s;
    bool   include_device_id;
    char   ca_cert_pem[2048];   /* custom CA cert PEM (testing / private PKI) */

    char   sas_token[576];
    uint32_t sas_expires;
} azure_iot_ctx_t;

/*
 * RFC 3986 percent-encoding for Azure SAS resource URIs.
 * Azure requires the resource URI to be URL-encoded (lowercase) in both
 * the signing input and the sr= field of the SAS token.
 */
static size_t url_encode_azure(const char *in, char *out, size_t out_size)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t i = 0, j = 0;
    if (out_size == 0) return 0;
    while (in[i] && j + 4 < out_size) {
        unsigned char ch = (unsigned char)in[i];
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
            (ch >= '0' && ch <= '9') ||
            ch == '-' || ch == '_' || ch == '.' || ch == '~') {
            out[j++] = (char)ch;
        } else {
            out[j++] = '%';
            out[j++] = hex[ch >> 4];
            out[j++] = hex[ch & 0x0F];
        }
        i++;
    }
    out[j] = '\0';
    return j;
}

static esp_err_t generate_sas_token(azure_iot_ctx_t *c)
{
    /*
     * Azure SAS token format (per Microsoft docs):
     *   SharedAccessSignature sr={URL-encoded-URI}&sig={URL-encoded-sig}&se={expiry}
     *
     * stringToSign = URL-encode(lowercase(resourceURI)) + "\n" + expiry
     * signature    = Base64(HMAC-SHA256(key, stringToSign))
     *
     * The HMAC key is the raw 32-byte symmetric key in ATECC slot 1.
     */
    time_t now;
    time(&now);
    uint32_t expiry = (uint32_t)now + c->sas_ttl_s;

    /* Build raw resource URI (lowercase per Azure spec). */
    char resource_uri[256];
    snprintf(resource_uri, sizeof(resource_uri), "%s/devices/%s",
             c->hub_hostname, c->device_id);

    /* URL-encode the resource URI for signing input. */
    char encoded_uri[384];
    url_encode_azure(resource_uri, encoded_uri, sizeof(encoded_uri));

    char to_sign[448];
    int to_sign_len = snprintf(to_sign, sizeof(to_sign), "%s\n%lu",
                               encoded_uri, (unsigned long)expiry);

    uint8_t hmac[32];
    esp_err_t err = security_mgr_hmac_sha256(ATECC_SLOT_CONFIG_HMAC,
                                              (const uint8_t *)to_sign,
                                              (size_t)to_sign_len, hmac);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "HMAC failed (ATECC unavailable?), SAS token not generated");
        return err;
    }

    /* Base64 encode the HMAC */
    char sig_b64[64];
    size_t sig_b64_len = 0;
    mbedtls_base64_encode((unsigned char *)sig_b64, sizeof(sig_b64),
                          &sig_b64_len, hmac, 32);

    /* URL-encode the base64 signature (may contain + / =). */
    char sig_encoded[128];
    url_encode_azure(sig_b64, sig_encoded, sizeof(sig_encoded));

    snprintf(c->sas_token, sizeof(c->sas_token),
             "SharedAccessSignature sr=%s&sig=%s&se=%lu",
             encoded_uri, sig_encoded, (unsigned long)expiry);

    c->sas_expires = expiry;
    ESP_LOGI(TAG, "SAS token generated (ttl=%lus)", (unsigned long)c->sas_ttl_s);
    return ESP_OK;
}

static esp_err_t azure_iot_init(const cJSON *config, void **ctx)
{
    azure_iot_ctx_t *c = calloc(1, sizeof(azure_iot_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *j;
    j = cJSON_GetObjectItem(config, "hub_hostname");
    if (cJSON_IsString(j)) strncpy(c->hub_hostname, j->valuestring, sizeof(c->hub_hostname) - 1);

    j = cJSON_GetObjectItem(config, "device_id");
    if (cJSON_IsString(j)) strncpy(c->device_id, j->valuestring, sizeof(c->device_id) - 1);

    j = cJSON_GetObjectItem(config, "sas_ttl_s");
    c->sas_ttl_s = cJSON_IsNumber(j) ? (uint32_t)j->valueint : 3600;

    j = cJSON_GetObjectItem(config, "include_device_id");
    c->include_device_id = cJSON_IsTrue(j);

    j = cJSON_GetObjectItem(config, "ca_cert_pem");
    if (cJSON_IsString(j))
        strncpy(c->ca_cert_pem, j->valuestring, sizeof(c->ca_cert_pem) - 1);

    if (c->hub_hostname[0] == '\0') {
        ESP_LOGE(TAG, "Missing 'hub_hostname' — Azure IoT egress cannot function");
        free(c);
        return ESP_ERR_INVALID_ARG;
    }
    if (c->device_id[0] == '\0') {
        ESP_LOGE(TAG, "Missing 'device_id' — Azure IoT egress cannot function");
        free(c);
        return ESP_ERR_INVALID_ARG;
    }

    ESP_LOGI(TAG, "Azure IoT: hub=%s device=%s", c->hub_hostname, c->device_id);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t azure_iot_send(void *ctx, const message_envelope_t *msg)
{
    azure_iot_ctx_t *c = (azure_iot_ctx_t *)ctx;

    /* Refresh SAS token if needed */
    time_t now;
    time(&now);
    if (c->sas_token[0] == '\0' || (uint32_t)now >= c->sas_expires - 60) {
        esp_err_t err = generate_sas_token(c);
        if (err != ESP_OK) return err;
    }

    /*
     * Azure IoT Hub HTTPS API:
     * POST https://{hub}/devices/{device}/messages/events?api-version=2020-03-13
     * Authorization: {SAS token}
     */
    char url[384];
    snprintf(url, sizeof(url),
             "https://%s/devices/%s/messages/events?api-version=2020-03-13",
             c->hub_hostname, c->device_id);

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

    esp_http_client_handle_t client = esp_http_client_init(&http_cfg);
    if (!client) return ESP_FAIL;

    esp_http_client_set_header(client, "Authorization", c->sas_token);
    esp_http_client_set_header(client, "Content-Type", "application/octet-stream");

    if (c->include_device_id && msg->device_id[0]) {
        esp_http_client_set_header(client, "iothub-app-device-id", msg->device_id);
    }

    esp_http_client_set_post_field(client, (const char *)msg->payload, msg->payload_len);

    esp_err_t err = esp_http_client_perform(client);
    if (err == ESP_OK) {
        int status = esp_http_client_get_status_code(client);
        if (status < 200 || status >= 300) {
            ESP_LOGW(TAG, "Azure returned HTTP %d", status);
            err = ESP_FAIL;
        }
    } else {
        ESP_LOGE(TAG, "Azure publish failed: %s", esp_err_to_name(err));
    }

    esp_http_client_cleanup(client);
    return err;
}

static void azure_iot_stop(void *ctx)
{
    if (ctx) {
        memset(ctx, 0, sizeof(azure_iot_ctx_t));
        free(ctx);
    }
}

const module_descriptor_t azure_iot_descriptor = {
    .name = "azure_iot",
    .type = MODULE_EGRESS,
    .init = azure_iot_init,
    .send = azure_iot_send,
    .stop = azure_iot_stop,
};

