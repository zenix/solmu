/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "esp_err.h"
#include "cJSON.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/**
 * @file crypto_store.h
 * @brief Public API for credential encryption using ATECC608B.
 *
 * Provides authenticated encryption (AES-256-GCM or AES-128-GCM) of
 * credential strings stored in NVS / config manager.  Three wire formats
 * are supported:
 *
 *   v1  "$enc:v1:..." — Legacy HMAC-KDF on ATECC slot 1 (decrypt-only).
 *   v1b "$enc:v1b:..." — HMAC-KDF on ATECC slot 13 (dedicated KDF master).
 *   v2  "$enc:v2:..." — Hardware AES-128-GCM via ATECC slot 6 or 7.
 *
 * New encryptions use v1b (HMAC-KDF mode) or v2 (HW-AES mode).
 * Legacy v1 tokens are accepted for decryption and can be migrated
 * to v1b via crypto_store_migrate_v1().  v2 supports key rotation
 * between slots 6 and 7 via crypto_store_rotate().
 *
 * Typical call sequence:
 *   security_mgr_init()  →  crypto_store_init()  →  config_manager_init()
 *
 * Values that are pending encryption are stored with the prefix "$encrypt:"
 * and are transparently encrypted the first time config_manager reads them.
 */

/* ---------------------------------------------------------------------------
 * Encryption mode — detected once during crypto_store_init()
 * ------------------------------------------------------------------------- */

/**
 * @brief Encryption backend selected at initialisation time.
 */
typedef enum {
    CRYPTO_MODE_NONE,       /**< No ATECC present and dev-mode not enabled;
                                 encryption is unavailable. */
    CRYPTO_MODE_DEV,        /**< Dev-mode fallback: zero key, software
                                 AES-256-GCM. INSECURE — development only. */
    CRYPTO_MODE_HMAC_KDF,   /**< Mode 1: HMAC-KDF via ATECC slot 13 +
                                 software AES-256-GCM (existing chips). */
    CRYPTO_MODE_HW_AES,     /**< Mode 2: Hardware AES-128-GCM in ATECC
                                 slot 6 or 7 (new chip firmware). */
} crypto_store_mode_t;

/* ---------------------------------------------------------------------------
 * Wire-format prefixes
 * ------------------------------------------------------------------------- */

/** Prefix for v1 encrypted blobs (HMAC-KDF slot 1 + software AES-256-GCM). */
#define CRYPTO_STORE_ENC_V1_PREFIX      "$enc:v1:"
/** Byte length of CRYPTO_STORE_ENC_V1_PREFIX (excluding NUL). */
#define CRYPTO_STORE_ENC_V1_PREFIX_LEN  8

/** Prefix for v1b encrypted blobs (HMAC-KDF slot 13 + software AES-256-GCM). */
#define CRYPTO_STORE_ENC_V1B_PREFIX      "$enc:v1b:"
/** Byte length of CRYPTO_STORE_ENC_V1B_PREFIX (excluding NUL). */
#define CRYPTO_STORE_ENC_V1B_PREFIX_LEN  9

/** Prefix for v2 encrypted blobs (hardware AES-128-GCM). */
#define CRYPTO_STORE_ENC_V2_PREFIX      "$enc:v2:"
/** Byte length of CRYPTO_STORE_ENC_V2_PREFIX (excluding NUL). */
#define CRYPTO_STORE_ENC_V2_PREFIX_LEN  8

/** Prefix for values that should be encrypted on first access. */
#define CRYPTO_STORE_ENCRYPT_PREFIX     "$encrypt:"
/** Byte length of CRYPTO_STORE_ENCRYPT_PREFIX (excluding NUL). */
#define CRYPTO_STORE_ENCRYPT_PREFIX_LEN 9

/* ---------------------------------------------------------------------------
 * Binary blob component sizes (bytes)
 * ------------------------------------------------------------------------- */

/** Salt length used in v1 key derivation. */
#define CRYPTO_STORE_SALT_LEN  16
/** GCM initialisation-vector length (96-bit, recommended by NIST). */
#define CRYPTO_STORE_IV_LEN    12
/** GCM authentication tag length. */
#define CRYPTO_STORE_TAG_LEN   16

/* ---------------------------------------------------------------------------
 * Per-version binary overhead
 * ------------------------------------------------------------------------- */

/**
 * @brief Extra bytes added to plaintext in a v1 blob.
 *
 * Layout: salt(16) | iv(12) | tag(16) | ciphertext
 * Overhead = 44 bytes.
 */
#define CRYPTO_STORE_V1_OVERHEAD \
    (CRYPTO_STORE_SALT_LEN + CRYPTO_STORE_IV_LEN + CRYPTO_STORE_TAG_LEN)

/**
 * @brief Extra bytes added to plaintext in a v2 blob.
 *
 * Layout: iv(12) | tag(16) | ciphertext
 * Overhead = 28 bytes.
 */
#define CRYPTO_STORE_V2_OVERHEAD \
    (CRYPTO_STORE_IV_LEN + CRYPTO_STORE_TAG_LEN)

/* ---------------------------------------------------------------------------
 * Output buffer sizing helper
 * ------------------------------------------------------------------------- */

/**
 * @brief Maximum encoded-string length for a given plaintext byte count.
 *
 * Accounts for the v1 prefix, base64 expansion of the binary blob
 * (v1 overhead + plaintext), and a NUL terminator.  Safe to use as a
 * stack or heap allocation size before calling crypto_store_encrypt().
 *
 * @param pt_len  Number of plaintext bytes (not including NUL).
 */
#define CRYPTO_STORE_MAX_ENC_LEN(pt_len) \
    (CRYPTO_STORE_ENC_V1B_PREFIX_LEN + \
     ((((CRYPTO_STORE_V1_OVERHEAD) + (pt_len) + 2) / 3) * 4) + 1)

/* ---------------------------------------------------------------------------
 * Lifecycle
 * ------------------------------------------------------------------------- */

/**
 * @brief Initialise the crypto-store subsystem.
 *
 * Probes the ATECC608B to determine which encryption mode is available and
 * caches the result.  Must be called after security_mgr_init() and before
 * config_manager_init().
 *
 * On hardware that supports hardware AES (CRYPTO_MODE_HW_AES) the function
 * verifies that slot 6 is provisioned.  On older hardware it falls back to
 * HMAC-KDF (CRYPTO_MODE_HMAC_KDF).  If no ATECC is reachable and
 * @p dev_mode_fallback is true the mode is set to CRYPTO_MODE_DEV and the
 * function returns ESP_OK with a warning log.
 *
 * @param dev_mode_fallback  When true, allow a zero-key software fallback
 *                           when the ATECC is absent.  Must be false in
 *                           production firmware.
 *
 * @return ESP_OK                on success (any mode successfully selected).
 * @return ESP_ERR_NOT_SUPPORTED if the ATECC is unavailable and
 *                               @p dev_mode_fallback is false.
 * @return Other esp_err_t       on I2C / CryptoAuthLib error.
 */
esp_err_t crypto_store_init(bool dev_mode_fallback);

/* ---------------------------------------------------------------------------
 * Status queries
 * ------------------------------------------------------------------------- */

/**
 * @brief Query whether the crypto-store is ready.
 *
 * Returns true when crypto_store_init() completed successfully and the
 * selected mode is anything other than CRYPTO_MODE_NONE.
 *
 * Safe to call from any task after crypto_store_init() returns.
 *
 * @return true  Encryption and decryption are available.
 * @return false crypto_store_init() has not been called or failed.
 */
bool crypto_store_is_available(void);

/**
 * @brief Return the active encryption mode.
 *
 * Returns CRYPTO_MODE_NONE until crypto_store_init() succeeds.
 *
 * @return Active ::crypto_store_mode_t value.
 */
crypto_store_mode_t crypto_store_get_mode(void);

/* ---------------------------------------------------------------------------
 * Encrypt / decrypt
 * ------------------------------------------------------------------------- */

/**
 * @brief Encrypt a NUL-terminated plaintext string.
 *
 * Produces a self-describing token of the form "$enc:vN:<base64>" where N
 * is determined by the active mode (1 for CRYPTO_MODE_HMAC_KDF /
 * CRYPTO_MODE_DEV, 2 for CRYPTO_MODE_HW_AES).
 *
 * The output is NUL-terminated but *out_len receives the number of bytes
 * written **excluding** the NUL, matching the convention used by mbedTLS
 * and esp_http_client for non-PEM buffers.
 *
 * @param plaintext    NUL-terminated input string to encrypt.
 * @param out_buf      Caller-supplied output buffer.
 * @param out_buf_len  Size of @p out_buf in bytes.  Must be at least
 *                     CRYPTO_STORE_MAX_ENC_LEN(strlen(plaintext)).
 * @param out_len      On success, receives the number of bytes written
 *                     into @p out_buf, not counting the NUL terminator.
 *                     Unchanged on error.
 *
 * @return ESP_OK               on success.
 * @return ESP_ERR_INVALID_STATE if the subsystem has not been initialised.
 * @return ESP_ERR_NO_MEM       if @p out_buf_len is too small.
 * @return Other esp_err_t      on ATECC / mbedTLS failure.
 */
esp_err_t crypto_store_encrypt(const char *plaintext,
                               char *out_buf, size_t out_buf_len,
                               size_t *out_len);

/**
 * @brief Decrypt an encrypted token back to plaintext.
 *
 * Accepts tokens with "$enc:v1:", "$enc:v1b:", or "$enc:v2:" prefix,
 * base64-decodes the payload, verifies the GCM tag, and writes a
 * NUL-terminated plaintext string into @p out_buf.
 *
 * @param enc_token    NUL-terminated encrypted token (e.g. "$enc:v1:...").
 * @param out_buf      Caller-supplied output buffer for the plaintext.
 * @param out_buf_len  Size of @p out_buf in bytes.  A buffer equal to
 *                     strlen(enc_token) is always sufficient.
 *
 * @return ESP_OK               on success; @p out_buf is NUL-terminated.
 * @return ESP_ERR_INVALID_ARG  if @p enc_token does not start with a
 *                              recognised "$enc:vN:" prefix.
 * @return ESP_ERR_INVALID_STATE if GCM tag verification fails (data has
 *                              been tampered with or the key has changed).
 * @return ESP_ERR_NO_MEM       if @p out_buf_len is too small.
 * @return Other esp_err_t      on ATECC / mbedTLS failure.
 */
esp_err_t crypto_store_decrypt(const char *enc_token,
                               char *out_buf, size_t out_buf_len);

/* ---------------------------------------------------------------------------
 * Key rotation (Feature 2: slot 6 ↔ slot 7)
 * ------------------------------------------------------------------------- */

/**
 * @brief Return the active AES slot number (6 or 7).
 *
 * Defaults to 6 if no rotation has occurred. Only meaningful when the
 * active mode is CRYPTO_MODE_HW_AES.
 */
uint8_t crypto_store_active_aes_slot(void);

/**
 * @brief Rotate v2 credential encryption from the current AES slot to the other.
 *
 * Re-encrypts all `$enc:v2:` tokens in the provided cJSON tree from the
 * current active slot to the alternate slot (6→7 or 7→6), then updates
 * the active-slot record in NVS.
 *
 * @param config_tree  cJSON tree whose string values may contain `$enc:v2:` tokens.
 *                     Modified in-place with re-encrypted values.
 *
 * @return ESP_OK on success; ESP_ERR_NOT_SUPPORTED if mode is not HW_AES.
 */
esp_err_t crypto_store_rotate(cJSON *config_tree);

/* ---------------------------------------------------------------------------
 * v1 → v1b migration (Feature 1: slot 1 → slot 13)
 * ------------------------------------------------------------------------- */

/**
 * @brief Migrate all `$enc:v1:` tokens in a cJSON tree to `$enc:v1b:`.
 *
 * Decrypts each `$enc:v1:` value using slot 1 (old KDF), re-encrypts
 * using slot 13 (new KDF) into `$enc:v1b:` format, and replaces the
 * value in-place.  Values with other prefixes are left unchanged.
 *
 * Only functional when ATECC is present (not in DEV mode).
 *
 * @param config_tree  cJSON tree to migrate in-place.
 * @return ESP_OK on success; ESP_ERR_NOT_SUPPORTED if ATECC unavailable.
 */
esp_err_t crypto_store_migrate_v1(cJSON *config_tree);

/* ---------------------------------------------------------------------------
 * Inline helpers — prefix detection
 * ------------------------------------------------------------------------- */

/**
 * @brief Check whether a config value is already encrypted.
 *
 * Returns true when @p value starts with "$enc:v1:", "$enc:v1b:", or "$enc:v2:".
 * Safe to call with NULL (returns false).
 *
 * @param value  Config value string, or NULL.
 * @return true  Value is an encrypted blob.
 * @return false Value is plaintext or NULL.
 */
static inline bool crypto_store_is_encrypted(const char *value)
{
    if (value == NULL) {
        return false;
    }
    return (strncmp(value, CRYPTO_STORE_ENC_V1B_PREFIX,
                    CRYPTO_STORE_ENC_V1B_PREFIX_LEN) == 0) ||
           (strncmp(value, CRYPTO_STORE_ENC_V1_PREFIX,
                    CRYPTO_STORE_ENC_V1_PREFIX_LEN) == 0) ||
           (strncmp(value, CRYPTO_STORE_ENC_V2_PREFIX,
                    CRYPTO_STORE_ENC_V2_PREFIX_LEN) == 0);
}

/**
 * @brief Check whether a config value is a pending encryption request.
 *
 * Returns true when @p value starts with "$encrypt:", indicating that
 * config_manager should encrypt the remainder before use.
 * Safe to call with NULL (returns false).
 *
 * @param value  Config value string, or NULL.
 * @return true  Value is an encryption request.
 * @return false Value is already encrypted, plaintext, or NULL.
 */
static inline bool crypto_store_is_encrypt_request(const char *value)
{
    if (value == NULL) {
        return false;
    }
    return strncmp(value, CRYPTO_STORE_ENCRYPT_PREFIX,
                   CRYPTO_STORE_ENCRYPT_PREFIX_LEN) == 0;
}
