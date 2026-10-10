/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "esp_err.h"

/*
 * TFLite model OTA via MQTT (chunked binary transfer).
 *
 * Subscribes to "model/chunk" topic on the cloud MQTT broker.
 * Each incoming message is a JSON envelope:
 *   {
 *     "session_id":   "<uuid-hex>",
 *     "chunk_index":  <int>,
 *     "total_chunks": <int>,
 *     "total_size":   <int>,
 *     "version":      <uint32>,  // mandatory on chunk 0, monotonic (must be > stored)
 *     "data_b64":     "<base64-encoded chunk bytes>",
 *     "sha256":       "<hex SHA-256 of full binary>",  // last chunk only, mandatory
 *     "hmac":         "<hex HMAC-SHA256 over 32-byte SHA-256 digest>"  // last chunk only, mandatory
 *   }
 *
 * Flow:
 * 1. On chunk_index == 0: verify security HW available, check version > stored version (monotonic replay protection)
 * 2. Stop pipeline, erase tflite_model partition
 * 3. For each chunk: base64-decode, write to partition at the correct offset, accumulate SHA-256
 * 4. On last chunk: finalize SHA-256, verify "sha256" match, verify "hmac" (ATECC slot 1)
 * 5. Persist new version counter to NVS, reload pipeline if OK
 * 6. Publish progress/result acks to "model/ack"
 */
esp_err_t ota_model_init(const char *broker_uri);
void      ota_model_stop(void);
