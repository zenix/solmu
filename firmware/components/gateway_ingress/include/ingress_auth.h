/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "cJSON.h"

#ifdef CONFIG_DEVICE_REGISTRY_MAX
#define INGRESS_AUTH_MAX CONFIG_DEVICE_REGISTRY_MAX
#else
#define INGRESS_AUTH_MAX 32
#endif

typedef enum {
    INGRESS_AUTH_NONE,
    INGRESS_AUTH_PSK,
    INGRESS_AUTH_TOKEN,
    INGRESS_AUTH_CERT,
    INGRESS_AUTH_USERPASS,
} ingress_auth_method_t;

typedef struct {
    char                    device_id[32];
    ingress_auth_method_t   method;
    uint8_t                 secret[64];
    uint8_t                 secret_len;
    int8_t                  atecc_slot;    /* -1 = software PSK, 4/5 = ATECC HMAC slot */
    char                    username[64];  /* INGRESS_AUTH_USERPASS: MQTT username */
    char                    password[128]; /* INGRESS_AUTH_USERPASS: MQTT password */
} ingress_auth_entry_t;

typedef struct {
    ingress_auth_entry_t    entries[INGRESS_AUTH_MAX];
    int                     count;
    bool                    enabled;   /* true when count > 0 */
} ingress_auth_store_t;

/*
 * Parse the "auth" object from ingress config into an auth store.
 * auth_obj is a cJSON object keyed by device_id, e.g.:
 *   { "sensor_1": { "method": "psk", "psk": "secret" },
 *     "sensor_2": { "method": "token", "token": "abc" } }
 * If auth_obj is NULL or empty, store->enabled = false.
 */
esp_err_t ingress_auth_load(ingress_auth_store_t *store, const cJSON *auth_obj);

/*
 * Find an auth entry by device_id.
 * Returns NULL if not found.
 */
const ingress_auth_entry_t *ingress_auth_find(const ingress_auth_store_t *store,
                                               const char *device_id);

/*
 * Authenticate a credential against the ingress auth store.
 * Returns ESP_OK            — credential matches
 *         ESP_ERR_NOT_FOUND — device_id not in store
 *         ESP_ERR_INVALID_STATE — bad credential
 */
esp_err_t ingress_auth_authenticate(const ingress_auth_store_t *store,
                                     const char *device_id,
                                     const uint8_t *credential,
                                     size_t cred_len);

/*
 * Certificate-based auth: verify that cert CN matches claimed device_id.
 * The device must be registered in the store with method == INGRESS_AUTH_CERT.
 */
esp_err_t ingress_auth_authenticate_cert(const ingress_auth_store_t *store,
                                          const char *device_id,
                                          const char *cert_cn);
