/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "esp_err.h"
#include "esp_tls.h"
#include <stddef.h>

/*
 * Minimum caller-supplied buffer size for tls_helper_get_device_cert_pem().
 * Sized for a DER cert up to 2048 bytes → base64 + PEM headers + null terminator.
 */
#define TLS_HELPER_PEM_CERT_MAX  3072

/*
 * Read the device certificate from ATECC608C slot 8 and write it as PEM
 * into the caller-supplied buffer pem_buf[pem_buf_size].
 *
 * On success, *out_len is set to the number of bytes written INCLUDING the
 * null terminator, so it can be passed directly as client_cert_len to
 * esp_http_client / mbedTLS (which require the null byte in the length for PEM).
 *
 * The buffer is owned by the caller and must remain valid until the TLS
 * connection that uses it is closed.
 */
esp_err_t tls_helper_get_device_cert_pem(char *pem_buf, size_t pem_buf_size,
                                         size_t *out_len);

/*
 * Configure an esp_tls connection with the ATECC608C device cert.
 * pem_buf[pem_buf_size] is a caller-supplied buffer (at least
 * TLS_HELPER_PEM_CERT_MAX bytes) that this function populates and stores a
 * pointer to inside tls_cfg.  It MUST remain valid for the lifetime of the
 * TLS connection.
 *
 * Caller must set clientkey_pem_buf for the private key (or integrate the
 * opaque key / sign-callback path for full hardware-backed mTLS).
 */
esp_err_t tls_helper_configure_mtls(esp_tls_cfg_t *tls_cfg,
                                    char *pem_buf, size_t pem_buf_size);

/*
 * Clear client cert pointers set by tls_helper_configure_mtls().
 */
void tls_helper_cleanup(esp_tls_cfg_t *tls_cfg);

/*
 * HTTPS POST with ATECC608B hardware mTLS (opaque private key).
 *
 * Performs a full HTTPS POST using the device certificate from slot 8 and
 * the identity private key in slot 0 (which never leaves the secure element).
 * Uses raw mbedTLS + CryptoAuthLib's atca_mbedtls_pk_init() to set up an
 * opaque key context that delegates TLS handshake signing to the ATECC.
 *
 * This bypasses esp_http_client (which only accepts PEM key strings) and
 * directly manages the TLS connection.
 *
 * Parameters:
 *   host            — target hostname or IP (e.g., "192.0.2.10")
 *   port            — target port string (e.g., "8443")
 *   path            — request path (e.g., "/topics/iot?qos=1")
 *   ca_cert_pem     — CA cert PEM for server verification (NULL to skip)
 *   content_type    — Content-Type header value
 *   auth_header     — Authorization header value (NULL to skip)
 *   body            — POST body data
 *   body_len        — POST body length
 *   out_status      — output: HTTP status code (e.g. 200)
 *   resp_buf        — output: response body buffer (NULL to skip reading)
 *   resp_buf_size   — response buffer capacity
 *   out_resp_len    — output: actual response body length
 *
 * Returns ESP_OK on successful HTTP exchange (even if status != 200).
 * Returns an error if the connection, TLS handshake, or I/O fails.
 */
esp_err_t tls_helper_https_post_atecc(
    const char *host, const char *port, const char *path,
    const char *ca_cert_pem,
    const char *content_type,
    const char *auth_header,
    const uint8_t *body, size_t body_len,
    int *out_status,
    char *resp_buf, size_t resp_buf_size, size_t *out_resp_len);
