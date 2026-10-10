/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"
#include "message.h"
#include "ingress_auth.h"
#include "dead_letter.h"
#include "http_auth_helper.h"
#include "security_mgr.h"
#include "tls_helper.h"
#include "esp_log.h"
#include "esp_http_server.h"
#include "esp_https_server.h"
#include "esp_tls.h"
#include "cJSON.h"
#include <string.h>

static const char *TAG = "https_listen";

typedef struct {
    httpd_handle_t server;
    QueueHandle_t  out_queue;
    uint16_t       port;
    char           uri[64];
    ingress_auth_store_t auth_store;
    bool           use_atecc_cert;
    bool           mtls;
    char          *server_cert_pem;  /* heap-allocated, freed on stop */
    char          *ca_cert_pem;      /* heap-allocated CA for client verification */
    size_t         ca_cert_len;
} https_listen_ctx_t;

/*
 * Extract the Common Name (CN) from the peer (client) certificate of the
 * current TLS session.
 *
 * ESP-IDF v5.5 made esp_tls_t opaque, so direct mbedTLS access requires
 * the private header.  When unavailable, mTLS still provides transport-level
 * client certificate verification; CN matching falls back to comparing
 * the X-Device-Id header against the device registry.
 *
 * Returns ESP_OK and writes the CN into cn_buf, or ESP_ERR_NOT_FOUND
 * if extraction fails.
 */
#if __has_include("esp_tls_private.h")
#include "esp_tls_private.h"
#define HAVE_TLS_PRIVATE 1
#else
#define HAVE_TLS_PRIVATE 0
#endif

#if HAVE_TLS_PRIVATE
#include "mbedtls/x509_crt.h"
#include "mbedtls/ssl.h"
#endif

static esp_err_t extract_client_cn(httpd_req_t *req, char *cn_buf, size_t cn_buf_len)
{
#if HAVE_TLS_PRIVATE
    int sockfd = httpd_req_to_sockfd(req);
    if (sockfd < 0) return ESP_ERR_NOT_FOUND;

    void *sess_ctx = httpd_sess_get_ctx(req->handle, sockfd);
    if (!sess_ctx) return ESP_ERR_NOT_FOUND;

    esp_tls_t *tls = (esp_tls_t *)sess_ctx;
    const mbedtls_x509_crt *peer = mbedtls_ssl_get_peer_cert(&tls->ssl);
    if (!peer) return ESP_ERR_NOT_FOUND;

    char dn[128] = {0};
    int ret = mbedtls_x509_dn_gets(dn, sizeof(dn), &peer->subject);
    if (ret < 0) return ESP_ERR_NOT_FOUND;

    const char *cn_start = strstr(dn, "CN=");
    if (!cn_start) return ESP_ERR_NOT_FOUND;
    cn_start += 3;

    const char *cn_end = strchr(cn_start, ',');
    size_t cn_len = cn_end ? (size_t)(cn_end - cn_start) : strlen(cn_start);
    if (cn_len >= cn_buf_len) cn_len = cn_buf_len - 1;

    memcpy(cn_buf, cn_start, cn_len);
    cn_buf[cn_len] = '\0';
    return ESP_OK;
#else
    (void)req; (void)cn_buf; (void)cn_buf_len;
    ESP_LOGD("https_listen", "CN extraction unavailable (esp_tls_t opaque)");
    return ESP_ERR_NOT_FOUND;
#endif
}

static esp_err_t post_handler(httpd_req_t *req)
{
    https_listen_ctx_t *c = (https_listen_ctx_t *)req->user_ctx;

    message_envelope_t *msg = msg_pool_alloc(1);
    if (!msg) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Pool exhausted");
        return ESP_FAIL;
    }

    int recv_len = httpd_req_recv(req, (char *)msg->payload, MSG_PAYLOAD_MAX);
    if (recv_len <= 0) {
        msg_pool_free(msg);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "No data");
        return ESP_FAIL;
    }
    msg->payload_len = (uint16_t)recv_len;
    strncpy(msg->source_id, "https_listen", sizeof(msg->source_id) - 1);
    snprintf(msg->topic, sizeof(msg->topic), "https%.*s",
             (int)(sizeof(msg->topic) - 6), req->uri);

    /* Device authentication via Authorization header, X-Device-Id/Token, or Basic */
    if (c->auth_store.enabled) {
        http_auth_result_t auth = {0};
        esp_err_t auth_err = http_auth_authenticate(req, &c->auth_store, &auth);

        if (auth_err == ESP_OK) {
            strncpy(msg->device_id, auth.device_id, sizeof(msg->device_id) - 1);
            msg->device_flags = auth.device_flags;
        } else {
            dlq_push(msg, DLQ_REASON_AUTH_FAILED, 0);
            msg_pool_free(msg);
            if (auth_err == ESP_ERR_NOT_FOUND) {
                httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Unknown device");
            } else {
                httpd_resp_set_status(req, "401 Unauthorized");
                httpd_resp_set_hdr(req, "WWW-Authenticate",
                                   "Bearer realm=\"iotgw\", Basic realm=\"iotgw\"");
                httpd_resp_sendstr(req, "Authentication required");
            }
            return ESP_FAIL;
        }

        /*
         * mTLS CN verification: if mTLS is enabled and the device is registered
         * with INGRESS_AUTH_CERT, verify the client cert CN matches the device ID.
         */
        if (c->mtls && msg->device_id[0] != '\0') {
            char cn[32] = {0};
            if (extract_client_cn(req, cn, sizeof(cn)) == ESP_OK) {
                esp_err_t cert_err = ingress_auth_authenticate_cert(
                    &c->auth_store, msg->device_id, cn);
                if (cert_err == ESP_OK) {
                    msg->device_flags |= DEV_FLAG_AUTHENTICATED | DEV_FLAG_KNOWN_DEVICE;
                    ESP_LOGI(TAG, "mTLS CN '%s' verified for device '%s'", cn, msg->device_id);
                } else if (cert_err == ESP_ERR_INVALID_STATE) {
                    /* CN mismatch */
                    dlq_push(msg, DLQ_REASON_AUTH_FAILED, 0);
                    msg_pool_free(msg);
                    httpd_resp_send_err(req, HTTPD_403_FORBIDDEN,
                                        "Certificate CN mismatch");
                    return ESP_FAIL;
                }
                /* ESP_ERR_NOT_SUPPORTED = device not using cert auth, skip */
            }
        }
    }

    if (xQueueSend(c->out_queue, &msg, pdMS_TO_TICKS(100)) != pdTRUE) {
        msg_pool_free(msg);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Queue full");
        return ESP_FAIL;
    }

    httpd_resp_sendstr(req, "OK");
    return ESP_OK;
}

static esp_err_t https_listen_init(const cJSON *config, void **ctx)
{
    https_listen_ctx_t *c = calloc(1, sizeof(https_listen_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *j;
    j = cJSON_GetObjectItem(config, "port");
    c->port = cJSON_IsNumber(j) ? (uint16_t)j->valueint : 8443;

    j = cJSON_GetObjectItem(config, "uri");
    strncpy(c->uri, cJSON_IsString(j) ? j->valuestring : "/ingest",
            sizeof(c->uri) - 1);

    ingress_auth_load(&c->auth_store, cJSON_GetObjectItem(config, "auth"));

    j = cJSON_GetObjectItem(config, "use_atecc_cert");
    c->use_atecc_cert = cJSON_IsTrue(j);

    j = cJSON_GetObjectItem(config, "mtls");
    c->mtls = cJSON_IsTrue(j);

    /* Load CA certificate PEM for mTLS client verification */
    j = cJSON_GetObjectItem(config, "ca_cert");
    if (cJSON_IsString(j) && j->valuestring[0]) {
        size_t len = strlen(j->valuestring) + 1;
        c->ca_cert_pem = malloc(len);
        if (c->ca_cert_pem) {
            memcpy(c->ca_cert_pem, j->valuestring, len);
            c->ca_cert_len = len;
        }
    }

    ESP_LOGI(TAG, "https_listen: port=%u uri=%s auth=%d atecc=%d mtls=%d",
             c->port, c->uri, c->auth_store.enabled, c->use_atecc_cert, c->mtls);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t https_listen_start(void *ctx, QueueHandle_t out_queue)
{
    https_listen_ctx_t *c = (https_listen_ctx_t *)ctx;
    c->out_queue = out_queue;

    httpd_ssl_config_t config = HTTPD_SSL_CONFIG_DEFAULT();
    config.port_secure = c->port;

    /* Load server certificate from ATECC608C if configured */
    if (c->use_atecc_cert && security_mgr_is_available()) {
        c->server_cert_pem = malloc(TLS_HELPER_PEM_CERT_MAX);
        if (c->server_cert_pem) {
            size_t pem_len = 0;
            if (tls_helper_get_device_cert_pem(c->server_cert_pem,
                                                TLS_HELPER_PEM_CERT_MAX,
                                                &pem_len) == ESP_OK) {
                config.servercert = (const uint8_t *)c->server_cert_pem;
                config.servercert_len = pem_len;
                config.use_secure_element = true;
                ESP_LOGI(TAG, "Server cert loaded from ATECC608C (%u bytes)",
                         (unsigned)pem_len);
            } else {
                ESP_LOGW(TAG, "Failed to read ATECC608C cert, using defaults");
                free(c->server_cert_pem);
                c->server_cert_pem = NULL;
            }
        }
    }

    /* Enable mTLS: require and verify client certificates */
    if (c->mtls && c->ca_cert_pem) {
        config.cacert_pem = (const uint8_t *)c->ca_cert_pem;
        config.cacert_len = c->ca_cert_len;
        ESP_LOGI(TAG, "mTLS enabled: client certificate required");
    } else if (c->mtls && !c->ca_cert_pem) {
        ESP_LOGW(TAG, "mTLS requested but no 'ca_cert' configured — "
                 "client certificates will NOT be verified");
    }

    esp_err_t err = httpd_ssl_start(&c->server, &config);
    if (err != ESP_OK) return err;

    httpd_uri_t uri = {
        .uri      = c->uri,
        .method   = HTTP_POST,
        .handler  = post_handler,
        .user_ctx = c,
    };

    return httpd_register_uri_handler(c->server, &uri);
}

static void https_listen_stop(void *ctx)
{
    https_listen_ctx_t *c = (https_listen_ctx_t *)ctx;
    if (c) {
        if (c->server) httpd_ssl_stop(c->server);
        if (c->server_cert_pem) {
            memset(c->server_cert_pem, 0, strlen(c->server_cert_pem));
            free(c->server_cert_pem);
        }
        if (c->ca_cert_pem) {
            memset(c->ca_cert_pem, 0, c->ca_cert_len);
            free(c->ca_cert_pem);
        }
        memset(c, 0, sizeof(https_listen_ctx_t));
        free(c);
    }
}

const module_descriptor_t https_listen_descriptor = {
    .name  = "https_listen",
    .type  = MODULE_INGRESS,
    .init  = https_listen_init,
    .start = https_listen_start,
    .stop  = https_listen_stop,
};
