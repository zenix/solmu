/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "security_mgr.h"
#include "esp_log.h"
#include "cryptoauthlib.h"
#include "mbedtls/constant_time.h"
#include "mbedtls/platform_util.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <string.h>

static const char *TAG = "sec_mgr";
static SemaphoreHandle_t s_init_mutex;

#ifndef CONFIG_ATECC608C_I2C_SDA
#define CONFIG_ATECC608C_I2C_SDA 6
#endif
#ifndef CONFIG_ATECC608C_I2C_SCL
#define CONFIG_ATECC608C_I2C_SCL 7
#endif
#ifndef CONFIG_ATECC608C_I2C_ADDR
#define CONFIG_ATECC608C_I2C_ADDR 0x60
#endif

static bool s_initialized;
static bool s_atecc_present;

static ATCAIfaceCfg s_atecc_cfg = {
    .iface_type  = ATCA_I2C_IFACE,
    .devtype     = ATECC608B,
    .atcai2c = {
        .address = 0xC0,   /* CONFIG_ATECC608C_I2C_ADDR (0x60) << 1 */
        .bus     = 0,
        .baud    = 100000,
    },
    .wake_delay  = 1500,
    .rx_retries  = 20,
};

/*
 * CryptoAuthLib bug workaround: when the ATECC608B goes to sleep after ~1.3s
 * idle, the library's auto-wake fires but the chip responds with a wake token
 * (status 0x11 → ATCA_WAKE_SUCCESS = -13).  CryptoAuthLib treats this as a
 * fatal error instead of retrying.  Its internal device_state is left as
 * ACTIVE, so a simple atcab_wakeup() is a no-op.  We must tear down the
 * entire I2C context and reinitialize to recover.
 */
#define ATECC_RETRY_ON_WAKE(expr)                                       \
    ({                                                                  \
        ATCA_STATUS _s = (expr);                                        \
        if (_s == ATCA_WAKE_SUCCESS) {                                  \
            ESP_LOGD(TAG, "ATECC wake recovery — reinit + retry");      \
            atcab_release();                                            \
            ATCA_STATUS _init = atcab_init(&s_atecc_cfg);              \
            if (_init == ATCA_SUCCESS) {                                \
                _s = (expr);                                            \
            } else {                                                    \
                ESP_LOGE(TAG, "ATECC reinit failed: 0x%02X", _init);   \
                _s = _init;                                             \
            }                                                           \
        }                                                               \
        _s;                                                             \
    })

/* ---------- Public API ---------- */

esp_err_t security_mgr_init(void)
{
    /* Create the mutex on first call (before any contention is possible). */
    if (!s_init_mutex) {
        s_init_mutex = xSemaphoreCreateMutex();
        if (!s_init_mutex) {
            ESP_LOGE(TAG, "Failed to create init mutex");
            return ESP_ERR_NO_MEM;
        }
    }

    xSemaphoreTake(s_init_mutex, portMAX_DELAY);
    if (s_initialized) {
        xSemaphoreGive(s_init_mutex);
        return ESP_OK;
    }

    s_atecc_cfg.atcai2c.address =
        (uint8_t)(CONFIG_ATECC608C_I2C_ADDR << 1);

    ATCA_STATUS status = atcab_init(&s_atecc_cfg);
    if (status != ATCA_SUCCESS) {
        ESP_LOGW(TAG, "CryptoAuthLib init failed (0x%02X) — running without ATECC608B",
                 status);
        s_atecc_present = false;
        s_initialized = true;
        xSemaphoreGive(s_init_mutex);
        return ESP_OK;
    }

    /* Verify the chip is reachable by reading its revision */
    uint8_t revision[4];
    status = atcab_info(revision);
    if (status == ATCA_SUCCESS) {
        s_atecc_present = true;
        ESP_LOGI(TAG, "ATECC608B detected on I2C (SDA=%d SCL=%d addr=0x%02X)",
                 CONFIG_ATECC608C_I2C_SDA, CONFIG_ATECC608C_I2C_SCL,
                 CONFIG_ATECC608C_I2C_ADDR);
    } else {
        s_atecc_present = false;
        ESP_LOGW(TAG, "ATECC608B not detected — running without hardware security");
        atcab_release();
    }

    s_initialized = true;
    xSemaphoreGive(s_init_mutex);
    return ESP_OK;
}

bool security_mgr_is_available(void)
{
    return s_initialized && s_atecc_present;
}

esp_err_t security_mgr_ecdsa_sign(const uint8_t digest[32],
                                  uint8_t signature[64])
{
    if (!s_atecc_present) {
        ESP_LOGW(TAG, "ATECC608B not available for ECDSA sign");
        return ESP_ERR_NOT_FOUND;
    }

    ATCA_STATUS status = ATECC_RETRY_ON_WAKE(
        atcab_sign(ATECC_SLOT_IDENTITY_KEY, digest, signature));
    if (status != ATCA_SUCCESS) {
        ESP_LOGW(TAG, "atcab_sign failed: 0x%02X", status);
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t security_mgr_ecdsa_verify(const uint8_t digest[32],
                                    const uint8_t signature[64],
                                    uint8_t slot)
{
    if (!s_atecc_present) return ESP_ERR_NOT_FOUND;

    /* Only slots holding ECC public keys are valid for verification */
    if (slot != ATECC_SLOT_FW_SIGN_PUBKEY && slot != ATECC_SLOT_OTA_VERIFY_KEY) {
        ESP_LOGE(TAG, "Invalid ECDSA verify slot: %d", slot);
        return ESP_ERR_INVALID_ARG;
    }

    /* Read the public key from the specified slot.
     * Slots 2 and 10 hold externally-written public keys — use read_pubkey.
     * atcab_get_pubkey (GenKey command) only works on private key slots. */
    uint8_t pubkey[64];
    ATCA_STATUS status = ATECC_RETRY_ON_WAKE(atcab_read_pubkey(slot, pubkey));
    if (status != ATCA_SUCCESS) {
        ESP_LOGW(TAG, "atcab_read_pubkey(slot %d) failed: 0x%02X", slot, status);
        return ESP_FAIL;
    }

    ESP_LOGD(TAG, "ECDSA verify: slot=%d, pubkey[0..3]=%02x%02x%02x%02x, digest[0..3]=%02x%02x%02x%02x",
             slot, pubkey[0], pubkey[1], pubkey[2], pubkey[3],
             digest[0], digest[1], digest[2], digest[3]);

    bool is_verified = false;
    status = ATECC_RETRY_ON_WAKE(
        atcab_verify_extern(digest, signature, pubkey, &is_verified));
    mbedtls_platform_zeroize(pubkey, sizeof(pubkey));
    if (status != ATCA_SUCCESS) {
        ESP_LOGW(TAG, "atcab_verify_extern failed: 0x%02X", status);
        return ESP_FAIL;
    }

    return is_verified ? ESP_OK : ESP_ERR_INVALID_STATE;
}

esp_err_t security_mgr_hmac_sha256(uint8_t slot,
                                   const uint8_t *data, size_t data_len,
                                   uint8_t hmac_out[32])
{
    if (!s_atecc_present) return ESP_ERR_NOT_FOUND;
    if (!data || !hmac_out) return ESP_ERR_INVALID_ARG;

    /* Only slots holding SHA/HMAC keys are valid */
    if (slot != ATECC_SLOT_CONFIG_HMAC  && slot != ATECC_SLOT_PSK_HMAC_0 &&
        slot != ATECC_SLOT_PSK_HMAC_1   && slot != ATECC_SLOT_KDF_MASTER &&
        slot != ATECC_SLOT_FUTURE_AUTH) {
        ESP_LOGE(TAG, "Invalid HMAC slot: %d", slot);
        return ESP_ERR_INVALID_ARG;
    }

    ATCA_STATUS status = ATECC_RETRY_ON_WAKE(
        atcab_sha_hmac(data, data_len, slot, hmac_out, SHA_MODE_TARGET_TEMPKEY));
    if (status != ATCA_SUCCESS) {
        ESP_LOGW(TAG, "atcab_sha_hmac(slot %d) failed: 0x%02X", slot, status);
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t security_mgr_hmac_verify(uint8_t slot,
                                   const uint8_t *data, size_t data_len,
                                   const uint8_t expected_hmac[32])
{
    uint8_t computed[32];
    esp_err_t err = security_mgr_hmac_sha256(slot, data, data_len, computed);
    if (err != ESP_OK) return err;

    /* Constant-time compare using mbedTLS proven implementation */
    int result = mbedtls_ct_memcmp(computed, expected_hmac, 32);
    mbedtls_platform_zeroize(computed, sizeof(computed));

    return (result == 0) ? ESP_OK : ESP_ERR_INVALID_STATE;
}

esp_err_t security_mgr_get_device_cert(uint8_t *cert_buf, size_t *cert_len)
{
    if (!s_atecc_present) return ESP_ERR_NOT_FOUND;
    if (!cert_buf || !cert_len) return ESP_ERR_INVALID_ARG;

    /*
     * Read certificate data from slot 8.
     * ATECC608B data slots 8-15 hold 416 bytes each (13 blocks of 32 bytes).
     * Read up to the requested length, block by block.
     */
    size_t max_len = *cert_len;
    if (max_len > 416) max_len = 416;

    size_t offset = 0;
    while (offset < max_len) {
        size_t block = offset / 32;
        uint8_t buf[32];
        ATCA_STATUS status = ATECC_RETRY_ON_WAKE(atcab_read_zone(ATCA_ZONE_DATA,
                                              ATECC_SLOT_GW_CERTIFICATE,
                                              (uint8_t)block, 0, buf, 32));
        if (status != ATCA_SUCCESS) {
            ESP_LOGW(TAG, "Read cert block %d failed: 0x%02X", (int)block, status);
            *cert_len = offset;
            return (offset > 0) ? ESP_OK : ESP_FAIL;
        }
        size_t copy_len = max_len - offset;
        if (copy_len > 32) copy_len = 32;
        memcpy(cert_buf + offset, buf, copy_len);
        offset += copy_len;
    }

    *cert_len = offset;
    return ESP_OK;
}

esp_err_t security_mgr_get_pubkey(uint8_t pubkey[64])
{
    if (!s_atecc_present) return ESP_ERR_NOT_FOUND;

    ATCA_STATUS status = ATECC_RETRY_ON_WAKE(
        atcab_get_pubkey(ATECC_SLOT_IDENTITY_KEY, pubkey));
    if (status != ATCA_SUCCESS) {
        ESP_LOGW(TAG, "atcab_get_pubkey failed: 0x%02X", status);
        return ESP_FAIL;
    }
    return ESP_OK;
}
