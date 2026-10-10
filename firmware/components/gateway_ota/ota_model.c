/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ota_model.h"
#include "config_manager.h"
#include "pipeline_router.h"
#include "security_mgr.h"
#include "esp_log.h"
#include "esp_random.h"
#include "mqtt_client.h"
#include "esp_partition.h"
#include "nvs.h"
#include "cJSON.h"
#include "mbedtls/base64.h"
#include "mbedtls/sha256.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

static const char *TAG = "ota_model";

/* NVS monotonic version counter */
#define OTA_VER_NVS_NAMESPACE  "ota_ver"
#define OTA_VER_MODEL_KEY      "model"

#define TFLITE_PARTITION_LABEL  "tflite_model"
#define TOPIC_CHUNK             "model/chunk"
#define TOPIC_ACK               "model/ack"
#define ACK_BUF_SIZE            192

/* ---- Session state -------------------------------------------------------- */

typedef struct {
    char                   session_id[40];
    int                    total_chunks;
    size_t                 total_size;
    size_t                 written_bytes;
    bool                   active;
    uint32_t               version;
    mbedtls_sha256_context sha256_ctx;
    const esp_partition_t *partition;
    char                   expected_sha256_hex[65]; /* populated from last chunk */
    uint8_t               *staging_buf;  /* RAM staging buffer — verified before flash erase */
    size_t                 staging_cap;
} model_session_t;

static esp_mqtt_client_handle_t s_client   = NULL;
static model_session_t          s_sess     = { 0 };

/* MQTT large-message reassembly (multi-event) */
static uint8_t *s_reassembly_buf = NULL;
static size_t   s_reassembly_off = 0;

/* ---- Helpers -------------------------------------------------------------- */

static void publish_ack(const char *json_str)
{
    if (s_client) {
        esp_mqtt_client_publish(s_client, TOPIC_ACK, json_str, 0, 1, 0);
    }
}

static void session_abort(const char *detail)
{
    if (!s_sess.active) return;
    ESP_LOGE(TAG, "Model OTA aborted: %s", detail);

    char ack[ACK_BUF_SIZE];
    snprintf(ack, sizeof(ack),
             "{\"session_id\":\"%s\",\"status\":\"error\",\"detail\":\"%s\"}",
             s_sess.session_id, detail);
    publish_ack(ack);

    mbedtls_sha256_free(&s_sess.sha256_ctx);
    free(s_sess.staging_buf);
    memset(&s_sess, 0, sizeof(s_sess));
}

/* Hex string to bytes */
static int hex_to_bytes(const char *hex, uint8_t *out, size_t out_len)
{
    size_t hex_len = strlen(hex);
    if (hex_len / 2 > out_len) return -1;

    for (size_t i = 0; i < hex_len / 2; i++) {
        unsigned int byte;
        if (sscanf(&hex[i * 2], "%2x", &byte) != 1) return -1;
        out[i] = (uint8_t)byte;
    }
    return (int)(hex_len / 2);
}

/* Returns true if the 64-char hex string matches the 32-byte SHA-256 hash */
static bool sha256_hex_matches(const char *hex, const uint8_t *hash)
{
    if (strlen(hex) != 64) return false;
    for (int i = 0; i < 32; i++) {
        unsigned int b;
        if (sscanf(&hex[i * 2], "%2x", &b) != 1) return false;
        if ((uint8_t)b != hash[i]) return false;
    }
    return true;
}

static uint32_t read_stored_model_version(void)
{
    nvs_handle_t h;
    uint32_t ver = 0;
    if (nvs_open(OTA_VER_NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u32(h, OTA_VER_MODEL_KEY, &ver);
        nvs_close(h);
    }
    return ver;
}

static void write_stored_model_version(uint32_t ver)
{
    nvs_handle_t h;
    if (nvs_open(OTA_VER_NVS_NAMESPACE, NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_set_u32(h, OTA_VER_MODEL_KEY, ver) == ESP_OK) {
            nvs_commit(h);
        } else {
            ESP_LOGW(TAG, "Failed to write model version to NVS");
        }
        nvs_close(h);
    } else {
        ESP_LOGW(TAG, "Failed to open NVS for model version write");
    }
}

/* ---- Core chunk handler --------------------------------------------------- */

static void handle_model_chunk(const char *data, int data_len)
{
    char *buf = malloc((size_t)data_len + 1);
    if (!buf) {
        session_abort("oom_json");
        return;
    }
    memcpy(buf, data, (size_t)data_len);
    buf[data_len] = '\0';

    cJSON *root = cJSON_Parse(buf);
    free(buf);

    if (!root) {
        ESP_LOGE(TAG, "Invalid JSON in model chunk");
        return;
    }

    const cJSON *j_session = cJSON_GetObjectItem(root, "session_id");
    const cJSON *j_cidx    = cJSON_GetObjectItem(root, "chunk_index");
    const cJSON *j_total   = cJSON_GetObjectItem(root, "total_chunks");
    const cJSON *j_size    = cJSON_GetObjectItem(root, "total_size");
    const cJSON *j_data    = cJSON_GetObjectItem(root, "data_b64");
    const cJSON *j_sha256  = cJSON_GetObjectItem(root, "sha256"); /* last chunk only */
    const cJSON *j_hmac    = cJSON_GetObjectItem(root, "hmac");   /* last chunk only */
    const cJSON *j_version = cJSON_GetObjectItem(root, "version");

    if (!cJSON_IsString(j_session) || !cJSON_IsNumber(j_cidx) ||
        !cJSON_IsNumber(j_total)   || !cJSON_IsNumber(j_size) ||
        !cJSON_IsString(j_data)) {
        ESP_LOGE(TAG, "Missing required fields in model chunk");
        cJSON_Delete(root);
        return;
    }

    /* Validate numeric ranges before cast */
    if (j_cidx->valuedouble < 0 || j_cidx->valuedouble > INT_MAX ||
        j_total->valuedouble < 1 || j_total->valuedouble > INT_MAX ||
        j_size->valuedouble  < 1 || j_size->valuedouble  > (double)UINT32_MAX) {
        ESP_LOGE(TAG, "Invalid numeric field in model chunk");
        cJSON_Delete(root);
        return;
    }
    int    chunk_index  = (int)j_cidx->valuedouble;
    int    total_chunks = (int)j_total->valuedouble;
    size_t total_size   = (size_t)j_size->valuedouble;

    /* ---- New session (chunk_index == 0) ---- */
    if (chunk_index == 0) {
        /* Require security hardware for authenticated model OTA */
        if (!security_mgr_is_available()) {
            ESP_LOGE(TAG, "Security HW unavailable — rejecting model OTA");
            char ack[ACK_BUF_SIZE];
            snprintf(ack, sizeof(ack),
                     "{\"session_id\":\"%s\",\"status\":\"no_security_hw\"}",
                     j_session->valuestring);
            publish_ack(ack);
            cJSON_Delete(root);
            return;
        }

        /* Require version field (monotonic replay protection) */
        if (!cJSON_IsNumber(j_version)) {
            ESP_LOGE(TAG, "Missing version field — rejecting model OTA");
            char ack[ACK_BUF_SIZE];
            snprintf(ack, sizeof(ack),
                     "{\"session_id\":\"%s\",\"status\":\"version_required\"}",
                     j_session->valuestring);
            publish_ack(ack);
            cJSON_Delete(root);
            return;
        }

        uint32_t incoming_ver = (uint32_t)j_version->valuedouble;
        uint32_t stored_ver = read_stored_model_version();
        if (incoming_ver <= stored_ver) {
            ESP_LOGW(TAG, "Model version %lu rejected (stored %lu)",
                     (unsigned long)incoming_ver, (unsigned long)stored_ver);
            char ack[ACK_BUF_SIZE];
            snprintf(ack, sizeof(ack),
                     "{\"session_id\":\"%s\",\"status\":\"version_rejected\",\"stored_version\":%lu}",
                     j_session->valuestring, (unsigned long)stored_ver);
            publish_ack(ack);
            cJSON_Delete(root);
            return;
        }

        /* Find and validate partition */
        const esp_partition_t *part = esp_partition_find_first(
            ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, TFLITE_PARTITION_LABEL);

        if (!part) {
            ESP_LOGE(TAG, "Partition '%s' not found", TFLITE_PARTITION_LABEL);
            cJSON_Delete(root);
            return;
        }

        if (total_size == 0 || total_size > part->size) {
            ESP_LOGE(TAG, "Model size %u invalid for partition size %u",
                     (unsigned)total_size, (unsigned)part->size);
            cJSON_Delete(root);
            return;
        }

        /* Allocate staging buffer — model is collected in RAM and only
         * written to flash after SHA-256 + HMAC verification passes.
         * This prevents an attacker from erasing a valid model before
         * authentication completes. */
        uint8_t *staging = malloc(total_size);
        if (!staging) {
            ESP_LOGE(TAG, "Failed to allocate staging buffer (%u bytes)",
                     (unsigned)total_size);
            char ack[ACK_BUF_SIZE];
            snprintf(ack, sizeof(ack),
                     "{\"session_id\":\"%s\",\"status\":\"oom_staging\"}",
                     j_session->valuestring);
            publish_ack(ack);
            cJSON_Delete(root);
            return;
        }

        if (s_sess.active) {
            ESP_LOGW(TAG, "Replacing in-progress session '%s'", s_sess.session_id);
            mbedtls_sha256_free(&s_sess.sha256_ctx);
            free(s_sess.staging_buf);
            memset(&s_sess, 0, sizeof(s_sess));
        }

        /* Initialise session */
        strlcpy(s_sess.session_id, j_session->valuestring, sizeof(s_sess.session_id));
        s_sess.total_chunks   = total_chunks;
        s_sess.total_size     = total_size;
        s_sess.written_bytes  = 0;
        s_sess.version        = incoming_ver;
        s_sess.partition      = part;
        s_sess.staging_buf    = staging;
        s_sess.staging_cap    = total_size;
        s_sess.active         = true;
        mbedtls_sha256_init(&s_sess.sha256_ctx);
        mbedtls_sha256_starts(&s_sess.sha256_ctx, 0 /* SHA-256 */);

        ESP_LOGI(TAG, "Model OTA session '%s': %d chunks, %u bytes total",
                 s_sess.session_id, total_chunks, (unsigned)total_size);

    } else {
        /* Validate ongoing session */
        if (!s_sess.active) {
            ESP_LOGW(TAG, "Chunk %d for inactive session — ignoring", chunk_index);
            cJSON_Delete(root);
            return;
        }
        if (strncmp(s_sess.session_id, j_session->valuestring, sizeof(s_sess.session_id)) != 0) {
            ESP_LOGW(TAG, "Chunk session_id mismatch — ignoring");
            cJSON_Delete(root);
            return;
        }
        /* Defense-in-depth: if version present on non-zero chunk, must match session */
        if (cJSON_IsNumber(j_version) &&
            (uint32_t)j_version->valuedouble != s_sess.version) {
            ESP_LOGW(TAG, "Chunk version mismatch (got %lu, session %lu) — ignoring",
                     (unsigned long)(uint32_t)j_version->valuedouble,
                     (unsigned long)s_sess.version);
            cJSON_Delete(root);
            return;
        }
    }

    /* Store sha256 hint from last chunk before decoding */
    if (cJSON_IsString(j_sha256)) {
        strlcpy(s_sess.expected_sha256_hex, j_sha256->valuestring,
                sizeof(s_sess.expected_sha256_hex));
    }

    /* ---- Base64-decode the chunk data ---- */
    const char *b64    = j_data->valuestring;
    size_t      b64_len = strlen(b64);
    size_t      max_dec = (b64_len / 4 + 1) * 3;
    uint8_t    *decoded = malloc(max_dec);

    if (!decoded) {
        session_abort("oom_decode");
        cJSON_Delete(root);
        return;
    }

    size_t decoded_len = 0;
    if (mbedtls_base64_decode(decoded, max_dec, &decoded_len,
                              (const unsigned char *)b64, b64_len) != 0) {
        free(decoded);
        session_abort("base64_decode_failed");
        cJSON_Delete(root);
        return;
    }

    /* Sanity: don't write past the staging buffer */
    if (s_sess.written_bytes + decoded_len > s_sess.staging_cap) {
        free(decoded);
        session_abort("overflow");
        cJSON_Delete(root);
        return;
    }

    /* ---- Accumulate SHA-256 over decoded bytes ---- */
    mbedtls_sha256_update(&s_sess.sha256_ctx, decoded, decoded_len);

    /* ---- Copy to staging buffer (flash write deferred until auth passes) ---- */
    memcpy(s_sess.staging_buf + s_sess.written_bytes, decoded, decoded_len);
    free(decoded);

    s_sess.written_bytes += decoded_len;

    /* ---- Per-chunk progress ack ---- */
    char ack[ACK_BUF_SIZE];
    snprintf(ack, sizeof(ack),
             "{\"session_id\":\"%s\",\"chunk_index\":%d,\"status\":\"chunk_ok\"}",
             s_sess.session_id, chunk_index);
    publish_ack(ack);

    ESP_LOGD(TAG, "Chunk %d/%d written (%u bytes, offset %u)",
             chunk_index + 1, s_sess.total_chunks,
             (unsigned)decoded_len, (unsigned)(s_sess.written_bytes - decoded_len));

    /* ---- Last chunk: verify SHA-256 + HMAC and reload pipeline ---- */
    if (chunk_index == s_sess.total_chunks - 1) {
        uint8_t computed_hash[32];
        mbedtls_sha256_finish(&s_sess.sha256_ctx, computed_hash);
        mbedtls_sha256_free(&s_sess.sha256_ctx);

        /* Require SHA-256 field */
        if (s_sess.expected_sha256_hex[0] == '\0') {
            ESP_LOGE(TAG, "Missing sha256 field — rejecting model");
            snprintf(ack, sizeof(ack),
                     "{\"session_id\":\"%s\",\"status\":\"sha256_required\"}",
                     s_sess.session_id);
            publish_ack(ack);
            free(s_sess.staging_buf);
            memset(&s_sess, 0, sizeof(s_sess));
            cJSON_Delete(root);
            return;
        }

        /* Verify SHA-256 match */
        if (!sha256_hex_matches(s_sess.expected_sha256_hex, computed_hash)) {
            ESP_LOGE(TAG, "SHA-256 mismatch — rejecting model");
            snprintf(ack, sizeof(ack),
                     "{\"session_id\":\"%s\",\"status\":\"sha256_failed\"}",
                     s_sess.session_id);
            publish_ack(ack);
            free(s_sess.staging_buf);
            memset(&s_sess, 0, sizeof(s_sess));
            cJSON_Delete(root);
            return;
        }

        /* Require HMAC field */
        if (!cJSON_IsString(j_hmac)) {
            ESP_LOGE(TAG, "Missing HMAC in last chunk — rejecting model");
            snprintf(ack, sizeof(ack),
                     "{\"session_id\":\"%s\",\"status\":\"hmac_required\"}",
                     s_sess.session_id);
            publish_ack(ack);
            free(s_sess.staging_buf);
            memset(&s_sess, 0, sizeof(s_sess));
            cJSON_Delete(root);
            return;
        }

        /* Verify HMAC-SHA256 over the computed SHA-256 digest */
        uint8_t expected_hmac[32];
        int hmac_len = hex_to_bytes(j_hmac->valuestring, expected_hmac, 32);
        if (hmac_len != 32) {
            ESP_LOGE(TAG, "Invalid HMAC length in model chunk");
            snprintf(ack, sizeof(ack),
                     "{\"session_id\":\"%s\",\"status\":\"hmac_failed\"}",
                     s_sess.session_id);
            publish_ack(ack);
            free(s_sess.staging_buf);
            memset(&s_sess, 0, sizeof(s_sess));
            cJSON_Delete(root);
            return;
        }

        esp_err_t hmac_err = security_mgr_hmac_verify(
            ATECC_SLOT_CONFIG_HMAC,
            computed_hash, 32,
            expected_hmac);

        if (hmac_err != ESP_OK) {
            ESP_LOGE(TAG, "Model HMAC verification failed — rejecting");
            snprintf(ack, sizeof(ack),
                     "{\"session_id\":\"%s\",\"status\":\"hmac_failed\"}",
                     s_sess.session_id);
            publish_ack(ack);
            free(s_sess.staging_buf);
            memset(&s_sess, 0, sizeof(s_sess));
            cJSON_Delete(root);
            return;
        }

        /* ---- Auth passed — now stop pipeline, erase, and write to flash ---- */
        ESP_LOGI(TAG, "Model SHA-256 + HMAC verified — writing to flash");
        pipeline_router_stop();

        esp_err_t err = esp_partition_erase_range(s_sess.partition, 0,
                                                   s_sess.partition->size);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Partition erase failed: %s", esp_err_to_name(err));
            free(s_sess.staging_buf);
            memset(&s_sess, 0, sizeof(s_sess));
            cJSON *cfg = config_manager_get();
            if (cfg) {
                pipeline_router_reload(cfg);
                pipeline_router_start();
                cJSON_Delete(cfg);
            }
            cJSON_Delete(root);
            return;
        }

        /* Write verified data to flash (pad to 4-byte alignment) */
        size_t write_len = s_sess.written_bytes;
        if (write_len % 4 != 0) {
            size_t pad = 4 - (write_len % 4);
            if (write_len + pad <= s_sess.staging_cap) {
                memset(s_sess.staging_buf + write_len, 0xFF, pad);
                write_len += pad;
            }
        }

        err = esp_partition_write(s_sess.partition, 0,
                                   s_sess.staging_buf, write_len);
        free(s_sess.staging_buf);
        s_sess.staging_buf = NULL;

        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Partition write failed: %s", esp_err_to_name(err));
            memset(&s_sess, 0, sizeof(s_sess));
            cJSON *cfg = config_manager_get();
            if (cfg) {
                pipeline_router_reload(cfg);
                pipeline_router_start();
                cJSON_Delete(cfg);
            }
            cJSON_Delete(root);
            return;
        }

        /* Persist new version counter to NVS (non-fatal if write fails) */
        write_stored_model_version(s_sess.version);

        ESP_LOGI(TAG, "Model OTA v%lu complete: %u bytes written, SHA-256 + HMAC OK",
                 (unsigned long)s_sess.version, (unsigned)s_sess.written_bytes);

        /* Reload pipeline — tinyml_init() will mmap the new model */
        cJSON *cfg = config_manager_get();
        if (cfg) {
            pipeline_router_reload(cfg);
            pipeline_router_start();
            cJSON_Delete(cfg);
        }

        snprintf(ack, sizeof(ack),
                 "{\"session_id\":\"%s\",\"status\":\"ok\",\"version\":%lu,\"bytes_written\":%u}",
                 s_sess.session_id, (unsigned long)s_sess.version,
                 (unsigned)s_sess.written_bytes);
        publish_ack(ack);

        memset(&s_sess, 0, sizeof(s_sess));
    }

    cJSON_Delete(root);
}

/* ---- MQTT event handler --------------------------------------------------- */

static void mqtt_event_handler(void *arg, esp_event_base_t base,
                               int32_t event_id, void *event_data)
{
    esp_mqtt_event_handle_t event = event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            ESP_LOGI(TAG, "Model OTA MQTT connected — subscribing to %s", TOPIC_CHUNK);
            esp_mqtt_client_subscribe(s_client, TOPIC_CHUNK, 1);
            break;

        case MQTT_EVENT_DATA: {
            /* Continuation fragments (current_data_offset > 0) have topic_len == 0
             * because ESP-IDF MQTT only delivers the topic with the first fragment.
             * Only check the topic on the first fragment; for continuations, check
             * that a reassembly is already in progress. */
            if (event->current_data_offset == 0) {
                if (event->topic_len == 0) break;
                if ((size_t)event->topic_len != strlen(TOPIC_CHUNK) ||
                    memcmp(event->topic, TOPIC_CHUNK, event->topic_len) != 0) break;
            } else if (!s_reassembly_buf) {
                /* Continuation fragment but no active reassembly — ignore */
                break;
            }

            /* Multi-event reassembly: MQTT broker may fragment large payloads */
            if (event->current_data_offset == 0) {
                /* First (or only) fragment — allocate reassembly buffer */
                free(s_reassembly_buf);
                s_reassembly_buf = malloc((size_t)event->total_data_len + 1);
                s_reassembly_off = 0;
                if (!s_reassembly_buf) {
                    ESP_LOGE(TAG, "OOM for reassembly buffer (%d bytes)", event->total_data_len);
                    session_abort("oom_reassembly");
                    break;
                }
            }

            if (s_reassembly_buf) {
                /* Bounds check: ensure offset + len doesn't exceed allocated buffer */
                if (event->current_data_offset + event->data_len > event->total_data_len) {
                    ESP_LOGE(TAG, "Reassembly overflow: offset=%d len=%d total=%d",
                             event->current_data_offset, event->data_len,
                             event->total_data_len);
                    free(s_reassembly_buf);
                    s_reassembly_buf = NULL;
                    s_reassembly_off = 0;
                    session_abort("reassembly_overflow");
                    break;
                }
                memcpy(s_reassembly_buf + event->current_data_offset,
                       event->data, (size_t)event->data_len);
                s_reassembly_off += (size_t)event->data_len;

                if (s_reassembly_off >= (size_t)event->total_data_len) {
                    s_reassembly_buf[event->total_data_len] = '\0';
                    handle_model_chunk((char *)s_reassembly_buf,
                                       (int)event->total_data_len);
                    free(s_reassembly_buf);
                    s_reassembly_buf = NULL;
                    s_reassembly_off = 0;
                }
            }
            break;
        }

        case MQTT_EVENT_DISCONNECTED:
            ESP_LOGW(TAG, "Model OTA MQTT disconnected");
            if (s_sess.active) {
                session_abort("mqtt_disconnected");
            }
            break;

        default:
            break;
    }
}

/* ---- Public API ----------------------------------------------------------- */

esp_err_t ota_model_init(const char *broker_uri)
{
    if (!broker_uri) return ESP_ERR_INVALID_ARG;

    char client_id[32];
    snprintf(client_id, sizeof(client_id), "gw_ota_mdl_%08lx", (unsigned long)esp_random());

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri      = broker_uri,
        .credentials.client_id   = client_id,
    };

    s_client = esp_mqtt_client_init(&mqtt_cfg);
    if (!s_client) return ESP_FAIL;

    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID,
                                   mqtt_event_handler, NULL);

    return esp_mqtt_client_start(s_client);
}

void ota_model_stop(void)
{
    if (s_sess.active) {
        session_abort("stopped");
    }
    free(s_reassembly_buf);
    s_reassembly_buf = NULL;

    if (s_client) {
        esp_mqtt_client_stop(s_client);
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
    }
}
