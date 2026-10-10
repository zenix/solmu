/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "tls_helper.h"
#include "security_mgr.h"
#include "esp_log.h"
#include "mbedtls/base64.h"
#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/error.h"

#ifdef CONFIG_ATCA_MBEDTLS_ECDSA
#include "mbedtls/atca_mbedtls_wrap.h"
#endif

#include <string.h>
#include <stdlib.h>
#include <stdio.h>

static const char *TAG = "tls_hlp";

/* Internal sizing — callers use TLS_HELPER_PEM_CERT_MAX from the header. */
#define DER_CERT_MAX  2048
#define B64_MAX       ((DER_CERT_MAX * 4 / 3) + 8)

/*
 * mTLS with ATECC608C requires registering an opaque key callback
 * with mbedTLS so that TLS handshake sign operations are routed
 * to the secure element. Client cert is loaded from slot 8.
 *
 * Thread-safety: DER and base64 scratch buffers are heap-allocated per-call
 * so concurrent callers do not race on module-level statics.  The output PEM
 * is written into the caller-supplied buffer, whose lifetime is the caller's
 * responsibility.
 */

esp_err_t tls_helper_get_device_cert_pem(char *pem_buf, size_t pem_buf_size,
                                         size_t *out_len)
{
    if (!pem_buf || !pem_buf_size || !out_len) return ESP_ERR_INVALID_ARG;
    *out_len = 0;

    if (!security_mgr_is_available()) {
        ESP_LOGW(TAG, "ATECC608C not available");
        return ESP_ERR_NOT_FOUND;
    }

    /* Heap-allocate the DER scratch buffer to avoid a large stack frame. */
    uint8_t *der_buf = malloc(DER_CERT_MAX);
    if (!der_buf) return ESP_ERR_NO_MEM;

    size_t der_len = DER_CERT_MAX;
    esp_err_t err = security_mgr_get_device_cert(der_buf, &der_len);
    if (err != ESP_OK || der_len == 0) {
        ESP_LOGW(TAG, "Failed to read device cert from slot 8");
        free(der_buf);
        return (err != ESP_OK) ? err : ESP_ERR_NOT_FOUND;
    }

    /* DER → base64.  Use a heap buffer to avoid a ~2.7 KB stack allocation. */
    char *b64_buf = malloc(B64_MAX);
    if (!b64_buf) {
        free(der_buf);
        return ESP_ERR_NO_MEM;
    }

    size_t b64_len = 0;
    int ret = mbedtls_base64_encode((unsigned char *)b64_buf, B64_MAX,
                                    &b64_len, der_buf, der_len);
    free(der_buf);
    if (ret != 0 || b64_len == 0) {
        ESP_LOGW(TAG, "Base64 encode failed (ret=%d)", ret);
        free(b64_buf);
        return ESP_ERR_INVALID_SIZE;
    }

    /* Wrap in PEM header / footer. */
    static const char header[] = "-----BEGIN CERTIFICATE-----\n";
    static const char footer[] = "\n-----END CERTIFICATE-----\n";
    size_t hlen  = sizeof(header) - 1;
    size_t flen  = sizeof(footer) - 1;
    /* +1: mbedTLS PEM parse requires the null terminator to be counted in the
     * buffer length passed as client_cert_len. */
    size_t total = hlen + b64_len + flen + 1;

    if (total > pem_buf_size) {
        ESP_LOGW(TAG, "PEM buffer too small: need %u, have %u",
                 (unsigned)total, (unsigned)pem_buf_size);
        free(b64_buf);
        return ESP_ERR_NO_MEM;
    }

    memcpy(pem_buf,                   header, hlen);
    memcpy(pem_buf + hlen,            b64_buf, b64_len);
    free(b64_buf);
    memcpy(pem_buf + hlen + b64_len,  footer, flen);
    pem_buf[hlen + b64_len + flen] = '\0';

    *out_len = total;  /* includes null terminator */
    return ESP_OK;
}

esp_err_t tls_helper_configure_mtls(esp_tls_cfg_t *tls_cfg,
                                    char *pem_buf, size_t pem_buf_size)
{
    if (!tls_cfg || !pem_buf || !pem_buf_size) return ESP_ERR_INVALID_ARG;

    if (!security_mgr_is_available()) {
        ESP_LOGW(TAG, "ATECC608C not available — mTLS disabled");
        return ESP_ERR_NOT_FOUND;
    }

    size_t pem_len = 0;
    esp_err_t err = tls_helper_get_device_cert_pem(pem_buf, pem_buf_size, &pem_len);
    if (err != ESP_OK) return err;

    tls_cfg->clientcert_pem_buf   = (const unsigned char *)pem_buf;
    tls_cfg->clientcert_pem_bytes = pem_len;

    /*
     * Private key: must be set by caller (clientkey_pem_buf) for now.
     * Full ATECC608C opaque key requires a mbedTLS pk sign callback;
     * use client_key_pem from config or NVS until that is integrated.
     */
    ESP_LOGI(TAG, "mTLS cert from ATECC608C slot 8 set; key must be provided separately");
    return ESP_OK;
}

void tls_helper_cleanup(esp_tls_cfg_t *tls_cfg)
{
    if (tls_cfg) {
        tls_cfg->clientcert_pem_buf   = NULL;
        tls_cfg->clientcert_pem_bytes = 0;
    }
}

/* ── ATECC-backed mTLS HTTPS POST ──────────────────────────────────────── */

#ifdef CONFIG_ATCA_MBEDTLS_ECDSA

/*
 * Parse a minimal HTTP/1.x status line: "HTTP/1.x NNN ...\r\n"
 * Returns the status code or -1 on parse error.
 */
static int parse_http_status(const char *buf, size_t len)
{
    if (len < 12) return -1;  /* "HTTP/1.x NNN" */
    if (memcmp(buf, "HTTP/1.", 7) != 0) return -1;
    /* Skip "HTTP/1.X " where X is 0 or 1 */
    const char *sp = memchr(buf, ' ', len);
    if (!sp || sp - buf > 10) return -1;
    int code = 0;
    for (int i = 0; i < 3 && (sp + 1 + i) < buf + len; i++) {
        char c = sp[1 + i];
        if (c < '0' || c > '9') return -1;
        code = code * 10 + (c - '0');
    }
    return code;
}

/*
 * Find the end of HTTP headers ("\r\n\r\n") and return pointer to body start.
 * Returns NULL if not found within the buffer.
 */
static const char *find_body_start(const char *buf, size_t len)
{
    for (size_t i = 0; i + 3 < len; i++) {
        if (buf[i] == '\r' && buf[i+1] == '\n' &&
            buf[i+2] == '\r' && buf[i+3] == '\n') {
            return buf + i + 4;
        }
    }
    return NULL;
}

esp_err_t tls_helper_https_post_atecc(
    const char *host, const char *port, const char *path,
    const char *ca_cert_pem,
    const char *content_type,
    const char *auth_header,
    const uint8_t *body, size_t body_len,
    int *out_status,
    char *resp_buf, size_t resp_buf_size, size_t *out_resp_len)
{
    if (!host || !port || !path || !body || !out_status)
        return ESP_ERR_INVALID_ARG;

    *out_status = 0;
    if (out_resp_len) *out_resp_len = 0;

    if (!security_mgr_is_available()) {
        ESP_LOGE(TAG, "ATECC not available for mTLS");
        return ESP_ERR_NOT_FOUND;
    }

    /* All mbedTLS contexts are heap-allocated to avoid ~5KB+ on the stack. */
    typedef struct {
        mbedtls_net_context    net;
        mbedtls_ssl_context    ssl;
        mbedtls_ssl_config     conf;
        mbedtls_entropy_context entropy;
        mbedtls_ctr_drbg_context ctr_drbg;
        mbedtls_x509_crt       cacert;
        mbedtls_x509_crt       clientcert;
        mbedtls_pk_context     clientkey;
    } tls_ctx_t;

    tls_ctx_t *ctx = calloc(1, sizeof(tls_ctx_t));
    if (!ctx) return ESP_ERR_NO_MEM;

    esp_err_t result = ESP_FAIL;
    int ret;

    mbedtls_net_init(&ctx->net);
    mbedtls_ssl_init(&ctx->ssl);
    mbedtls_ssl_config_init(&ctx->conf);
    mbedtls_entropy_init(&ctx->entropy);
    mbedtls_ctr_drbg_init(&ctx->ctr_drbg);
    mbedtls_x509_crt_init(&ctx->cacert);
    mbedtls_x509_crt_init(&ctx->clientcert);
    mbedtls_pk_init(&ctx->clientkey);

    /* ── Seed the DRBG ── */
    ret = mbedtls_ctr_drbg_seed(&ctx->ctr_drbg, mbedtls_entropy_func,
                                 &ctx->entropy, NULL, 0);
    if (ret != 0) {
        ESP_LOGE(TAG, "ctr_drbg_seed failed: -0x%04X", (unsigned)-ret);
        goto cleanup;
    }

    /* ── SSL config ── */
    ret = mbedtls_ssl_config_defaults(&ctx->conf,
                                       MBEDTLS_SSL_IS_CLIENT,
                                       MBEDTLS_SSL_TRANSPORT_STREAM,
                                       MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret != 0) {
        ESP_LOGE(TAG, "ssl_config_defaults failed: -0x%04X", (unsigned)-ret);
        goto cleanup;
    }
    mbedtls_ssl_conf_rng(&ctx->conf, mbedtls_ctr_drbg_random, &ctx->ctr_drbg);
    mbedtls_ssl_conf_min_tls_version(&ctx->conf, MBEDTLS_SSL_VERSION_TLS1_2); /* TLS 1.2 minimum */

    /* ── Server CA certificate ── */
    if (ca_cert_pem && ca_cert_pem[0]) {
        ret = mbedtls_x509_crt_parse(&ctx->cacert,
                                      (const unsigned char *)ca_cert_pem,
                                      strlen(ca_cert_pem) + 1);
        if (ret != 0) {
            ESP_LOGE(TAG, "CA cert parse failed: -0x%04X", (unsigned)-ret);
            goto cleanup;
        }
        mbedtls_ssl_conf_ca_chain(&ctx->conf, &ctx->cacert, NULL);
        mbedtls_ssl_conf_authmode(&ctx->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    } else {
        mbedtls_ssl_conf_authmode(&ctx->conf, MBEDTLS_SSL_VERIFY_NONE);
    }

    /* ── Client certificate from ATECC slot 8 ── */
    char *cert_pem = malloc(TLS_HELPER_PEM_CERT_MAX);
    if (!cert_pem) {
        result = ESP_ERR_NO_MEM;
        goto cleanup;
    }
    size_t cert_len = 0;
    esp_err_t cerr = tls_helper_get_device_cert_pem(cert_pem,
                                                     TLS_HELPER_PEM_CERT_MAX,
                                                     &cert_len);
    if (cerr != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read ATECC cert: %s", esp_err_to_name(cerr));
        free(cert_pem);
        goto cleanup;
    }
    ret = mbedtls_x509_crt_parse(&ctx->clientcert,
                                  (const unsigned char *)cert_pem, cert_len);
    free(cert_pem);
    if (ret != 0) {
        ESP_LOGE(TAG, "Client cert parse failed: -0x%04X", (unsigned)-ret);
        goto cleanup;
    }

    /* ── Client key from ATECC slot 0 (opaque — private key never leaves chip) ── */
    ret = atca_mbedtls_pk_init(&ctx->clientkey, ATECC_SLOT_IDENTITY_KEY);
    if (ret != 0) {
        ESP_LOGE(TAG, "atca_mbedtls_pk_init(slot %d) failed: -0x%04X",
                 ATECC_SLOT_IDENTITY_KEY, (unsigned)-ret);
        goto cleanup;
    }
    ESP_LOGI(TAG, "ATECC opaque key (slot %d) initialized for mTLS",
             ATECC_SLOT_IDENTITY_KEY);

    ret = mbedtls_ssl_conf_own_cert(&ctx->conf, &ctx->clientcert, &ctx->clientkey);
    if (ret != 0) {
        ESP_LOGE(TAG, "ssl_conf_own_cert failed: -0x%04X", (unsigned)-ret);
        goto cleanup;
    }

    /* ── SSL setup ── */
    ret = mbedtls_ssl_setup(&ctx->ssl, &ctx->conf);
    if (ret != 0) {
        ESP_LOGE(TAG, "ssl_setup failed: -0x%04X", (unsigned)-ret);
        goto cleanup;
    }
    mbedtls_ssl_set_hostname(&ctx->ssl, host);

    /* ── TCP connect ── */
    ESP_LOGI(TAG, "Connecting to %s:%s...", host, port);
    ret = mbedtls_net_connect(&ctx->net, host, port, MBEDTLS_NET_PROTO_TCP);
    if (ret != 0) {
        ESP_LOGE(TAG, "net_connect failed: -0x%04X", (unsigned)-ret);
        goto cleanup;
    }
    mbedtls_ssl_set_bio(&ctx->ssl, &ctx->net,
                         mbedtls_net_send, mbedtls_net_recv, NULL);

    /* ── TLS handshake ── */
    ESP_LOGI(TAG, "TLS handshake (ATECC mTLS)...");
    while ((ret = mbedtls_ssl_handshake(&ctx->ssl)) != 0) {
        if (ret != MBEDTLS_ERR_SSL_WANT_READ &&
            ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
            ESP_LOGE(TAG, "TLS handshake failed: -0x%04X", (unsigned)-ret);
            goto cleanup;
        }
    }
    ESP_LOGI(TAG, "TLS handshake OK");

    /* ── Build and send HTTP POST request ── */
    /* Heap-allocate the request buffer: header + body sent separately. */
    size_t hdr_size = 512;
    if (auth_header) hdr_size += strlen(auth_header) + 32;
    char *hdr_buf = malloc(hdr_size);
    if (!hdr_buf) {
        result = ESP_ERR_NO_MEM;
        goto cleanup;
    }

    int hdr_len;
    if (auth_header) {
        hdr_len = snprintf(hdr_buf, hdr_size,
            "POST %s HTTP/1.1\r\n"
            "Host: %s\r\n"
            "Content-Type: %s\r\n"
            "Content-Length: %u\r\n"
            "Authorization: %s\r\n"
            "Connection: close\r\n"
            "\r\n",
            path, host, content_type, (unsigned)body_len, auth_header);
    } else {
        hdr_len = snprintf(hdr_buf, hdr_size,
            "POST %s HTTP/1.1\r\n"
            "Host: %s\r\n"
            "Content-Type: %s\r\n"
            "Content-Length: %u\r\n"
            "Connection: close\r\n"
            "\r\n",
            path, host, content_type, (unsigned)body_len);
    }

    if (hdr_len < 0 || (size_t)hdr_len >= hdr_size) {
        free(hdr_buf);
        goto cleanup;
    }

    /* Send header */
    ret = mbedtls_ssl_write(&ctx->ssl, (const unsigned char *)hdr_buf, hdr_len);
    free(hdr_buf);
    if (ret < 0) {
        ESP_LOGE(TAG, "ssl_write (header) failed: -0x%04X", (unsigned)-ret);
        goto cleanup;
    }

    /* Send body */
    size_t written = 0;
    while (written < body_len) {
        ret = mbedtls_ssl_write(&ctx->ssl,
                                 body + written, body_len - written);
        if (ret < 0) {
            if (ret == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            ESP_LOGE(TAG, "ssl_write (body) failed: -0x%04X", (unsigned)-ret);
            goto cleanup;
        }
        written += ret;
    }

    /* ── Read HTTP response ── */
    /* Read into a heap buffer, then parse status and body. */
    size_t recv_buf_size = (resp_buf && resp_buf_size > 0)
                         ? resp_buf_size + 512   /* room for headers + body */
                         : 512;                  /* just need status line */
    char *recv_buf = malloc(recv_buf_size);
    if (!recv_buf) {
        result = ESP_ERR_NO_MEM;
        goto cleanup;
    }

    size_t recv_len = 0;
    while (recv_len < recv_buf_size - 1) {
        ret = mbedtls_ssl_read(&ctx->ssl,
                                (unsigned char *)recv_buf + recv_len,
                                recv_buf_size - 1 - recv_len);
        if (ret == 0 || ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) break;
        if (ret == MBEDTLS_ERR_SSL_WANT_READ) continue;
        if (ret < 0) {
            ESP_LOGW(TAG, "ssl_read: -0x%04X (received %u so far)",
                     (unsigned)-ret, (unsigned)recv_len);
            break;
        }
        recv_len += ret;
    }
    recv_buf[recv_len] = '\0';

    /* Parse HTTP status code */
    int status = parse_http_status(recv_buf, recv_len);
    *out_status = status;
    ESP_LOGI(TAG, "HTTP %d (%u bytes received)", status, (unsigned)recv_len);

    /* Extract response body */
    if (resp_buf && resp_buf_size > 0 && out_resp_len) {
        const char *body_start = find_body_start(recv_buf, recv_len);
        if (body_start) {
            size_t body_avail = recv_len - (body_start - recv_buf);
            size_t copy = (body_avail < resp_buf_size - 1)
                        ? body_avail : resp_buf_size - 1;
            memcpy(resp_buf, body_start, copy);
            resp_buf[copy] = '\0';
            *out_resp_len = copy;
        }
    }

    free(recv_buf);
    result = (status > 0) ? ESP_OK : ESP_FAIL;

cleanup:
    mbedtls_ssl_close_notify(&ctx->ssl);
    mbedtls_net_free(&ctx->net);
    mbedtls_ssl_free(&ctx->ssl);
    mbedtls_ssl_config_free(&ctx->conf);
    mbedtls_x509_crt_free(&ctx->clientcert);
    mbedtls_x509_crt_free(&ctx->cacert);
    mbedtls_pk_free(&ctx->clientkey);
    mbedtls_ctr_drbg_free(&ctx->ctr_drbg);
    mbedtls_entropy_free(&ctx->entropy);
    free(ctx);

    return result;
}

#endif /* CONFIG_ATCA_MBEDTLS_ECDSA */
