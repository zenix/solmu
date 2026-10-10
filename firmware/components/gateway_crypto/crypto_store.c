/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file crypto_store.c
 * @brief Credential encryption for ESP32 IoT gateway using ATECC608B.
 *
 * Three encryption formats are supported:
 *
 *   v1  ($enc:v1:)  HMAC-KDF on ATECC slot 1 + software AES-256-GCM.
 *                   Legacy format — decrypt-only for migration.
 *
 *   v1b ($enc:v1b:) HMAC-KDF on ATECC slot 13 + software AES-256-GCM.
 *                   Replaces v1 for key separation (dedicated KDF master).
 *
 *   v2  ($enc:v2:)  Hardware AES-128-GCM via ATECC slot 6 or 7.
 *                   Active slot tracked in NVS; rotation via crypto_store_rotate().
 *
 * Binary blob layouts (same for v1 and v1b):
 *   v1/v1b: salt[16] | iv[12] | tag[16] | ciphertext[n]   (44 + n bytes)
 *   v2:     iv[12]   | tag[16] | ciphertext[n]             (28 + n bytes)
 */

#include "crypto_store.h"
#include "security_mgr.h"
#include "esp_log.h"
#include "esp_random.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "mbedtls/gcm.h"
#include "mbedtls/base64.h"
#include "mbedtls/md.h"
#include "cryptoauthlib.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdlib.h>

static const char *TAG = "crypto_store";

/* Domain separator for v1 (slot 1): "iotgw.cred.v1\x00" = 14 bytes */
static const uint8_t DOMAIN_SEP_V1[] = "iotgw.cred.v1";
#define DOMAIN_SEP_V1_LEN 14  /* sizeof includes trailing NUL */

/* Domain separator for v1b (slot 13): "iotgw.cred.v1.kdf13\x00" = 20 bytes */
static const uint8_t DOMAIN_SEP_V1B[] = "iotgw.cred.v1.kdf13";
#define DOMAIN_SEP_V1B_LEN 20  /* sizeof includes trailing NUL */

#define CRYPTO_NVS_NAMESPACE   "crypto"
#define CRYPTO_NVS_AES_SLOT    "active_aes"

static bool               s_initialized  = false;
static crypto_store_mode_t s_mode        = CRYPTO_MODE_NONE;
static uint8_t             s_active_aes_slot = ATECC_SLOT_CRED_AES; /* 6 or 7 */
static SemaphoreHandle_t   s_init_mutex;
static SemaphoreHandle_t   s_slot_mutex;  /* protects s_active_aes_slot swaps */

/* -------------------------------------------------------------------------
 * Internal helpers
 * ---------------------------------------------------------------------- */

/**
 * @brief Overwrite a buffer in a way the compiler cannot optimise away.
 */
static void secure_zero(void *ptr, size_t len)
{
    volatile uint8_t *p = (volatile uint8_t *)ptr;
    for (size_t i = 0; i < len; i++) {
        p[i] = 0;
    }
}

/**
 * @brief Best-effort ATECC wake recovery for direct atcab_aes_* calls.
 *
 * When the ATECC goes to sleep after ~1.3 s of idle the next command
 * returns ATCA_WAKE_SUCCESS instead of the expected status.  A short
 * delay lets the chip finish its wake sequence so the caller can retry.
 */
static ATCA_STATUS atecc_wake_retry_delay(ATCA_STATUS status)
{
    if (status == ATCA_WAKE_SUCCESS) {
        ESP_LOGD(TAG, "ATECC wake recovery — delaying before retry");
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return status;
}

/* -------------------------------------------------------------------------
 * Mode 1 helpers (HMAC-KDF + software AES-256-GCM)
 * ---------------------------------------------------------------------- */

/**
 * @brief Derive a 32-byte AES key from an ATECC HMAC slot and a random salt.
 *
 * @param salt       16-byte random salt
 * @param key_out    32-byte output buffer
 * @param slot       ATECC HMAC slot to use (ignored in DEV mode)
 * @param domain     Domain separator bytes
 * @param domain_len Length of domain separator (including trailing NUL)
 */
static esp_err_t derive_key_hmac(const uint8_t salt[CRYPTO_STORE_SALT_LEN],
                                  uint8_t key_out[32],
                                  uint8_t slot,
                                  const uint8_t *domain, size_t domain_len)
{
    uint8_t input[DOMAIN_SEP_V1B_LEN + CRYPTO_STORE_SALT_LEN]; /* max size */
    if (domain_len + CRYPTO_STORE_SALT_LEN > sizeof(input)) {
        return ESP_ERR_INVALID_ARG;
    }
    memcpy(input, domain, domain_len);
    memcpy(input + domain_len, salt, CRYPTO_STORE_SALT_LEN);
    size_t input_len = domain_len + CRYPTO_STORE_SALT_LEN;

    if (s_mode == CRYPTO_MODE_DEV) {
        /* Software HMAC-SHA256 with a zero key — INSECURE, dev only */
        const uint8_t zero_key[32] = {0};
        int ret = mbedtls_md_hmac(
            mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
            zero_key, sizeof(zero_key),
            input, input_len,
            key_out);
        if (ret != 0) {
            ESP_LOGE(TAG, "mbedtls_md_hmac failed: -0x%04X", (unsigned int)-ret);
            return ESP_FAIL;
        }
        return ESP_OK;
    }

    esp_err_t err = security_mgr_hmac_sha256(slot, input, input_len, key_out);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "security_mgr_hmac_sha256(slot %d) failed: %s",
                 slot, esp_err_to_name(err));
    }
    return err;
}

/** Derive key using legacy v1 path (slot 1). */
static esp_err_t derive_key_v1(const uint8_t salt[CRYPTO_STORE_SALT_LEN],
                                uint8_t key_out[32])
{
    return derive_key_hmac(salt, key_out, ATECC_SLOT_CONFIG_HMAC,
                           DOMAIN_SEP_V1, DOMAIN_SEP_V1_LEN);
}

/** Derive key using v1b path (slot 13 — dedicated KDF master). */
static esp_err_t derive_key_v1b(const uint8_t salt[CRYPTO_STORE_SALT_LEN],
                                 uint8_t key_out[32])
{
    return derive_key_hmac(salt, key_out, ATECC_SLOT_KDF_MASTER,
                           DOMAIN_SEP_V1B, DOMAIN_SEP_V1B_LEN);
}

/**
 * @brief Encrypt plaintext using HMAC-KDF + software AES-256-GCM.
 *
 * New encryptions use v1b (slot 13) with prefix "$enc:v1b:".
 * Output format (NUL-terminated):
 *   "$enc:v1b:" + base64(salt[16] | iv[12] | tag[16] | ciphertext)
 */
static esp_err_t encrypt_v1(const char *plaintext,
                             char *out_buf, size_t out_buf_len,
                             size_t *out_len)
{
    esp_err_t     err     = ESP_OK;
    size_t        pt_len  = strlen(plaintext);
    size_t        blob_len = CRYPTO_STORE_V1_OVERHEAD + pt_len;
    uint8_t      *blob    = NULL;
    uint8_t       salt[CRYPTO_STORE_SALT_LEN];
    uint8_t       iv[CRYPTO_STORE_IV_LEN];
    uint8_t       key[32];

    /* Pointers into blob regions */
    uint8_t *b_salt = NULL;
    uint8_t *b_iv   = NULL;
    uint8_t *b_tag  = NULL;
    uint8_t *b_ct   = NULL;

    mbedtls_gcm_context ctx;
    mbedtls_gcm_init(&ctx);

    blob = malloc(blob_len);
    if (!blob) {
        ESP_LOGE(TAG, "encrypt_v1: malloc(%zu) failed", blob_len);
        err = ESP_ERR_NO_MEM;
        goto cleanup;
    }

    /* Generate random salt and IV */
    esp_fill_random(salt, sizeof(salt));
    esp_fill_random(iv,   sizeof(iv));

    /* Derive 32-byte AES key using slot 13 (v1b) */
    err = derive_key_v1b(salt, key);
    if (err != ESP_OK) {
        goto cleanup;
    }

    /* Lay out the blob: salt | iv | tag | ciphertext */
    b_salt = blob;
    b_iv   = blob + CRYPTO_STORE_SALT_LEN;
    b_tag  = blob + CRYPTO_STORE_SALT_LEN + CRYPTO_STORE_IV_LEN;
    b_ct   = blob + CRYPTO_STORE_V1_OVERHEAD;

    memcpy(b_salt, salt, CRYPTO_STORE_SALT_LEN);
    memcpy(b_iv,   iv,   CRYPTO_STORE_IV_LEN);

    /* AES-256-GCM encrypt */
    int mret = mbedtls_gcm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, key, 256);
    if (mret != 0) {
        ESP_LOGE(TAG, "mbedtls_gcm_setkey failed: -0x%04X", (unsigned int)-mret);
        err = ESP_FAIL;
        goto cleanup;
    }

    mret = mbedtls_gcm_crypt_and_tag(
        &ctx, MBEDTLS_GCM_ENCRYPT,
        pt_len,
        iv,   CRYPTO_STORE_IV_LEN,
        NULL, 0,
        (const unsigned char *)plaintext,
        b_ct,
        CRYPTO_STORE_TAG_LEN,
        b_tag);
    if (mret != 0) {
        ESP_LOGE(TAG, "mbedtls_gcm_crypt_and_tag failed: -0x%04X", (unsigned int)-mret);
        err = ESP_FAIL;
        goto cleanup;
    }

    /* Prefix + base64-encode the blob */
    memcpy(out_buf, CRYPTO_STORE_ENC_V1B_PREFIX, CRYPTO_STORE_ENC_V1B_PREFIX_LEN);

    size_t b64_len = 0;
    mret = mbedtls_base64_encode(
        (unsigned char *)out_buf + CRYPTO_STORE_ENC_V1B_PREFIX_LEN,
        out_buf_len - CRYPTO_STORE_ENC_V1B_PREFIX_LEN,
        &b64_len,
        blob, blob_len);
    if (mret != 0) {
        ESP_LOGE(TAG, "mbedtls_base64_encode failed: -0x%04X", (unsigned int)-mret);
        err = (mret == MBEDTLS_ERR_BASE64_BUFFER_TOO_SMALL)
              ? ESP_ERR_NO_MEM : ESP_FAIL;
        goto cleanup;
    }

    *out_len = CRYPTO_STORE_ENC_V1B_PREFIX_LEN + b64_len;
    out_buf[*out_len] = '\0';

cleanup:
    secure_zero(key, sizeof(key));
    mbedtls_gcm_free(&ctx);
    if (blob) {
        secure_zero(blob, blob_len);
        free(blob);
    }
    return err;
}

/**
 * @brief Decrypt a mode 1 blob (base64 payload only, prefix already stripped).
 */
static esp_err_t decrypt_v1(const char *b64_data,
                             char *out_buf, size_t out_buf_len)
{
    esp_err_t err = ESP_OK;
    uint8_t  *blob = NULL;
    size_t    b64_input_len = strlen(b64_data);
    /* Upper bound on decoded size */
    size_t    blob_buf_len  = (b64_input_len / 4) * 3 + 4;
    size_t    blob_len      = 0;
    uint8_t   key[32];

    mbedtls_gcm_context ctx;
    mbedtls_gcm_init(&ctx);

    blob = malloc(blob_buf_len);
    if (!blob) {
        ESP_LOGE(TAG, "decrypt_v1: malloc(%zu) failed", blob_buf_len);
        err = ESP_ERR_NO_MEM;
        goto cleanup;
    }

    int mret = mbedtls_base64_decode(blob, blob_buf_len, &blob_len,
                                     (const unsigned char *)b64_data,
                                     b64_input_len);
    if (mret != 0) {
        ESP_LOGE(TAG, "mbedtls_base64_decode failed: -0x%04X", (unsigned int)-mret);
        err = ESP_FAIL;
        goto cleanup;
    }

    if (blob_len < CRYPTO_STORE_V1_OVERHEAD) {
        ESP_LOGE(TAG, "decrypt_v1: blob too short (%zu < %d)",
                 blob_len, CRYPTO_STORE_V1_OVERHEAD);
        err = ESP_ERR_INVALID_ARG;
        goto cleanup;
    }

    size_t ct_len = blob_len - CRYPTO_STORE_V1_OVERHEAD;

    if (out_buf_len < ct_len + 1) {
        ESP_LOGE(TAG, "decrypt_v1: output buffer too small (%zu < %zu)",
                 out_buf_len, ct_len + 1);
        err = ESP_ERR_NO_MEM;
        goto cleanup;
    }

    const uint8_t *b_salt = blob;
    const uint8_t *b_iv   = blob + CRYPTO_STORE_SALT_LEN;
    const uint8_t *b_tag  = blob + CRYPTO_STORE_SALT_LEN + CRYPTO_STORE_IV_LEN;
    const uint8_t *b_ct   = blob + CRYPTO_STORE_V1_OVERHEAD;

    err = derive_key_v1(b_salt, key);
    if (err != ESP_OK) {
        goto cleanup;
    }

    mret = mbedtls_gcm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, key, 256);
    if (mret != 0) {
        ESP_LOGE(TAG, "mbedtls_gcm_setkey failed: -0x%04X", (unsigned int)-mret);
        err = ESP_FAIL;
        goto cleanup;
    }

    mret = mbedtls_gcm_auth_decrypt(
        &ctx,
        ct_len,
        b_iv,  CRYPTO_STORE_IV_LEN,
        NULL,  0,
        b_tag, CRYPTO_STORE_TAG_LEN,
        b_ct,
        (unsigned char *)out_buf);
    if (mret == MBEDTLS_ERR_GCM_AUTH_FAILED) {
        ESP_LOGW(TAG, "decrypt_v1: GCM authentication failed — tag mismatch");
        secure_zero(out_buf, ct_len);
        err = ESP_ERR_INVALID_STATE;
        goto cleanup;
    }
    if (mret != 0) {
        ESP_LOGE(TAG, "mbedtls_gcm_auth_decrypt failed: -0x%04X", (unsigned int)-mret);
        secure_zero(out_buf, ct_len);
        err = ESP_FAIL;
        goto cleanup;
    }

    out_buf[ct_len] = '\0';

cleanup:
    secure_zero(key, sizeof(key));
    mbedtls_gcm_free(&ctx);
    if (blob) {
        secure_zero(blob, blob_buf_len);
        free(blob);
    }
    return err;
}

/**
 * @brief Decrypt a mode v1b blob (base64 payload only, prefix already stripped).
 *
 * Uses slot 13 (KDF master) with the v1b domain separator.
 */
static esp_err_t decrypt_v1b(const char *b64_data,
                              char *out_buf, size_t out_buf_len)
{
    esp_err_t err = ESP_OK;
    uint8_t  *blob = NULL;
    size_t    b64_input_len = strlen(b64_data);
    size_t    blob_buf_len  = (b64_input_len / 4) * 3 + 4;
    size_t    blob_len      = 0;
    uint8_t   key[32];

    mbedtls_gcm_context ctx;
    mbedtls_gcm_init(&ctx);

    blob = malloc(blob_buf_len);
    if (!blob) {
        ESP_LOGE(TAG, "decrypt_v1b: malloc(%zu) failed", blob_buf_len);
        err = ESP_ERR_NO_MEM;
        goto cleanup;
    }

    int mret = mbedtls_base64_decode(blob, blob_buf_len, &blob_len,
                                     (const unsigned char *)b64_data,
                                     b64_input_len);
    if (mret != 0) {
        ESP_LOGE(TAG, "mbedtls_base64_decode failed: -0x%04X", (unsigned int)-mret);
        err = ESP_FAIL;
        goto cleanup;
    }

    if (blob_len < CRYPTO_STORE_V1_OVERHEAD) {
        ESP_LOGE(TAG, "decrypt_v1b: blob too short (%zu < %d)",
                 blob_len, CRYPTO_STORE_V1_OVERHEAD);
        err = ESP_ERR_INVALID_ARG;
        goto cleanup;
    }

    size_t ct_len = blob_len - CRYPTO_STORE_V1_OVERHEAD;

    if (out_buf_len < ct_len + 1) {
        ESP_LOGE(TAG, "decrypt_v1b: output buffer too small (%zu < %zu)",
                 out_buf_len, ct_len + 1);
        err = ESP_ERR_NO_MEM;
        goto cleanup;
    }

    const uint8_t *b_salt = blob;
    const uint8_t *b_iv   = blob + CRYPTO_STORE_SALT_LEN;
    const uint8_t *b_tag  = blob + CRYPTO_STORE_SALT_LEN + CRYPTO_STORE_IV_LEN;
    const uint8_t *b_ct   = blob + CRYPTO_STORE_V1_OVERHEAD;

    err = derive_key_v1b(b_salt, key);
    if (err != ESP_OK) {
        goto cleanup;
    }

    mret = mbedtls_gcm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, key, 256);
    if (mret != 0) {
        ESP_LOGE(TAG, "mbedtls_gcm_setkey failed: -0x%04X", (unsigned int)-mret);
        err = ESP_FAIL;
        goto cleanup;
    }

    mret = mbedtls_gcm_auth_decrypt(
        &ctx,
        ct_len,
        b_iv,  CRYPTO_STORE_IV_LEN,
        NULL,  0,
        b_tag, CRYPTO_STORE_TAG_LEN,
        b_ct,
        (unsigned char *)out_buf);
    if (mret == MBEDTLS_ERR_GCM_AUTH_FAILED) {
        ESP_LOGW(TAG, "decrypt_v1b: GCM authentication failed — tag mismatch");
        secure_zero(out_buf, ct_len);
        err = ESP_ERR_INVALID_STATE;
        goto cleanup;
    }
    if (mret != 0) {
        ESP_LOGE(TAG, "mbedtls_gcm_auth_decrypt failed: -0x%04X", (unsigned int)-mret);
        secure_zero(out_buf, ct_len);
        err = ESP_FAIL;
        goto cleanup;
    }

    out_buf[ct_len] = '\0';

cleanup:
    secure_zero(key, sizeof(key));
    mbedtls_gcm_free(&ctx);
    if (blob) {
        secure_zero(blob, blob_buf_len);
        free(blob);
    }
    return err;
}

/* -------------------------------------------------------------------------
 * Mode 2 helpers (hardware AES-128-GCM via ATECC slot 6/7)
 * ---------------------------------------------------------------------- */

/**
 * @brief Encrypt plaintext using mode 2 (hardware AES-128-GCM, active ATECC slot).
 *
 * Output format (NUL-terminated):
 *   "$enc:v2:" + base64(iv[12] | tag[16] | ciphertext)
 */
static esp_err_t encrypt_v2(const char *plaintext,
                             char *out_buf, size_t out_buf_len,
                             size_t *out_len)
{
    esp_err_t err    = ESP_OK;
    size_t    pt_len = strlen(plaintext);
    size_t    blob_len = CRYPTO_STORE_V2_OVERHEAD + pt_len;
    uint8_t  *blob   = NULL;
    uint8_t   iv[CRYPTO_STORE_IV_LEN];

    blob = malloc(blob_len);
    if (!blob) {
        ESP_LOGE(TAG, "encrypt_v2: malloc(%zu) failed", blob_len);
        return ESP_ERR_NO_MEM;
    }

    /* Generate a random IV */
    esp_fill_random(iv, sizeof(iv));

    uint8_t *b_iv  = blob;
    uint8_t *b_tag = blob + CRYPTO_STORE_IV_LEN;
    uint8_t *b_ct  = blob + CRYPTO_STORE_V2_OVERHEAD;

    memcpy(b_iv, iv, CRYPTO_STORE_IV_LEN);

    /* Hardware AES-128-GCM via CryptoAuthLib */
    atca_aes_gcm_ctx_t aes_ctx;

    ATCA_STATUS astatus = atcab_aes_gcm_init(&aes_ctx,
                                             s_active_aes_slot, 0,
                                             iv, sizeof(iv));
    if (astatus == ATCA_WAKE_SUCCESS) {
        /* Wake recovery: brief delay then retry the full sequence */
        atecc_wake_retry_delay(astatus);
        astatus = atcab_aes_gcm_init(&aes_ctx,
                                     s_active_aes_slot, 0,
                                     iv, sizeof(iv));
    }
    if (astatus != ATCA_SUCCESS) {
        ESP_LOGE(TAG, "atcab_aes_gcm_init failed: 0x%02X", astatus);
        err = ESP_FAIL;
        goto cleanup_v2_enc;
    }

    if (pt_len > 0) {
        astatus = atcab_aes_gcm_encrypt_update(&aes_ctx,
                                               (const uint8_t *)plaintext,
                                               (uint32_t)pt_len,
                                               b_ct);
        if (astatus != ATCA_SUCCESS) {
            ESP_LOGE(TAG, "atcab_aes_gcm_encrypt_update failed: 0x%02X", astatus);
            err = ESP_FAIL;
            goto cleanup_v2_enc;
        }
    }

    astatus = atcab_aes_gcm_encrypt_finish(&aes_ctx,
                                           b_tag,
                                           CRYPTO_STORE_TAG_LEN);
    if (astatus != ATCA_SUCCESS) {
        ESP_LOGE(TAG, "atcab_aes_gcm_encrypt_finish failed: 0x%02X", astatus);
        err = ESP_FAIL;
        goto cleanup_v2_enc;
    }

    /* Prefix + base64-encode the blob */
    memcpy(out_buf, CRYPTO_STORE_ENC_V2_PREFIX, CRYPTO_STORE_ENC_V2_PREFIX_LEN);

    size_t b64_len = 0;
    int mret = mbedtls_base64_encode(
        (unsigned char *)out_buf + CRYPTO_STORE_ENC_V2_PREFIX_LEN,
        out_buf_len - CRYPTO_STORE_ENC_V2_PREFIX_LEN,
        &b64_len,
        blob, blob_len);
    if (mret != 0) {
        ESP_LOGE(TAG, "mbedtls_base64_encode (v2) failed: -0x%04X", (unsigned int)-mret);
        err = (mret == MBEDTLS_ERR_BASE64_BUFFER_TOO_SMALL)
              ? ESP_ERR_NO_MEM : ESP_FAIL;
        goto cleanup_v2_enc;
    }

    *out_len = CRYPTO_STORE_ENC_V2_PREFIX_LEN + b64_len;
    out_buf[*out_len] = '\0';

cleanup_v2_enc:
    secure_zero(blob, blob_len);
    free(blob);
    return err;
}

/**
 * @brief Decrypt a mode 2 blob (base64 payload only, prefix already stripped).
 */
static esp_err_t decrypt_v2(const char *b64_data,
                             char *out_buf, size_t out_buf_len)
{
    esp_err_t err = ESP_OK;
    uint8_t  *blob = NULL;
    size_t    b64_input_len = strlen(b64_data);
    size_t    blob_buf_len  = (b64_input_len / 4) * 3 + 4;
    size_t    blob_len      = 0;

    blob = malloc(blob_buf_len);
    if (!blob) {
        ESP_LOGE(TAG, "decrypt_v2: malloc(%zu) failed", blob_buf_len);
        return ESP_ERR_NO_MEM;
    }

    int mret = mbedtls_base64_decode(blob, blob_buf_len, &blob_len,
                                     (const unsigned char *)b64_data,
                                     b64_input_len);
    if (mret != 0) {
        ESP_LOGE(TAG, "mbedtls_base64_decode (v2) failed: -0x%04X", (unsigned int)-mret);
        err = ESP_FAIL;
        goto cleanup_v2_dec;
    }

    if (blob_len < CRYPTO_STORE_V2_OVERHEAD) {
        ESP_LOGE(TAG, "decrypt_v2: blob too short (%zu < %d)",
                 blob_len, CRYPTO_STORE_V2_OVERHEAD);
        err = ESP_ERR_INVALID_ARG;
        goto cleanup_v2_dec;
    }

    size_t ct_len = blob_len - CRYPTO_STORE_V2_OVERHEAD;

    if (out_buf_len < ct_len + 1) {
        ESP_LOGE(TAG, "decrypt_v2: output buffer too small (%zu < %zu)",
                 out_buf_len, ct_len + 1);
        err = ESP_ERR_NO_MEM;
        goto cleanup_v2_dec;
    }

    const uint8_t *b_iv  = blob;
    const uint8_t *b_tag = blob + CRYPTO_STORE_IV_LEN;
    const uint8_t *b_ct  = blob + CRYPTO_STORE_V2_OVERHEAD;

    /* Hardware AES-128-GCM decrypt via CryptoAuthLib */
    atca_aes_gcm_ctx_t aes_ctx;

    ATCA_STATUS astatus = atcab_aes_gcm_init(&aes_ctx,
                                             s_active_aes_slot, 0,
                                             b_iv, CRYPTO_STORE_IV_LEN);
    if (astatus == ATCA_WAKE_SUCCESS) {
        atecc_wake_retry_delay(astatus);
        astatus = atcab_aes_gcm_init(&aes_ctx,
                                     s_active_aes_slot, 0,
                                     b_iv, CRYPTO_STORE_IV_LEN);
    }
    if (astatus != ATCA_SUCCESS) {
        ESP_LOGE(TAG, "atcab_aes_gcm_init (decrypt) failed: 0x%02X", astatus);
        err = ESP_FAIL;
        goto cleanup_v2_dec;
    }

    if (ct_len > 0) {
        astatus = atcab_aes_gcm_decrypt_update(&aes_ctx,
                                               b_ct,
                                               (uint32_t)ct_len,
                                               (uint8_t *)out_buf);
        if (astatus != ATCA_SUCCESS) {
            ESP_LOGE(TAG, "atcab_aes_gcm_decrypt_update failed: 0x%02X", astatus);
            err = ESP_FAIL;
            goto cleanup_v2_dec;
        }
    }

    bool is_verified = false;
    astatus = atcab_aes_gcm_decrypt_finish(&aes_ctx,
                                           b_tag,
                                           CRYPTO_STORE_TAG_LEN,
                                           &is_verified);
    if (astatus != ATCA_SUCCESS) {
        ESP_LOGE(TAG, "atcab_aes_gcm_decrypt_finish failed: 0x%02X", astatus);
        err = ESP_FAIL;
        goto cleanup_v2_dec;
    }

    if (!is_verified) {
        ESP_LOGW(TAG, "decrypt_v2: GCM authentication failed — tag mismatch");
        /* Zero out any partial plaintext that was written */
        secure_zero(out_buf, ct_len);
        err = ESP_ERR_INVALID_STATE;
        goto cleanup_v2_dec;
    }

    out_buf[ct_len] = '\0';

cleanup_v2_dec:
    secure_zero(blob, blob_buf_len);
    free(blob);
    return err;
}

/* -------------------------------------------------------------------------
 * Public API
 * ---------------------------------------------------------------------- */

esp_err_t crypto_store_init(bool dev_mode_fallback)
{
    if (!s_init_mutex) {
        s_init_mutex = xSemaphoreCreateMutex();
        if (!s_init_mutex) {
            ESP_LOGE(TAG, "Failed to create init mutex");
            return ESP_ERR_NO_MEM;
        }
    }
    if (!s_slot_mutex) {
        s_slot_mutex = xSemaphoreCreateMutex();
        if (!s_slot_mutex) {
            ESP_LOGE(TAG, "Failed to create slot mutex");
            return ESP_ERR_NO_MEM;
        }
    }

    xSemaphoreTake(s_init_mutex, portMAX_DELAY);
    if (s_initialized) {
        xSemaphoreGive(s_init_mutex);
        return ESP_OK;
    }

    if (security_mgr_is_available()) {
        /*
         * Probe hardware AES on slot 6 by attempting a single-block
         * encryption of a 16-byte zero block.  A successful return
         * indicates the slot is provisioned and the chip supports hw AES.
         */
        uint8_t test_in[16]  = {0};
        uint8_t test_out[16] = {0};

        ATCA_STATUS probe = atcab_aes_encrypt(ATECC_SLOT_CRED_AES, 0,
                                              test_in, test_out);
        secure_zero(test_out, sizeof(test_out));

        if (probe == ATCA_SUCCESS) {
            s_mode = CRYPTO_MODE_HW_AES;

            /* Load active AES slot from NVS (defaults to slot 6) */
            nvs_handle_t nvs;
            if (nvs_open(CRYPTO_NVS_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
                uint8_t slot = 0;
                if (nvs_get_u8(nvs, CRYPTO_NVS_AES_SLOT, &slot) == ESP_OK &&
                    (slot == ATECC_SLOT_CRED_AES || slot == ATECC_SLOT_CRED_AES_ROTATE)) {
                    s_active_aes_slot = slot;
                }
                nvs_close(nvs);
            }

            ESP_LOGI(TAG, "Encryption mode: HW_AES (ATECC slot %d AES-128-GCM)",
                     s_active_aes_slot);
        } else {
            s_mode = CRYPTO_MODE_HMAC_KDF;
            ESP_LOGI(TAG, "Encryption mode: HMAC_KDF (ATECC slot 13 KDF + sw AES-256-GCM)"
                     " — hw AES probe returned 0x%02X", probe);
        }
    } else if (dev_mode_fallback) {
#ifdef CONFIG_CRYPTO_STORE_REJECT_DEV_MODE
        ESP_LOGE(TAG, "ATECC608B unavailable and CONFIG_CRYPTO_STORE_REJECT_DEV_MODE is set — refusing DEV mode");
        xSemaphoreGive(s_init_mutex);
        return ESP_ERR_NOT_SUPPORTED;
#endif
        s_mode = CRYPTO_MODE_DEV;
        ESP_LOGW(TAG, "⚠ Encryption mode: DEV (zero-key sw AES-256-GCM) — INSECURE, NOT FOR PRODUCTION");
    } else {
        s_mode = CRYPTO_MODE_NONE;
        ESP_LOGE(TAG, "ATECC608B unavailable and dev-mode fallback disabled");
        xSemaphoreGive(s_init_mutex);
        return ESP_ERR_NOT_SUPPORTED;
    }

    s_initialized = true;
    xSemaphoreGive(s_init_mutex);
    return ESP_OK;
}

bool crypto_store_is_available(void)
{
    return s_initialized && (s_mode != CRYPTO_MODE_NONE);
}

crypto_store_mode_t crypto_store_get_mode(void)
{
    return s_mode;
}

esp_err_t crypto_store_encrypt(const char *plaintext,
                                char *out_buf, size_t out_buf_len,
                                size_t *out_len)
{
    if (!s_initialized || s_mode == CRYPTO_MODE_NONE) {
        ESP_LOGE(TAG, "crypto_store_encrypt: subsystem not initialised");
        return ESP_ERR_INVALID_STATE;
    }
    if (!plaintext || !out_buf || !out_len) {
        return ESP_ERR_INVALID_ARG;
    }

    size_t pt_len = strlen(plaintext);
    size_t min_out = CRYPTO_STORE_MAX_ENC_LEN(pt_len);
    if (out_buf_len < min_out) {
        ESP_LOGE(TAG, "crypto_store_encrypt: output buffer too small"
                 " (%zu < %zu)", out_buf_len, min_out);
        return ESP_ERR_NO_MEM;
    }

    if (s_mode == CRYPTO_MODE_HW_AES) {
        return encrypt_v2(plaintext, out_buf, out_buf_len, out_len);
    }

    /* CRYPTO_MODE_HMAC_KDF and CRYPTO_MODE_DEV both use v1b format */
    return encrypt_v1(plaintext, out_buf, out_buf_len, out_len);
}

/**
 * @brief Try decrypting a v2 blob with the given slot.
 */
static esp_err_t decrypt_v2_with_slot(const char *b64_data,
                                       char *out_buf, size_t out_buf_len,
                                       uint8_t slot)
{
    xSemaphoreTake(s_slot_mutex, portMAX_DELAY);
    uint8_t saved = s_active_aes_slot;
    s_active_aes_slot = slot;
    esp_err_t err = decrypt_v2(b64_data, out_buf, out_buf_len);
    s_active_aes_slot = saved;
    xSemaphoreGive(s_slot_mutex);
    return err;
}

esp_err_t crypto_store_decrypt(const char *enc_token,
                                char *out_buf, size_t out_buf_len)
{
    if (!s_initialized || s_mode == CRYPTO_MODE_NONE) {
        ESP_LOGE(TAG, "crypto_store_decrypt: subsystem not initialised");
        return ESP_ERR_INVALID_STATE;
    }
    if (!enc_token || !out_buf) {
        return ESP_ERR_INVALID_ARG;
    }

    /* v1b: slot 13 KDF (new) */
    if (strncmp(enc_token,
                CRYPTO_STORE_ENC_V1B_PREFIX,
                CRYPTO_STORE_ENC_V1B_PREFIX_LEN) == 0) {
        return decrypt_v1b(enc_token + CRYPTO_STORE_ENC_V1B_PREFIX_LEN,
                           out_buf, out_buf_len);
    }

    /* v1: slot 1 KDF (legacy, kept for migration) */
    if (strncmp(enc_token,
                CRYPTO_STORE_ENC_V1_PREFIX,
                CRYPTO_STORE_ENC_V1_PREFIX_LEN) == 0) {
        return decrypt_v1(enc_token + CRYPTO_STORE_ENC_V1_PREFIX_LEN,
                          out_buf, out_buf_len);
    }

    /* v2: hardware AES — try active slot first, then alternate on auth failure */
    if (strncmp(enc_token,
                CRYPTO_STORE_ENC_V2_PREFIX,
                CRYPTO_STORE_ENC_V2_PREFIX_LEN) == 0) {
        const char *b64 = enc_token + CRYPTO_STORE_ENC_V2_PREFIX_LEN;
        esp_err_t err = decrypt_v2(b64, out_buf, out_buf_len);
        if (err == ESP_ERR_INVALID_STATE) {
            /* GCM auth failed — try the alternate slot */
            uint8_t alt = (s_active_aes_slot == ATECC_SLOT_CRED_AES)
                          ? ATECC_SLOT_CRED_AES_ROTATE
                          : ATECC_SLOT_CRED_AES;
            ESP_LOGW(TAG, "v2 decrypt: trying alternate slot %d", alt);
            err = decrypt_v2_with_slot(b64, out_buf, out_buf_len, alt);
        }
        return err;
    }

    ESP_LOGE(TAG, "crypto_store_decrypt: unrecognised prefix in token");
    return ESP_ERR_INVALID_ARG;
}

uint8_t crypto_store_active_aes_slot(void)
{
    return s_active_aes_slot;
}

/* -------------------------------------------------------------------------
 * Key rotation — re-encrypt all v2 tokens from active slot to alternate
 * ---------------------------------------------------------------------- */

/* Guard against absurdly large credential strings (e.g. corrupted JSON) */
#define CRYPTO_MAX_CREDENTIAL_LEN  8192

static void rotate_tree(cJSON *node, uint8_t old_slot, uint8_t new_slot,
                         int *ok_count, int *fail_count)
{
    if (!node) return;

    if (cJSON_IsString(node) && node->valuestring &&
        strncmp(node->valuestring, CRYPTO_STORE_ENC_V2_PREFIX,
                CRYPTO_STORE_ENC_V2_PREFIX_LEN) == 0) {
        /* Decrypt with old slot */
        size_t buf_len = strlen(node->valuestring) + 1;
        if (buf_len > CRYPTO_MAX_CREDENTIAL_LEN) {
            ESP_LOGE(TAG, "Credential too large for rotation (%zu bytes)", buf_len);
            (*fail_count)++;
            goto recurse;
        }
        char *pt_buf = malloc(buf_len);
        if (!pt_buf) { (*fail_count)++; goto recurse; }

        esp_err_t err = decrypt_v2_with_slot(
            node->valuestring + CRYPTO_STORE_ENC_V2_PREFIX_LEN,
            pt_buf, buf_len, old_slot);
        if (err != ESP_OK) {
            free(pt_buf);
            (*fail_count)++;
            goto recurse;
        }

        /* Re-encrypt with new slot */
        size_t pt_len = strlen(pt_buf);
        size_t enc_buf_len = CRYPTO_STORE_MAX_ENC_LEN(pt_len);
        char *enc_buf = malloc(enc_buf_len);
        if (!enc_buf) {
            secure_zero(pt_buf, buf_len);
            free(pt_buf);
            (*fail_count)++;
            goto recurse;
        }

        xSemaphoreTake(s_slot_mutex, portMAX_DELAY);
        uint8_t saved = s_active_aes_slot;
        s_active_aes_slot = new_slot;
        size_t out_len = 0;
        err = encrypt_v2(pt_buf, enc_buf, enc_buf_len, &out_len);
        s_active_aes_slot = saved;
        xSemaphoreGive(s_slot_mutex);

        secure_zero(pt_buf, buf_len);
        free(pt_buf);

        if (err == ESP_OK) {
            char *result = cJSON_SetValuestring(node, enc_buf);
            if (result) {
                (*ok_count)++;
            } else {
                ESP_LOGE(TAG, "cJSON_SetValuestring failed during rotation");
                (*fail_count)++;
            }
        } else {
            (*fail_count)++;
        }
        free(enc_buf);
    }

recurse:;
    cJSON *child = node->child;
    while (child) {
        rotate_tree(child, old_slot, new_slot, ok_count, fail_count);
        child = child->next;
    }
}

esp_err_t crypto_store_rotate(cJSON *config_tree)
{
    if (!s_initialized || s_mode != CRYPTO_MODE_HW_AES) {
        ESP_LOGE(TAG, "crypto_store_rotate: requires HW_AES mode");
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (!config_tree) return ESP_ERR_INVALID_ARG;

    uint8_t old_slot = s_active_aes_slot;
    uint8_t new_slot = (old_slot == ATECC_SLOT_CRED_AES)
                       ? ATECC_SLOT_CRED_AES_ROTATE
                       : ATECC_SLOT_CRED_AES;

    int ok_count = 0, fail_count = 0;
    rotate_tree(config_tree, old_slot, new_slot, &ok_count, &fail_count);

    if (fail_count > 0) {
        ESP_LOGE(TAG, "Rotation had %d failures out of %d tokens — NOT switching slot",
                 fail_count, ok_count + fail_count);
        return ESP_FAIL;
    }

    /* Persist to NVS BEFORE updating in-memory state so a crash
     * between the two leaves NVS authoritative. */
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(CRYPTO_NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to open NVS for slot rotation: %s", esp_err_to_name(err));
        return ESP_FAIL;
    }
    err = nvs_set_u8(nvs, CRYPTO_NVS_AES_SLOT, new_slot);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to write new AES slot to NVS: %s", esp_err_to_name(err));
        nvs_close(nvs);
        return ESP_FAIL;
    }
    err = nvs_commit(nvs);
    nvs_close(nvs);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS commit failed during rotation: %s", esp_err_to_name(err));
        /* Do NOT update in-memory slot — NVS is authoritative */
        return ESP_FAIL;
    }
    /* Update in-memory state only AFTER successful NVS commit */
    s_active_aes_slot = new_slot;

    ESP_LOGI(TAG, "Rotated %d v2 tokens from slot %d → slot %d",
             ok_count, old_slot, new_slot);
    return ESP_OK;
}

/* -------------------------------------------------------------------------
 * v1 → v1b migration — re-encrypt from slot 1 to slot 13
 * ---------------------------------------------------------------------- */

static void migrate_v1_tree(cJSON *node, int *ok_count, int *fail_count)
{
    if (!node) return;

    if (cJSON_IsString(node) && node->valuestring &&
        strncmp(node->valuestring, CRYPTO_STORE_ENC_V1_PREFIX,
                CRYPTO_STORE_ENC_V1_PREFIX_LEN) == 0 &&
        strncmp(node->valuestring, CRYPTO_STORE_ENC_V1B_PREFIX,
                CRYPTO_STORE_ENC_V1B_PREFIX_LEN) != 0) {
        /* Decrypt with old v1 path (slot 1) */
        size_t buf_len = strlen(node->valuestring) + 1;
        if (buf_len > CRYPTO_MAX_CREDENTIAL_LEN) {
            ESP_LOGE(TAG, "Credential too large for v1 migration (%zu bytes)", buf_len);
            (*fail_count)++;
            goto recurse;
        }
        char *pt_buf = malloc(buf_len);
        if (!pt_buf) { (*fail_count)++; goto recurse; }

        esp_err_t err = decrypt_v1(
            node->valuestring + CRYPTO_STORE_ENC_V1_PREFIX_LEN,
            pt_buf, buf_len);
        if (err != ESP_OK) {
            free(pt_buf);
            (*fail_count)++;
            goto recurse;
        }

        /* Re-encrypt with v1b path (slot 13) */
        size_t pt_len = strlen(pt_buf);
        size_t enc_buf_len = CRYPTO_STORE_MAX_ENC_LEN(pt_len);
        char *enc_buf = malloc(enc_buf_len);
        if (!enc_buf) {
            secure_zero(pt_buf, buf_len);
            free(pt_buf);
            (*fail_count)++;
            goto recurse;
        }

        size_t out_len = 0;
        err = encrypt_v1(pt_buf, enc_buf, enc_buf_len, &out_len);

        secure_zero(pt_buf, buf_len);
        free(pt_buf);

        if (err == ESP_OK) {
            char *result = cJSON_SetValuestring(node, enc_buf);
            if (result) {
                (*ok_count)++;
            } else {
                ESP_LOGE(TAG, "cJSON_SetValuestring failed during v1 migration");
                (*fail_count)++;
            }
        } else {
            (*fail_count)++;
        }
        free(enc_buf);
    }

recurse:;
    cJSON *child = node->child;
    while (child) {
        migrate_v1_tree(child, ok_count, fail_count);
        child = child->next;
    }
}

esp_err_t crypto_store_migrate_v1(cJSON *config_tree)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_mode == CRYPTO_MODE_NONE) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (!config_tree) return ESP_ERR_INVALID_ARG;

    int ok_count = 0, fail_count = 0;
    migrate_v1_tree(config_tree, &ok_count, &fail_count);

    if (fail_count > 0) {
        ESP_LOGE(TAG, "v1→v1b migration had %d failures out of %d tokens",
                 fail_count, ok_count + fail_count);
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Migrated %d v1 tokens to v1b (slot 13)", ok_count);
    return ESP_OK;
}
