/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

/* ATECC608B slot allocation */
#define ATECC_SLOT_IDENTITY_KEY     0   /* ECC P-256 private (identity ECDSA signing) */
#define ATECC_SLOT_CONFIG_HMAC      1   /* SHA/HMAC key (config auth / Azure SAS) */
#define ATECC_SLOT_FW_SIGN_PUBKEY   2   /* ECC P-256 public (FW signature verify) */
#define ATECC_SLOT_EPHEMERAL_TLS    3   /* ECC P-256 private (ephemeral TLS) */
#define ATECC_SLOT_PSK_HMAC_0       4   /* SHA/HMAC key (PSK device auth primary) */
#define ATECC_SLOT_PSK_HMAC_1       5   /* SHA/HMAC key (PSK device auth backup) */
#define ATECC_SLOT_CRED_AES         6   /* AES-128 key (credential encryption) */
#define ATECC_SLOT_CRED_AES_ROTATE  7   /* AES-128 key (credential rotation / second domain) */
#define ATECC_SLOT_GW_CERTIFICATE   8   /* Data blob (device certificate, writable) */
#define ATECC_SLOT_SIGNER_CA_CERT   9   /* Data blob (signer CA cert, writable) */
#define ATECC_SLOT_OTA_VERIFY_KEY  10   /* ECC P-256 public (OTA signature verify) */
#define ATECC_SLOT_ROOT_CA_CERT    11   /* Data blob (root CA cert / general, writable) */
#define ATECC_SLOT_KDF_MASTER      13   /* SHA/HMAC key (KDF master, secret) */
#define ATECC_SLOT_FUTURE_AUTH     15   /* SHA/HMAC key (reserved future auth, secret) */

esp_err_t security_mgr_init(void);

/* ECDSA P-256 sign a SHA-256 digest using ATECC608C slot 0 */
esp_err_t security_mgr_ecdsa_sign(const uint8_t digest[32],
                                  uint8_t signature[64]);

/* Verify an ECDSA P-256 signature against a public key stored in slot */
esp_err_t security_mgr_ecdsa_verify(const uint8_t digest[32],
                                    const uint8_t signature[64],
                                    uint8_t slot);

/* HMAC-SHA256 using a key in the specified ATECC608C slot */
esp_err_t security_mgr_hmac_sha256(uint8_t slot,
                                   const uint8_t *data, size_t data_len,
                                   uint8_t hmac_out[32]);

/* Verify HMAC: compute and constant-time compare */
esp_err_t security_mgr_hmac_verify(uint8_t slot,
                                   const uint8_t *data, size_t data_len,
                                   const uint8_t expected_hmac[32]);

/* Read the device certificate from ATECC608C */
esp_err_t security_mgr_get_device_cert(uint8_t *cert_buf, size_t *cert_len);

/* Get the public key for the identity slot */
esp_err_t security_mgr_get_pubkey(uint8_t pubkey[64]);

bool security_mgr_is_available(void);
