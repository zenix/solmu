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

static const char *TAG = "nanopb_dec";

/*
 * Nanopb decode: TLV binary -> JSON.
 * Reverses the encoding from nanopb_encode.c.
 *
 * TLV format: [tag:1] [type:1] [length:2LE] [value:N]
 *   type 0x01 = float64, 0x02 = string, 0x03 = int32
 *
 * The maximum string length is capped to MSG_PAYLOAD_MAX to prevent
 * a crafted TLV from triggering an unbounded heap allocation.
 */

#define NANOPB_STRING_MAX  MSG_PAYLOAD_MAX

static esp_err_t nanopb_decode_init(const cJSON *config, void **ctx)
{
    (void)config;
    *ctx = NULL;
    ESP_LOGI(TAG, "nanopb_decode initialized");
    return ESP_OK;
}

static esp_err_t nanopb_decode_process(void *ctx, message_envelope_t *msg)
{
    (void)ctx;

    const uint8_t *data = msg->payload;
    size_t len = msg->payload_len;
    size_t pos = 0;

    cJSON *root = cJSON_CreateObject();
    if (!root) return ESP_ERR_NO_MEM;

    int field_num = 0;
    while (pos + 4 <= len) {
        uint8_t tag  = data[pos];
        uint8_t type = data[pos + 1];
        uint16_t vlen = (uint16_t)(data[pos + 2] | (data[pos + 3] << 8));
        pos += 4;

        if (pos + vlen > len) break;

        char key[16];
        snprintf(key, sizeof(key), "field_%d", tag);

        switch (type) {
            case 0x01: { /* float64 */
                if (vlen == 8) {
                    double v;
                    memcpy(&v, &data[pos], 8);
                    cJSON_AddNumberToObject(root, key, v);
                }
                break;
            }
            case 0x02: { /* string */
                if (vlen > NANOPB_STRING_MAX) break; /* reject oversized strings */
                char *str = malloc(vlen + 1);
                if (str) {
                    memcpy(str, &data[pos], vlen);
                    str[vlen] = '\0';
                    cJSON_AddStringToObject(root, key, str);
                    free(str);
                }
                break;
            }
            case 0x03: { /* int32 */
                if (vlen == 4) {
                    int32_t v;
                    memcpy(&v, &data[pos], 4);
                    cJSON_AddNumberToObject(root, key, v);
                }
                break;
            }
        }

        pos += vlen;
        field_num++;
    }

    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (json_str) {
        size_t json_len = strlen(json_str);
        if (json_len > MSG_PAYLOAD_MAX) json_len = MSG_PAYLOAD_MAX;
        memcpy(msg->payload, json_str, json_len);
        msg->payload_len = (uint16_t)json_len;
        cJSON_free(json_str);
    }

    return ESP_OK;
}

const module_descriptor_t nanopb_decode_descriptor = {
    .name    = "nanopb_decode",
    .type    = MODULE_TRANSFORM,
    .init    = nanopb_decode_init,
    .process = nanopb_decode_process,
};

