/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "esp_err.h"
#include "cJSON.h"

#define CFG_NVS_NAMESPACE_USER  "cfg_user"
#define CFG_NVS_NAMESPACE_OTA   "cfg_ota"
#define CFG_NVS_KEY_PREFIX      "config_"
#define CFG_NVS_CHUNK_SIZE      3800   /* < 4 KB NVS blob limit with margin */

esp_err_t  config_manager_init(void);
cJSON     *config_manager_get(void);
esp_err_t  config_manager_set_user(const char *json_str);
esp_err_t  config_manager_set_ota(const char *json_str);
esp_err_t  config_manager_reload(void);
void       config_manager_dump(void);

/**
 * @brief Return the merged config with encrypted values shown as-is.
 *
 * Unlike config_manager_get() which returns the decrypted in-memory tree,
 * this rebuilds the merged config without decrypting "$enc:vN:" tokens.
 * Suitable for serial "config get" display and config export.
 *
 * @return Heap-allocated cJSON tree — caller must cJSON_Delete().
 *         NULL on error.
 */
cJSON     *config_manager_get_display_json(void);

/* Factory defaults — linked from firmware image (const) */
const char *config_factory_defaults_json(void);
