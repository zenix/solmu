/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * gcp_wif.c — GCP Workload Identity Federation (X.509) egress.
 *
 * Uses mTLS to STS token exchange, then IAM generateIdToken, then POST
 * to a Cloud Run service with Bearer ID token.
 * Device cert can come from ATECC608C (slot 8) or from config.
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
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <stdbool.h>  /* FIX #12: explicit bool / true / false */
#include <string.h>
#include <stdlib.h>

static const char *TAG = "gcp_wif";

#define HTTP_RESP_BUF_MAX  2048

/* Response accumulator used inside the HTTP event handler. */
typedef struct {
    char  *buf;
    size_t size;
    size_t len;
} http_resp_ctx_t;

static esp_err_t http_event_collect_data(esp_http_client_event_t *e)
{
    http_resp_ctx_t *r = (http_resp_ctx_t *)e->user_data;
    if (e->event_id != HTTP_EVENT_ON_DATA || !r || !r->buf || e->data_len <= 0)
        return ESP_OK;
    size_t want = r->len + (size_t)e->data_len + 1;
    if (want > r->size) return ESP_OK;
    memcpy(r->buf + r->len, e->data, (size_t)e->data_len);
    r->len += (size_t)e->data_len;
    r->buf[r->len] = '\0';
    return ESP_OK;
}

/* X.509 WIF uses the mTLS STS endpoint per GCP docs. */
#define STS_URL             "https://sts.mtls.googleapis.com/v1/token"
#define IAM_CRED_BASE       "https://iamcredentials.googleapis.com/v1/projects/-/serviceAccounts/"
#define ID_TOKEN_CACHE_SEC  (55 * 60)
#define ID_TOKEN_MAX        2048
#define ACCESS_TOKEN_MAX    1024
#define AUDIENCE_MAX        256
#define SA_EMAIL_MAX        128
#define CLOUD_RUN_URL_MAX   256
#define KEY_PEM_MAX         2048

typedef struct {
    char   audience[AUDIENCE_MAX];
    char   service_account_email[SA_EMAIL_MAX];
    char   cloud_run_url[CLOUD_RUN_URL_MAX];
    char   client_key_pem[KEY_PEM_MAX];
    char   client_cert_pem[KEY_PEM_MAX];  /* optional; if empty use ATECC608C */
    bool   use_atecc_cert;
    char   sts_url[CLOUD_RUN_URL_MAX];    /* override STS endpoint (testing) */
    char   iam_base_url[CLOUD_RUN_URL_MAX]; /* override IAM endpoint (testing) */
    char   ca_cert_pem[KEY_PEM_MAX];      /* custom CA cert PEM (testing) */

    char    id_token[ID_TOKEN_MAX];
    int64_t id_token_expiry_sec;
    SemaphoreHandle_t mutex;
} gcp_wif_ctx_t;

/*
 * FIX #1: Volatile pointer prevents the compiler from eliding the zeroing
 * of sensitive buffers that are about to go out of scope or be freed.
 */
static void secure_zero(void *ptr, size_t len)
{
    volatile uint8_t *p = (volatile uint8_t *)ptr;
    while (len--) *p++ = 0;
}

/*
 * FIX #6: Cast xTaskGetTickCount() to int64_t BEFORE multiplying so the
 * intermediate result never wraps at the uint32_t boundary (~49 days at
 * CONFIG_FREERTOS_HZ=1000).
 */
static int64_t get_time_sec(void)
{
    return (int64_t)xTaskGetTickCount() * portTICK_PERIOD_MS / 1000;
}

/*
 * FIX #9: RFC 3986 percent-encoding.  Space encodes as %20, not '+'.
 * '+' is correct only for HTML form encoding (application/x-www-form-urlencoded
 * query strings in HTML), not for OAuth form bodies sent to Google APIs.
 */
static size_t url_encode(const char *in, char *out, size_t out_size)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t i = 0, j = 0;
    if (out_size == 0) return 0;
    /* Reserve 4 bytes: up to 3 for a percent-triplet + 1 for the null. */
    while (in[i] && j + 4 < out_size) {
        unsigned char c = (unsigned char)in[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out[j++] = (char)c;
        } else {
            out[j++] = '%';
            out[j++] = hex[c >> 4];
            out[j++] = hex[c & 0x0F];
        }
        i++;
    }
    out[j] = '\0';
    return j;
}

/*
 * Build the application/x-www-form-urlencoded body for the STS token exchange.
 * Identity comes from the mTLS client certificate; subject_token is empty.
 *
 * FIX #7: The static URN string constants contain ':' which must be
 * percent-encoded in a form body.  Use pre-encoded literals rather than
 * encoding at runtime to avoid allocating extra scratch space.
 */
static esp_err_t build_sts_body(const char *audience, char *body, size_t body_size)
{
    /* Pre-encoded for application/x-www-form-urlencoded (colons → %3A).
     * Per GCP WIF X.509 docs: subject_token_type is the standard mTLS URN,
     * and scope is required for the cloud-platform API. */
    const char *gt = "urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Atoken-exchange";
    const char *rt = "urn%3Aietf%3Aparams%3Aoauth%3Atoken-type%3Aaccess_token";
    const char *st = "urn%3Aietf%3Aparams%3Aoauth%3Atoken-type%3Amtls";
    const char *sc = "https%3A%2F%2Fwww.googleapis.com%2Fauth%2Fcloud-platform";

    char enc_aud[AUDIENCE_MAX * 3 + 1];
    url_encode(audience, enc_aud, sizeof(enc_aud));

    int n = snprintf(body, body_size,
                     "grant_type=%s"
                     "&requested_token_type=%s"
                     "&subject_token_type=%s"
                     "&subject_token="
                     "&audience=%s"
                     "&scope=%s",
                     gt, rt, st, enc_aud, sc);
    return (n > 0 && (size_t)n < body_size) ? ESP_OK : ESP_ERR_NO_MEM;
}

/*
 * POST to STS with mTLS; parse the JSON response for access_token.
 *
 * FIX #4: Device cert PEM is written into a heap buffer owned here, so
 *         concurrent callers no longer race on module-level static buffers
 *         inside tls_helper.
 * FIX #5: client_cert_len now includes the null terminator (as returned by
 *         tls_helper_get_device_cert_pem) so mbedTLS PEM parsing succeeds.
 */
static esp_err_t fetch_federated_token(gcp_wif_ctx_t *c,
                                       char *access_token, size_t token_size)
{
    const char *cert_pem   = NULL;
    size_t      cert_len   = 0;
    char       *cert_heap  = NULL;  /* heap buffer for the ATECC path */

    if (c->use_atecc_cert) {
        cert_heap = malloc(TLS_HELPER_PEM_CERT_MAX);
        if (!cert_heap) return ESP_ERR_NO_MEM;
        esp_err_t err = tls_helper_get_device_cert_pem(cert_heap,
                                                       TLS_HELPER_PEM_CERT_MAX,
                                                       &cert_len);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to get device cert from ATECC608C");
            free(cert_heap);
            return err;
        }
        cert_pem = cert_heap;
    } else if (c->client_cert_pem[0]) {
        cert_pem = c->client_cert_pem;
        /* +1: mbedTLS requires the null terminator counted in the length for PEM. */
        cert_len = strlen(cert_pem) + 1;
    } else {
        ESP_LOGE(TAG, "No client cert configured (ATECC or config)");
        return ESP_ERR_INVALID_STATE;
    }

    char body[1024];
    esp_err_t err = build_sts_body(c->audience, body, sizeof(body));
    if (err != ESP_OK) {
        free(cert_heap);
        return err;
    }

    /*
     * ATECC opaque key path: when client_key_pem is empty and ATECC is
     * available, use tls_helper_https_post_atecc() which performs mTLS with
     * the slot 0 private key (never leaves the chip).
     */
#ifdef CONFIG_ATCA_MBEDTLS_ECDSA
    if (!c->client_key_pem[0] && security_mgr_is_available()) {
        free(cert_heap);  /* tls_helper reads cert internally */

        /* Parse STS URL into host/port/path */
        const char *sts_ep = c->sts_url[0] ? c->sts_url : STS_URL;
        char sts_host[128] = {0};
        char sts_port[8] = "443";
        char sts_path[256] = "/v1/token";
        if (strncmp(sts_ep, "https://", 8) == 0) {
            const char *hp = sts_ep + 8;
            const char *slash = strchr(hp, '/');
            const char *colon = strchr(hp, ':');
            if (colon && (!slash || colon < slash)) {
                size_t hlen = colon - hp;
                if (hlen >= sizeof(sts_host)) hlen = sizeof(sts_host) - 1;
                memcpy(sts_host, hp, hlen);
                const char *pstart = colon + 1;
                const char *pend = slash ? slash : pstart + strlen(pstart);
                size_t plen = pend - pstart;
                if (plen >= sizeof(sts_port)) plen = sizeof(sts_port) - 1;
                memcpy(sts_port, pstart, plen);
                sts_port[plen] = '\0';
            } else if (slash) {
                size_t hlen = slash - hp;
                if (hlen >= sizeof(sts_host)) hlen = sizeof(sts_host) - 1;
                memcpy(sts_host, hp, hlen);
            } else {
                strncpy(sts_host, hp, sizeof(sts_host) - 1);
            }
            if (slash) strncpy(sts_path, slash, sizeof(sts_path) - 1);
        }

        char *resp_buf = malloc(HTTP_RESP_BUF_MAX);
        if (!resp_buf) return ESP_ERR_NO_MEM;
        size_t resp_len = 0;
        int http_status = 0;

        err = tls_helper_https_post_atecc(
            sts_host, sts_port, sts_path,
            c->ca_cert_pem[0] ? c->ca_cert_pem : NULL,
            "application/x-www-form-urlencoded",
            NULL,
            (const uint8_t *)body, strlen(body),
            &http_status,
            resp_buf, HTTP_RESP_BUF_MAX, &resp_len);

        if (err != ESP_OK || http_status != 200 || resp_len == 0) {
            ESP_LOGE(TAG, "STS token exchange failed err=%s status=%d len=%u",
                     esp_err_to_name(err), http_status, (unsigned)resp_len);
            free(resp_buf);
            return ESP_FAIL;
        }

        cJSON *root = cJSON_ParseWithLength(resp_buf, resp_len);
        free(resp_buf);
        if (!root) {
            ESP_LOGE(TAG, "STS response parse failed");
            return ESP_FAIL;
        }
        cJSON *access = cJSON_GetObjectItem(root, "access_token");
        if (!cJSON_IsString(access)) {
            cJSON_Delete(root);
            return ESP_FAIL;
        }
        strncpy(access_token, access->valuestring, token_size - 1);
        access_token[token_size - 1] = '\0';
        cJSON_Delete(root);
        return ESP_OK;
    }
#endif

    /* Fallback: PEM key from config. */
    if (!c->client_key_pem[0]) {
        ESP_LOGE(TAG, "client_key_pem required for mTLS (no ATECC mbedTLS support)");
        free(cert_heap);
        return ESP_ERR_INVALID_STATE;
    }

    http_resp_ctx_t resp = {
        .buf  = malloc(HTTP_RESP_BUF_MAX),
        .size = HTTP_RESP_BUF_MAX,
        .len  = 0,
    };
    if (!resp.buf) {
        free(cert_heap);
        return ESP_ERR_NO_MEM;
    }

    /* Use configurable STS URL for testing, default to compile-time constant. */
    const char *sts_endpoint = c->sts_url[0] ? c->sts_url : STS_URL;

    esp_http_client_config_t http_cfg = {
        .url              = sts_endpoint,
        .method           = HTTP_METHOD_POST,
        .timeout_ms       = 15000,
        .transport_type   = HTTP_TRANSPORT_OVER_SSL,
        .client_cert_pem  = cert_pem,
        .client_cert_len  = cert_len,   /* FIX #5: includes null terminator */
        .client_key_pem   = c->client_key_pem,
        .client_key_len   = 0,          /* 0 → ESP-IDF uses strlen (null-terminated PEM) */
        .event_handler    = http_event_collect_data,
        .user_data        = &resp,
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
    if (!client) {
        free(cert_heap);
        free(resp.buf);
        return ESP_ERR_NO_MEM;
    }
    esp_http_client_set_header(client, "Content-Type",
                               "application/x-www-form-urlencoded");
    esp_http_client_set_post_field(client, body, strlen(body));

    err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    free(cert_heap);  /* TLS handshake is complete; cert no longer needed */

    if (err != ESP_OK || status != 200 || resp.len == 0) {
        ESP_LOGE(TAG, "STS token exchange failed err=%s status=%d len=%u",
                 esp_err_to_name(err), status, (unsigned)resp.len);
        free(resp.buf);
        return ESP_FAIL;
    }

    cJSON *root = cJSON_ParseWithLength(resp.buf, resp.len);
    free(resp.buf);
    if (!root) {
        ESP_LOGE(TAG, "STS response parse failed");
        return ESP_FAIL;
    }
    cJSON *access = cJSON_GetObjectItem(root, "access_token");
    if (!cJSON_IsString(access)) {
        cJSON_Delete(root);
        return ESP_FAIL;
    }
    strncpy(access_token, access->valuestring, token_size - 1);
    access_token[token_size - 1] = '\0';
    cJSON_Delete(root);
    return ESP_OK;
}

/*
 * Exchange the federated access_token for a Cloud Run ID token.
 *
 * FIX #8 (partial): the Authorization header buffer is heap-allocated to
 * avoid placing ACCESS_TOKEN_MAX bytes on the task stack.
 */
static esp_err_t fetch_id_token(gcp_wif_ctx_t *c, const char *access_token,
                                char *id_token_out, size_t id_token_size)
{
    /* Use configurable IAM URL for testing, default to compile-time constant. */
    const char *iam_base = c->iam_base_url[0] ? c->iam_base_url : IAM_CRED_BASE;

    char url[384];
    int n = snprintf(url, sizeof(url), "%s%s:generateIdToken",
                     iam_base, c->service_account_email);
    if (n < 0 || (size_t)n >= sizeof(url)) return ESP_ERR_NO_MEM;

    cJSON *body_obj = cJSON_CreateObject();
    if (!body_obj) return ESP_ERR_NO_MEM;
    cJSON_AddStringToObject(body_obj, "audience", c->cloud_run_url);
    cJSON_AddBoolToObject(body_obj, "includeEmail", true);
    char *body_str = cJSON_PrintUnformatted(body_obj);
    cJSON_Delete(body_obj);
    if (!body_str) return ESP_ERR_NO_MEM;

    http_resp_ctx_t resp = {
        .buf  = malloc(HTTP_RESP_BUF_MAX),
        .size = HTTP_RESP_BUF_MAX,
        .len  = 0,
    };
    if (!resp.buf) {
        free(body_str);
        return ESP_ERR_NO_MEM;
    }

    /* Heap-allocate the auth header: avoids ACCESS_TOKEN_MAX bytes on the stack. */
    char *auth_header = malloc(ACCESS_TOKEN_MAX + 16);
    if (!auth_header) {
        free(body_str);
        free(resp.buf);
        return ESP_ERR_NO_MEM;
    }
    snprintf(auth_header, ACCESS_TOKEN_MAX + 16, "Bearer %s", access_token);

    esp_http_client_config_t http_cfg = {
        .url            = url,
        .method         = HTTP_METHOD_POST,
        .timeout_ms     = 15000,
        .transport_type = HTTP_TRANSPORT_OVER_SSL,
        .event_handler  = http_event_collect_data,
        .user_data      = &resp,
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
    if (!client) {
        secure_zero(auth_header, ACCESS_TOKEN_MAX + 16);
        free(auth_header);
        free(body_str);
        free(resp.buf);
        return ESP_ERR_NO_MEM;
    }
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_header(client, "Authorization", auth_header);
    esp_http_client_set_post_field(client, body_str, strlen(body_str));

    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    free(body_str);

    /* FIX: zero the federated token from the Authorization header before freeing. */
    secure_zero(auth_header, ACCESS_TOKEN_MAX + 16);
    free(auth_header);

    if (err != ESP_OK || status != 200 || resp.len == 0) {
        ESP_LOGE(TAG, "generateIdToken failed err=%s status=%d",
                 esp_err_to_name(err), status);
        free(resp.buf);
        return ESP_FAIL;
    }

    cJSON *root = cJSON_ParseWithLength(resp.buf, resp.len);
    free(resp.buf);
    if (!root) {
        ESP_LOGE(TAG, "generateIdToken parse failed");
        return ESP_FAIL;
    }
    cJSON *id_tok = cJSON_GetObjectItem(root, "token");
    if (!cJSON_IsString(id_tok)) {
        cJSON_Delete(root);
        return ESP_FAIL;
    }
    strncpy(id_token_out, id_tok->valuestring, id_token_size - 1);
    id_token_out[id_token_size - 1] = '\0';
    cJSON_Delete(root);
    return ESP_OK;
}

/*
 * Ensure a valid cached ID token exists; refresh via STS + IAM if needed.
 *
 * FIX #3: id_token_expiry_sec is now set inside the mutex, making the
 *         id_token and its expiry consistent from other tasks' perspective.
 * FIX #10: The mutex-free fast-path reads id_token[0] (single byte, atomic
 *          on any architecture) and id_token_expiry_sec (int64_t, potentially
 *          torn on multi-core).  ESP32-C6 is single-core so torn reads of
 *          int64_t cannot occur; the comment is left for awareness if ported.
 *          All writes to both fields are always done under the mutex.
 */
static esp_err_t ensure_id_token(gcp_wif_ctx_t *c)
{
    int64_t now = get_time_sec();
    if (c->id_token[0] && c->id_token_expiry_sec > now)
        return ESP_OK;

    if (xSemaphoreTake(c->mutex, pdMS_TO_TICKS(5000)) != pdTRUE)
        return ESP_ERR_TIMEOUT;

    /* Re-check under the mutex to handle concurrent refresh attempts. */
    now = get_time_sec();
    if (c->id_token[0] && c->id_token_expiry_sec > now) {
        xSemaphoreGive(c->mutex);
        return ESP_OK;
    }

    char access_token[ACCESS_TOKEN_MAX];
    esp_err_t err = fetch_federated_token(c, access_token, sizeof(access_token));
    if (err != ESP_OK) {
        secure_zero(access_token, sizeof(access_token));
        xSemaphoreGive(c->mutex);
        return err;
    }

    err = fetch_id_token(c, access_token, c->id_token, sizeof(c->id_token));
    /* FIX: zero the short-lived federated access token immediately after use. */
    secure_zero(access_token, sizeof(access_token));

    if (err == ESP_OK) {
        /* FIX #3: expiry written inside the mutex — consistent with id_token. */
        c->id_token_expiry_sec = get_time_sec() + ID_TOKEN_CACHE_SEC;
        ESP_LOGI(TAG, "ID token refreshed, cache 55 min");
    }
    xSemaphoreGive(c->mutex);
    return err;
}

static esp_err_t gcp_wif_init(const cJSON *config, void **ctx)
{
    gcp_wif_ctx_t *c = calloc(1, sizeof(gcp_wif_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *aud = cJSON_GetObjectItem(config, "audience");
    if (cJSON_IsString(aud))
        strncpy(c->audience, aud->valuestring, sizeof(c->audience) - 1);

    const cJSON *sa = cJSON_GetObjectItem(config, "service_account_email");
    if (cJSON_IsString(sa))
        strncpy(c->service_account_email, sa->valuestring,
                sizeof(c->service_account_email) - 1);

    const cJSON *url = cJSON_GetObjectItem(config, "cloud_run_url");
    if (cJSON_IsString(url))
        strncpy(c->cloud_run_url, url->valuestring, sizeof(c->cloud_run_url) - 1);

    const cJSON *key = cJSON_GetObjectItem(config, "client_key_pem");
    if (cJSON_IsString(key))
        strncpy(c->client_key_pem, key->valuestring, sizeof(c->client_key_pem) - 1);

    const cJSON *cert = cJSON_GetObjectItem(config, "client_cert_pem");
    if (cJSON_IsString(cert) && cert->valuestring[0])
        strncpy(c->client_cert_pem, cert->valuestring,
                sizeof(c->client_cert_pem) - 1);
    else
        c->use_atecc_cert = true;

    const cJSON *sts = cJSON_GetObjectItem(config, "sts_url");
    if (cJSON_IsString(sts))
        strncpy(c->sts_url, sts->valuestring, sizeof(c->sts_url) - 1);

    const cJSON *iam = cJSON_GetObjectItem(config, "iam_base_url");
    if (cJSON_IsString(iam))
        strncpy(c->iam_base_url, iam->valuestring, sizeof(c->iam_base_url) - 1);

    const cJSON *ca = cJSON_GetObjectItem(config, "ca_cert_pem");
    if (cJSON_IsString(ca))
        strncpy(c->ca_cert_pem, ca->valuestring, sizeof(c->ca_cert_pem) - 1);

    c->mutex = xSemaphoreCreateMutex();
    if (!c->mutex) {
        free(c);
        return ESP_ERR_NO_MEM;
    }

    if (!c->audience[0] || !c->service_account_email[0] ||
        !c->cloud_run_url[0]) {
        ESP_LOGE(TAG, "gcp_wif: audience, service_account_email, "
                 "cloud_run_url are all required");
        vSemaphoreDelete(c->mutex);
        free(c);
        return ESP_ERR_INVALID_ARG;
    }

    /* client_key_pem is required unless ATECC opaque signing is available. */
    if (!c->client_key_pem[0] && !security_mgr_is_available()) {
        ESP_LOGE(TAG, "gcp_wif: client_key_pem required (no ATECC available)");
        vSemaphoreDelete(c->mutex);
        free(c);
        return ESP_ERR_INVALID_ARG;
    }

    const char *key_src = c->client_key_pem[0] ? "config" : "ATECC slot 0";
    ESP_LOGI(TAG, "gcp_wif: audience=%.64s cloud_run=%.64s cert=%s key=%s",
             c->audience, c->cloud_run_url,
             c->use_atecc_cert ? "ATECC608C" : "config", key_src);
    *ctx = c;
    return ESP_OK;
}

/*
 * FIX #8: The Authorization header (up to ID_TOKEN_MAX + "Bearer " = ~2 KB)
 * is heap-allocated to avoid a large frame on the calling task's stack.
 */
static esp_err_t gcp_wif_send(void *ctx, const message_envelope_t *msg)
{
    gcp_wif_ctx_t *c = (gcp_wif_ctx_t *)ctx;
    esp_err_t err = ensure_id_token(c);
    if (err != ESP_OK) return err;

    char *auth_header = malloc(ID_TOKEN_MAX + 32);
    if (!auth_header) return ESP_ERR_NO_MEM;

    int n = snprintf(auth_header, ID_TOKEN_MAX + 32, "Bearer %s", c->id_token);
    if (n < 0 || (size_t)n >= (ID_TOKEN_MAX + 32)) {
        free(auth_header);
        return ESP_ERR_NO_MEM;
    }

    esp_http_client_config_t http_cfg = {
        .url            = c->cloud_run_url,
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
    if (!client) {
        free(auth_header);
        return ESP_ERR_NO_MEM;
    }

    esp_http_client_set_header(client, "Content-Type", "application/octet-stream");
    esp_http_client_set_header(client, "Authorization", auth_header);
    esp_http_client_set_post_field(client, (const char *)msg->payload,
                                   msg->payload_len);

    err = esp_http_client_perform(client);
    if (err == ESP_OK) {
        int status = esp_http_client_get_status_code(client);
        if (status == 401) {
            /* Token rejected — clear the cache under the mutex so the next
             * call to ensure_id_token() triggers a full refresh. */
            if (xSemaphoreTake(c->mutex, portMAX_DELAY) == pdTRUE) {
                secure_zero(c->id_token, sizeof(c->id_token));
                c->id_token_expiry_sec = 0;
                xSemaphoreGive(c->mutex);
            }
            ESP_LOGW(TAG, "401 Unauthorized — token invalidated, will refresh");
        }
        if (status < 200 || status >= 300)
            err = ESP_FAIL;
    }
    esp_http_client_cleanup(client);
    secure_zero(auth_header, ID_TOKEN_MAX + 32);
    free(auth_header);
    return err;
}

/*
 * FIX #1: Zero all sensitive key material before releasing the allocation.
 *         secure_zero() uses a volatile pointer so the compiler cannot elide
 *         the writes as "dead stores".
 */
static void gcp_wif_stop(void *ctx)
{
    gcp_wif_ctx_t *c = (gcp_wif_ctx_t *)ctx;
    if (c->mutex) vSemaphoreDelete(c->mutex);
    secure_zero(c->client_key_pem,  sizeof(c->client_key_pem));
    secure_zero(c->client_cert_pem, sizeof(c->client_cert_pem));
    secure_zero(c->ca_cert_pem,     sizeof(c->ca_cert_pem));
    secure_zero(c->id_token,        sizeof(c->id_token));
    free(c);
}

const module_descriptor_t gcp_wif_descriptor = {
    .name = "gcp_wif",
    .type = MODULE_EGRESS,
    .init = gcp_wif_init,
    .send = gcp_wif_send,
    .stop = gcp_wif_stop,
};
