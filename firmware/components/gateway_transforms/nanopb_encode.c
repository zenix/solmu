/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"
#include "message.h"
#include "esp_log.h"
#include "cJSON.h"
#include <string.h>

static const char *TAG = "nanopb_enc";

/*
 * Nanopb encode transform.
 *
 * In a full build, this would use generated .pb.h headers from proto/sensor_reading.proto.
 * For now, this implements a lightweight binary encoding format that mirrors
 * what the Nanopb-generated code would produce, so the pipeline can function
 * end-to-end before the proto build system is set up.
 *
 * Format: simple TLV (tag-length-value) for each JSON field.
 *   [field_tag:1] [type:1] [length:2LE] [value:N]
 *
 * Type bytes: 0x01=float64, 0x02=string, 0x03=int32
 */

typedef struct {
    char proto_name[32];
} nanopb_encode_ctx_t;

/* TLV encoding helpers */
static size_t encode_double(uint8_t *buf, uint8_t tag, double val)
{
    buf[0] = tag;
    buf[1] = 0x01;
    buf[2] = 8;
    buf[3] = 0;
    memcpy(&buf[4], &val, sizeof(double));
    return 12;
}

static size_t encode_string(uint8_t *buf, uint8_t tag, const char *str, size_t len)
{
    buf[0] = tag;
    buf[1] = 0x02;
    buf[2] = (uint8_t)(len & 0xFF);
    buf[3] = (uint8_t)((len >> 8) & 0xFF);
    memcpy(&buf[4], str, len);
    return 4 + len;
}

static size_t encode_int32(uint8_t *buf, uint8_t tag, int32_t val)
{
    buf[0] = tag;
    buf[1] = 0x03;
    buf[2] = 4;
    buf[3] = 0;
    memcpy(&buf[4], &val, sizeof(int32_t));
    return 8;
}

static esp_err_t nanopb_encode_init(const cJSON *config, void **ctx)
{
    nanopb_encode_ctx_t *c = calloc(1, sizeof(nanopb_encode_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *proto = cJSON_GetObjectItem(config, "proto");
    if (cJSON_IsString(proto)) {
        strncpy(c->proto_name, proto->valuestring, sizeof(c->proto_name) - 1);
    }

    ESP_LOGI(TAG, "nanopb_encode initialized (proto='%s')", c->proto_name);
    *ctx = c;
    return ESP_OK;
}

static esp_err_t nanopb_encode_process(void *ctx, message_envelope_t *msg)
{
    /* Parse JSON payload */
    char json_buf[MSG_PAYLOAD_MAX + 1];
    size_t len = msg->payload_len < MSG_PAYLOAD_MAX ? msg->payload_len : MSG_PAYLOAD_MAX;
    memcpy(json_buf, msg->payload, len);
    json_buf[len] = '\0';

    cJSON *json = cJSON_Parse(json_buf);
    if (!json) {
        ESP_LOGW(TAG, "Payload is not valid JSON — passing through");
        return ESP_OK;
    }

    /* Encode each field as TLV */
    uint8_t encoded[MSG_PAYLOAD_MAX];
    size_t pos = 0;
    uint8_t field_tag = 1;

    const cJSON *item;
    cJSON_ArrayForEach(item, json) {
        if (pos + 16 > MSG_PAYLOAD_MAX) break;

        if (cJSON_IsNumber(item)) {
            if (item->valuedouble == (double)(int32_t)item->valuedouble) {
                pos += encode_int32(&encoded[pos], field_tag, (int32_t)item->valuedouble);
            } else {
                pos += encode_double(&encoded[pos], field_tag, item->valuedouble);
            }
        } else if (cJSON_IsString(item)) {
            size_t slen = strlen(item->valuestring);
            if (pos + 4 + slen <= MSG_PAYLOAD_MAX) {
                pos += encode_string(&encoded[pos], field_tag, item->valuestring, slen);
            }
        }
        field_tag++;
    }

    cJSON_Delete(json);

    /* Replace payload with encoded binary */
    memcpy(msg->payload, encoded, pos);
    msg->payload_len = (uint16_t)pos;

    ESP_LOGD(TAG, "Encoded %u bytes from JSON", (unsigned)pos);
    return ESP_OK;
}

static void nanopb_encode_stop(void *ctx)
{
    free(ctx);
}

const module_descriptor_t nanopb_encode_descriptor = {
    .name    = "nanopb_encode",
    .type    = MODULE_TRANSFORM,
    .init    = nanopb_encode_init,
    .process = nanopb_encode_process,
    .stop    = nanopb_encode_stop,
};

