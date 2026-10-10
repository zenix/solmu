/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Config manager unit tests. Setup: nvs_flash_erase(), nvs_flash_init(), config_manager_init(). */
#include "unity.h"
#include "config_manager.h"
#include "crypto_store.h"
#include "nvs_flash.h"
#include "esp_log.h"
#include "cJSON.h"
#include <string.h>
#include <stdlib.h>

TEST_CASE("config_manager factory then user then ota merge", "[config_manager]")
{
    nvs_flash_erase();
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        err = nvs_flash_init();
    }
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_EQUAL(ESP_OK, config_manager_init());

    cJSON *cfg = config_manager_get();
    TEST_ASSERT_NOT_NULL(cfg);
    cJSON *devices = cJSON_GetObjectItem(cfg, "devices");
    cJSON *pipelines = cJSON_GetObjectItem(cfg, "pipelines");
    TEST_ASSERT_TRUE(cJSON_IsArray(devices));
    TEST_ASSERT_TRUE(cJSON_IsArray(pipelines));
    cJSON_Delete(cfg);

    /* set_user and reload */
    const char *user = "{\"pipelines\":[{\"id\":\"ut\"}]}";
    TEST_ASSERT_EQUAL(ESP_OK, config_manager_set_user(user));
    TEST_ASSERT_EQUAL(ESP_OK, config_manager_reload());
    cfg = config_manager_get();
    TEST_ASSERT_NOT_NULL(cfg);
    pipelines = cJSON_GetObjectItem(cfg, "pipelines");
    TEST_ASSERT_TRUE(cJSON_IsArray(pipelines));
    TEST_ASSERT_GREATER_OR_EQUAL(1, cJSON_GetArraySize(pipelines));
    cJSON *first = cJSON_GetArrayItem(pipelines, 0);
    TEST_ASSERT_NOT_NULL(first);
    cJSON *id = cJSON_GetObjectItem(first, "id");
    TEST_ASSERT_TRUE(cJSON_IsString(id));
    TEST_ASSERT_EQUAL_STRING("ut", id->valuestring);
    cJSON_Delete(cfg);

    /* set_ota and reload */
    const char *ota = "{\"devices\":[{\"id\":\"ota_dev\"}]}";
    TEST_ASSERT_EQUAL(ESP_OK, config_manager_set_ota(ota));
    TEST_ASSERT_EQUAL(ESP_OK, config_manager_reload());
    cfg = config_manager_get();
    TEST_ASSERT_NOT_NULL(cfg);
    devices = cJSON_GetObjectItem(cfg, "devices");
    TEST_ASSERT_TRUE(cJSON_IsArray(devices));
    TEST_ASSERT_GREATER_OR_EQUAL(1, cJSON_GetArraySize(devices));
    first = cJSON_GetArrayItem(devices, 0);
    TEST_ASSERT_NOT_NULL(first);
    id = cJSON_GetObjectItem(first, "id");
    TEST_ASSERT_TRUE(cJSON_IsString(id));
    TEST_ASSERT_EQUAL_STRING("ota_dev", id->valuestring);
    cJSON_Delete(cfg);
}

/* ---------------------------------------------------------------------------
 * Shared helper: erase + reinit NVS, init crypto dev-mode, reload config.
 * Because config_manager_init() is idempotent (s_initialized guard) we always
 * follow it with config_manager_reload() so the in-memory tree reflects the
 * freshly-erased NVS.
 * ------------------------------------------------------------------------- */
static void setup_crypto_env(void)
{
    nvs_flash_erase();
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        err = nvs_flash_init();
    }
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_EQUAL(ESP_OK, crypto_store_init(true));
    /* init is a no-op after the first call; reload always rebuilds from NVS */
    config_manager_init();
    TEST_ASSERT_EQUAL(ESP_OK, config_manager_reload());
}

/* ---------------------------------------------------------------------------
 * Helper: recursively search a cJSON tree for the first string node whose
 * parent key matches `key_name`.  Returns the node or NULL.
 * ------------------------------------------------------------------------- */
static cJSON *find_string_field(cJSON *node, const char *key_name)
{
    if (!node) return NULL;
    if (cJSON_IsString(node) && node->string &&
        strcmp(node->string, key_name) == 0) {
        return node;
    }
    cJSON *child = node->child;
    while (child) {
        cJSON *found = find_string_field(child, key_name);
        if (found) return found;
        child = child->next;
    }
    return NULL;
}

/* ---------------------------------------------------------------------------
 * test_encrypt_pending_on_set_user
 *
 * Verifies that config_manager_set_user() encrypts "$encrypt:" prefixed values
 * before persisting them: the display JSON must contain "$enc:v1:" tokens, not
 * the original plaintext.
 * ------------------------------------------------------------------------- */
TEST_CASE("test_encrypt_pending_on_set_user", "[config_manager]")
{
    setup_crypto_env();

    TEST_ASSERT_EQUAL(ESP_OK,
        config_manager_set_user("{\"auth_header\":\"$encrypt:Bearer token123\"}"));
    TEST_ASSERT_EQUAL(ESP_OK, config_manager_reload());

    /* Display JSON must contain the encrypted token, not the plaintext */
    cJSON *display = config_manager_get_display_json();
    TEST_ASSERT_NOT_NULL(display);
    cJSON *auth_display = find_string_field(display, "auth_header");
    TEST_ASSERT_NOT_NULL(auth_display);
    TEST_ASSERT_TRUE(cJSON_IsString(auth_display));
    TEST_ASSERT_TRUE(crypto_store_is_encrypted(auth_display->valuestring));
    cJSON_Delete(display);

    /* Runtime config must have been decrypted back to the original plaintext */
    cJSON *cfg = config_manager_get();
    TEST_ASSERT_NOT_NULL(cfg);
    cJSON *auth_runtime = find_string_field(cfg, "auth_header");
    TEST_ASSERT_NOT_NULL(auth_runtime);
    TEST_ASSERT_TRUE(cJSON_IsString(auth_runtime));
    TEST_ASSERT_EQUAL_STRING("Bearer token123", auth_runtime->valuestring);
    cJSON_Delete(cfg);
}

/* ---------------------------------------------------------------------------
 * test_decrypt_on_merged_config
 *
 * After a reload the runtime config returned by config_manager_get() must
 * expose the decrypted plaintext, not the raw "$enc:v1:" token.
 * ------------------------------------------------------------------------- */
TEST_CASE("test_decrypt_on_merged_config", "[config_manager]")
{
    setup_crypto_env();

    TEST_ASSERT_EQUAL(ESP_OK,
        config_manager_set_user("{\"api_key\":\"$encrypt:secret-api-key-99\"}"));
    TEST_ASSERT_EQUAL(ESP_OK, config_manager_reload());

    cJSON *cfg = config_manager_get();
    TEST_ASSERT_NOT_NULL(cfg);
    cJSON *field = find_string_field(cfg, "api_key");
    TEST_ASSERT_NOT_NULL(field);
    TEST_ASSERT_TRUE(cJSON_IsString(field));
    /* Must be the original plaintext — not an "$enc:" token */
    TEST_ASSERT_FALSE(
        strncmp(field->valuestring,
                CRYPTO_STORE_ENC_V1_PREFIX,
                CRYPTO_STORE_ENC_V1_PREFIX_LEN) == 0);
    TEST_ASSERT_EQUAL_STRING("secret-api-key-99", field->valuestring);
    cJSON_Delete(cfg);
}

/* ---------------------------------------------------------------------------
 * test_plaintext_passthrough
 *
 * Values that do not carry the "$encrypt:" prefix must be stored and returned
 * unchanged (backward compatibility with existing plaintext configs).
 * ------------------------------------------------------------------------- */
TEST_CASE("test_plaintext_passthrough", "[config_manager]")
{
    setup_crypto_env();

    TEST_ASSERT_EQUAL(ESP_OK,
        config_manager_set_user("{\"plain_field\":\"just-a-plain-value\"}"));
    TEST_ASSERT_EQUAL(ESP_OK, config_manager_reload());

    /* Display JSON must keep the original string verbatim */
    cJSON *display = config_manager_get_display_json();
    TEST_ASSERT_NOT_NULL(display);
    cJSON *field_display = find_string_field(display, "plain_field");
    TEST_ASSERT_NOT_NULL(field_display);
    TEST_ASSERT_TRUE(cJSON_IsString(field_display));
    TEST_ASSERT_EQUAL_STRING("just-a-plain-value", field_display->valuestring);
    cJSON_Delete(display);

    /* Runtime config must also carry the original string */
    cJSON *cfg = config_manager_get();
    TEST_ASSERT_NOT_NULL(cfg);
    cJSON *field_runtime = find_string_field(cfg, "plain_field");
    TEST_ASSERT_NOT_NULL(field_runtime);
    TEST_ASSERT_TRUE(cJSON_IsString(field_runtime));
    TEST_ASSERT_EQUAL_STRING("just-a-plain-value", field_runtime->valuestring);
    cJSON_Delete(cfg);
}

/* ---------------------------------------------------------------------------
 * test_nested_encrypted_fields
 *
 * Encryption must work for deeply nested values, e.g.:
 *   {"pipelines":[{"egress":[{"config":{"auth_header":"$encrypt:Bearer xyz"}}]}]}
 * ------------------------------------------------------------------------- */
TEST_CASE("test_nested_encrypted_fields", "[config_manager]")
{
    setup_crypto_env();

    const char *deep =
        "{\"pipelines\":["
          "{\"egress\":["
            "{\"config\":{"
              "\"auth_header\":\"$encrypt:Bearer xyz\""
            "}}"
          "]}"
        "]}";
    TEST_ASSERT_EQUAL(ESP_OK, config_manager_set_user(deep));
    TEST_ASSERT_EQUAL(ESP_OK, config_manager_reload());

    /* Display JSON: nested auth_header must be encrypted */
    cJSON *display = config_manager_get_display_json();
    TEST_ASSERT_NOT_NULL(display);
    cJSON *auth_display = find_string_field(display, "auth_header");
    TEST_ASSERT_NOT_NULL(auth_display);
    TEST_ASSERT_TRUE(cJSON_IsString(auth_display));
    TEST_ASSERT_TRUE(crypto_store_is_encrypted(auth_display->valuestring));
    cJSON_Delete(display);

    /* Runtime config: nested auth_header must be decrypted */
    cJSON *cfg = config_manager_get();
    TEST_ASSERT_NOT_NULL(cfg);
    cJSON *auth_runtime = find_string_field(cfg, "auth_header");
    TEST_ASSERT_NOT_NULL(auth_runtime);
    TEST_ASSERT_TRUE(cJSON_IsString(auth_runtime));
    TEST_ASSERT_EQUAL_STRING("Bearer xyz", auth_runtime->valuestring);
    cJSON_Delete(cfg);
}

/* ---------------------------------------------------------------------------
 * test_display_json_shows_encrypted
 *
 * config_manager_get_display_json() must return "$enc:v1:" tokens rather than
 * decrypted plaintext, making it safe to send over the serial console.
 * ------------------------------------------------------------------------- */
TEST_CASE("test_display_json_shows_encrypted", "[config_manager]")
{
    setup_crypto_env();

    TEST_ASSERT_EQUAL(ESP_OK,
        config_manager_set_user("{\"password\":\"$encrypt:hunter2\"}"));
    TEST_ASSERT_EQUAL(ESP_OK, config_manager_reload());

    cJSON *display = config_manager_get_display_json();
    TEST_ASSERT_NOT_NULL(display);
    cJSON *pw = find_string_field(display, "password");
    TEST_ASSERT_NOT_NULL(pw);
    TEST_ASSERT_TRUE(cJSON_IsString(pw));

    /* Must start with an encrypted token prefix */
    TEST_ASSERT_TRUE(crypto_store_is_encrypted(pw->valuestring));

    /* Must NOT contain the original plaintext anywhere in the token */
    TEST_ASSERT_NULL(strstr(pw->valuestring, "hunter2"));

    cJSON_Delete(display);
}

/* ---------------------------------------------------------------------------
 * test_mixed_encrypted_and_plain
 *
 * A config object containing both "$encrypt:" values and ordinary plaintext
 * values must:
 *  - encrypt only the prefixed fields in the display JSON / NVS,
 *  - leave the plaintext fields untouched,
 *  - decrypt the encrypted fields in the runtime config.
 * ------------------------------------------------------------------------- */
TEST_CASE("test_mixed_encrypted_and_plain", "[config_manager]")
{
    setup_crypto_env();

    const char *mixed =
        "{"
          "\"custom_broker\":\"mqtt://example.com\","
          "\"port\":1883,"
          "\"custom_user\":\"mqtt_user\","
          "\"password\":\"$encrypt:mqtt_pass_secret\""
        "}";
    TEST_ASSERT_EQUAL(ESP_OK, config_manager_set_user(mixed));
    TEST_ASSERT_EQUAL(ESP_OK, config_manager_reload());

    /* --- Display JSON checks --- */
    cJSON *display = config_manager_get_display_json();
    TEST_ASSERT_NOT_NULL(display);

    /* Plain string field must be unchanged */
    cJSON *broker_d = find_string_field(display, "custom_broker");
    TEST_ASSERT_NOT_NULL(broker_d);
    TEST_ASSERT_TRUE(cJSON_IsString(broker_d));
    TEST_ASSERT_EQUAL_STRING("mqtt://example.com", broker_d->valuestring);

    cJSON *user_d = find_string_field(display, "custom_user");
    TEST_ASSERT_NOT_NULL(user_d);
    TEST_ASSERT_TRUE(cJSON_IsString(user_d));
    TEST_ASSERT_EQUAL_STRING("mqtt_user", user_d->valuestring);

    /* Encrypted field must carry an encrypted token */
    cJSON *pw_d = find_string_field(display, "password");
    TEST_ASSERT_NOT_NULL(pw_d);
    TEST_ASSERT_TRUE(cJSON_IsString(pw_d));
    TEST_ASSERT_TRUE(crypto_store_is_encrypted(pw_d->valuestring));

    cJSON_Delete(display);

    /* --- Runtime config checks --- */
    cJSON *cfg = config_manager_get();
    TEST_ASSERT_NOT_NULL(cfg);

    /* Plain fields unchanged */
    cJSON *broker_r = find_string_field(cfg, "custom_broker");
    TEST_ASSERT_NOT_NULL(broker_r);
    TEST_ASSERT_TRUE(cJSON_IsString(broker_r));
    TEST_ASSERT_EQUAL_STRING("mqtt://example.com", broker_r->valuestring);

    cJSON *user_r = find_string_field(cfg, "custom_user");
    TEST_ASSERT_NOT_NULL(user_r);
    TEST_ASSERT_TRUE(cJSON_IsString(user_r));
    TEST_ASSERT_EQUAL_STRING("mqtt_user", user_r->valuestring);

    /* Encrypted field must be decrypted to original plaintext */
    cJSON *pw_r = find_string_field(cfg, "password");
    TEST_ASSERT_NOT_NULL(pw_r);
    TEST_ASSERT_TRUE(cJSON_IsString(pw_r));
    TEST_ASSERT_EQUAL_STRING("mqtt_pass_secret", pw_r->valuestring);
    cJSON_Delete(cfg);
}
