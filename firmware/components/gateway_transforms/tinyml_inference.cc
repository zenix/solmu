/*
 * TinyML inference transform: run TensorFlow Lite Micro on pipeline message JSON.
 * Model is loaded from a flash partition (memory-mapped); no compiled-in model.
 * Allocates Tensor Arena once in init; logs arena_used_bytes; writes outputs with limited float precision.
 * Optional low_confidence flag when score is below threshold.
 */
#if defined(CONFIG_GATEWAY_TRANSFORMS_TINYML)

#include "module_registry.h"
#include "message.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "cJSON.h"
#include <string.h>
#include <stdio.h>

#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_log.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"
#include "tensorflow/lite/micro/system_setup.h"
#include "tensorflow/lite/core/c/common.h"
#include "tensorflow/lite/schema/schema_generated.h"

static const char *TAG = "tinyml";

#define TINYML_ARENA_SIZE  (10 * 1024)

typedef struct {
    char model_name[32];
    char input_field[32];
    char output_field[32];
    bool output_low_confidence;
    float min_confidence;
    /* Partition mmap: model lives in flash, not RAM */
    esp_partition_mmap_handle_t mmap_handle;
    const void *mapped_model;   /* pointer from esp_partition_mmap */
    /* Persistent TFLM state (allocated once in init) */
    uint8_t *arena;
    tflite::MicroInterpreter *interpreter;
    tflite::MicroMutableOpResolver<8> *resolver;
} tinyml_ctx_t;

extern "C" esp_err_t tinyml_init(const cJSON *config, void **ctx)
{
    tinyml_ctx_t *c = (tinyml_ctx_t *)calloc(1, sizeof(tinyml_ctx_t));
    if (!c) return ESP_ERR_NO_MEM;

    const cJSON *j;
    j = cJSON_GetObjectItem(config, "model");
    if (cJSON_IsString(j)) strncpy(c->model_name, j->valuestring, sizeof(c->model_name) - 1);
    if (c->model_name[0] == '\0') {
        ESP_LOGE(TAG, "tinyml_inference: config 'model' (partition label) required");
        free(c);
        return ESP_ERR_NOT_FOUND;
    }

    j = cJSON_GetObjectItem(config, "input_field");
    if (cJSON_IsString(j)) strncpy(c->input_field, j->valuestring, sizeof(c->input_field) - 1);
    if (c->input_field[0] == '\0') strncpy(c->input_field, "samples", sizeof(c->input_field) - 1);

    j = cJSON_GetObjectItem(config, "output_field");
    if (cJSON_IsString(j)) strncpy(c->output_field, j->valuestring, sizeof(c->output_field) - 1);
    if (c->output_field[0] == '\0') strncpy(c->output_field, "anomaly_score", sizeof(c->output_field) - 1);

    j = cJSON_GetObjectItem(config, "output_low_confidence");
    c->output_low_confidence = cJSON_IsBool(j) ? cJSON_IsTrue(j) : false;

    j = cJSON_GetObjectItem(config, "min_confidence");
    c->min_confidence = cJSON_IsNumber(j) ? (float)j->valuedouble : 0.0f;

    /* Resolve model from flash partition by label */
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, c->model_name);
    if (!part || part->size == 0) {
        ESP_LOGE(TAG, "tinyml_inference: partition '%s' not found or empty; flash a .tflite model to that partition", c->model_name);
        free(c);
        return ESP_ERR_NOT_FOUND;
    }

    /* Memory-map partition so model is not copied into RAM */
    const void *mapped = NULL;
    esp_err_t err = esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA,
                                       &mapped, &c->mmap_handle);
    if (err != ESP_OK || !mapped) {
        ESP_LOGE(TAG, "tinyml_inference: mmap partition '%s' failed (%s)", c->model_name, esp_err_to_name(err));
        free(c);
        return (err != ESP_OK) ? err : ESP_FAIL;
    }
    c->mapped_model = mapped;

    c->arena = (uint8_t *)heap_caps_calloc(1, TINYML_ARENA_SIZE, MALLOC_CAP_INTERNAL);
    if (!c->arena) {
        ESP_LOGE(TAG, "tinyml_inference: no memory for tensor arena (%u bytes)", (unsigned)TINYML_ARENA_SIZE);
        esp_partition_munmap(c->mmap_handle);
        free(c);
        return ESP_ERR_NO_MEM;
    }

    tflite::InitializeTarget();
    c->resolver = new tflite::MicroMutableOpResolver<8>();
    c->resolver->AddFullyConnected();
    c->resolver->AddSoftmax();
    c->resolver->AddQuantize();
    c->resolver->AddDequantize();
    c->resolver->AddRelu();
    c->resolver->AddReshape();
    c->resolver->AddMul();
    c->resolver->AddAdd();

    const tflite::Model *model = tflite::GetModel(c->mapped_model);
    if (model->version() != TFLITE_SCHEMA_VERSION) {
        ESP_LOGE(TAG, "tinyml_inference: model schema version mismatch");
        delete c->resolver;
        heap_caps_free(c->arena);
        esp_partition_munmap(c->mmap_handle);
        free(c);
        return ESP_ERR_INVALID_ARG;
    }

    c->interpreter = new tflite::MicroInterpreter(
        model, *c->resolver, c->arena, TINYML_ARENA_SIZE);

    TfLiteStatus status = c->interpreter->AllocateTensors();
    if (status != kTfLiteOk) {
        ESP_LOGE(TAG, "tinyml_inference: AllocateTensors failed");
        delete c->interpreter;
        delete c->resolver;
        heap_caps_free(c->arena);
        esp_partition_munmap(c->mmap_handle);
        free(c);
        return ESP_ERR_NO_MEM;
    }

    size_t arena_used = c->interpreter->arena_used_bytes();
    ESP_LOGI(TAG, "tinyml_inference: model=%s (partition) arena_used_bytes=%u", c->model_name, (unsigned)arena_used);

    *ctx = c;
    return ESP_OK;
}

extern "C" esp_err_t tinyml_process(void *ctx, message_envelope_t *msg)
{
    tinyml_ctx_t *c = (tinyml_ctx_t *)ctx;

    char buf[MSG_PAYLOAD_MAX + 1];
    size_t len = msg->payload_len < MSG_PAYLOAD_MAX ? msg->payload_len : MSG_PAYLOAD_MAX;
    memcpy(buf, msg->payload, len);
    buf[len] = '\0';

    cJSON *json = cJSON_Parse(buf);
    if (!json) return ESP_OK;

    TfLiteTensor *input = c->interpreter->input(0);
    if (!input) {
        cJSON_Delete(json);
        return ESP_OK;
    }

    c->interpreter->Reset();

    const cJSON *input_item = cJSON_GetObjectItem(json, c->input_field);
    if (!input_item) {
        cJSON_Delete(json);
        return ESP_OK;
    }

    if (cJSON_IsArray(input_item)) {
        int n = cJSON_GetArraySize(input_item);
        int want = input->bytes / (input->type == kTfLiteFloat32 ? 4 : 1);
        if (n > want) n = want;
        for (int i = 0; i < n; i++) {
            const cJSON *v = cJSON_GetArrayItem(input_item, i);
            if (cJSON_IsNumber(v)) {
                float f = (float)v->valuedouble;
                if (input->type == kTfLiteFloat32) {
                    ((float *)input->data.f)[i] = f;
                } else if (input->type == kTfLiteInt8) {
                    ((int8_t *)input->data.raw)[i] = (int8_t)f;
                }
            }
        }
    } else if (cJSON_IsNumber(input_item)) {
        float f = (float)input_item->valuedouble;
        if (input->type == kTfLiteFloat32 && input->bytes >= 4) {
            ((float *)input->data.f)[0] = f;
        } else if (input->type == kTfLiteInt8 && input->bytes >= 1) {
            ((int8_t *)input->data.raw)[0] = (int8_t)f;
        }
    }

    TfLiteStatus status = c->interpreter->Invoke();
    if (status != kTfLiteOk) {
        ESP_LOGW(TAG, "tinyml_inference: Invoke failed");
        cJSON_Delete(json);
        return ESP_OK;
    }

    TfLiteTensor *output = c->interpreter->output(0);
    if (!output) {
        cJSON_Delete(json);
        return ESP_OK;
    }

    float score = 0.0f;
    if (output->type == kTfLiteFloat32 && output->bytes >= 4) {
        score = ((float *)output->data.f)[0];
    } else if (output->type == kTfLiteInt8 && output->bytes >= 1) {
        score = (float)((int8_t *)output->data.raw)[0] / 128.0f;
    } else if (output->type == kTfLiteUInt8 && output->bytes >= 1) {
        score = (float)((uint8_t *)output->data.raw)[0] / 255.0f;
    }

    bool low_conf = (c->min_confidence > 0.0f && score < c->min_confidence);
    if (c->output_low_confidence && low_conf) {
        cJSON_AddBoolToObject(json, "low_confidence", true);
    }
    double out_val = (double)(int)(score * 10000.0f + 0.5f) / 10000.0;
    cJSON_AddNumberToObject(json, c->output_field, out_val);

    char *out = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (out) {
        size_t out_len = strlen(out);
        if (out_len > MSG_PAYLOAD_MAX) out_len = MSG_PAYLOAD_MAX;
        memcpy(msg->payload, out, out_len);
        msg->payload_len = (uint16_t)out_len;
        cJSON_free(out);
    }
    return ESP_OK;
}

extern "C" void tinyml_stop(void *ctx)
{
    tinyml_ctx_t *c = (tinyml_ctx_t *)ctx;
    if (c->interpreter) delete c->interpreter;
    if (c->resolver) delete c->resolver;
    if (c->arena) heap_caps_free(c->arena);
    if (c->mapped_model) esp_partition_munmap(c->mmap_handle);
    free(c);
}

static const module_descriptor_t tinyml_inference_descriptor = {
    .name    = "tinyml_inference",
    .type    = MODULE_TRANSFORM,
    .init    = tinyml_init,
    .process = tinyml_process,
    .start   = NULL,
    .send    = NULL,
    .stop    = tinyml_stop,
};

/** Called from gateway_transforms_register_modules() so the module is linked and registered. */
extern "C" void tinyml_inference_register(void)
{
    module_registry_add(&tinyml_inference_descriptor);
}

#endif /* CONFIG_GATEWAY_TRANSFORMS_TINYML */
