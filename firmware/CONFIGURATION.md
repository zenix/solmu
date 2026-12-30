# SOLMU — Configuration Guide

This document explains every knob you can turn at runtime — no recompile required.
All configuration is expressed as a single JSON document stored in NVS flash.
Pipelines, devices, filters, transforms, credentials, and cloud targets are all configured here.

---

## Table of Contents

1. [Configuration document structure](#1-configuration-document-structure)
2. [Pipeline schema](#2-pipeline-schema)
3. [Ingress modules](#3-ingress-modules)
4. [Filter stages](#4-filter-stages)
5. [Transform stages](#5-transform-stages)
6. [Egress modules](#6-egress-modules)
7. [Device registry](#7-device-registry)
8. [Credentials and security](#8-credentials-and-security)
9. [Pushing config at runtime](#9-pushing-config-at-runtime)
10. [WireGuard VPN](#10-wireguard-vpn)
11. [Complete worked examples](#11-complete-worked-examples)

---

## 1. Configuration document structure

The full config is a single JSON object with these top-level keys.

```json
{
  "devices":    [ ... ],
  "pipelines":  [ ... ],
  "wireguard":  { ... }
}
```

| Key | Type | Description |
|-----|------|-------------|
| `devices` | array | Device registry entries (see §7) |
| `pipelines` | array | One object per pipeline (see §2) |
| `wireguard` | object | WireGuard VPN tunnel configuration (see §10) — optional |

The gateway merges three config layers on boot, in priority order:

```
factory defaults  ←  user NVS  ←  OTA override
```

The OTA override layer wins, so a remote push always takes effect without touching the base config.

---

## 2. Pipeline schema

Each pipeline object wires one ingress source through zero or more filter/transform stages to one or more egress targets.

```json
{
  "id":      "my_pipeline",
  "exec":    "dedicated",
  "ingress": { "type": "<module>", "config": { ... } },
  "stages": [
    { "type": "filter",    "name": "<module>", "config": { ... } },
    { "type": "transform", "name": "<module>", "config": { ... } }
  ],
  "egress": [
    { "type": "<module>", "config": { ... } }
  ]
}
```

| Field | Required | Description |
|-------|----------|-------------|
| `id` | yes | Unique pipeline identifier string |
| `exec` | no | `"dedicated"` (own FreeRTOS task, default) or `"shared"` (shared executor task) |
| `ingress` | no | Single ingress source |
| `stages` | no | Ordered list of filter and transform stages |
| `egress` | no | Fan-out list of egress destinations (up to 4) |

> **Limits (compile-time):** max 8 pipelines, max 8 stages per pipeline, max 4 egress targets per pipeline.
> These can be changed in `idf.py menuconfig` → *IoT Edge Gateway Configuration → Pipelines*.

---

## 3. Ingress modules

Ingress modules are sources of data. Each pipeline has at most one ingress.

```json
"ingress": { "type": "<name>", "config": { ... } }
```

---

### `mqtt_sub` — Subscribe to an MQTT topic

```json
{
  "type": "mqtt_sub",
  "config": {
    "broker":       "mqtt://broker.example.com:1883",
    "topic":        "sensors/#",
    "qos":          0,
    "mqtt_version": "3.1.1",
    "device_auth":  false
  }
}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `broker` | string | required | MQTT broker URI. Use `mqtt://` for plain TCP, `mqtts://` for TLS |
| `topic` | string | *(required)* | Topic filter. MQTT wildcards `+` and `#` are supported |
| `qos` | number | `0` | MQTT QoS level (0 or 1) |
| `mqtt_version` | string | `"3.1.1"` | MQTT protocol version to use when connecting. `"3.1.1"` for MQTT 3.1.1, `"5"` for MQTT 5.0. Any other value falls back to `"3.1.1"` |
| `device_auth` | boolean | `false` | If `true`, look up the topic's **last** segment as a device ID and authenticate (e.g. for topic `sensors/zone/sensor_01` the device ID is `sensor_01`) |

---

### `mqtt_listen` — Embedded MQTT broker (accept inbound MQTT clients)

The gateway runs a minimal **receive-only MQTT broker** on the specified TCP port.
IoT devices connect directly to the gateway and **publish** messages; each PUBLISH is forwarded into the pipeline as a message envelope.
Both **MQTT 5.0** and **MQTT 3.1.1** clients are accepted (protocol version is auto-detected from the CONNECT packet).

```json
{
  "type": "mqtt_listen",
  "config": {
    "port":        1883,
    "device_auth": false
  }
}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `port` | number | `1883` | TCP port the embedded broker listens on |
| `device_auth` | boolean | `false` | When `true`, the CONNECT packet's `username` is used as the device ID and `password` as the PSK token, validated against the device registry. Clients that fail authentication receive CONNACK reason code `0x86` (Not Authorized for MQTT 5.0) or `0x05` (MQTT 3.1.1) and are disconnected |

**Notes:**
- Only one MQTT client is served at a time; the next client may connect after the current one disconnects.
- QoS 0 and QoS 1 PUBLISH are supported. QoS 2 is not (the QoS level is capped at 1 internally).
- RETAIN and Will messages are silently ignored — the broker holds no state.
- SUBSCRIBE / UNSUBSCRIBE packets are silently ignored (receive-only broker).

---

### `http_pull` — Poll an HTTP endpoint

```json
{
  "type": "http_pull",
  "config": {
    "url":         "http://10.0.0.5/api/reading",
    "interval_ms": 5000,
    "device_id":   "sensor_01"
  }
}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `url` | string | required | HTTP URL to GET |
| `interval_ms` | number | `10000` | Polling interval in milliseconds |
| `device_id` | string | *(empty)* | Device ID stamped onto pulled messages. Omitting leaves the device ID blank |

---

### `https_pull` — Poll an HTTPS endpoint

Same as `http_pull` but the URL must be `https://`. TLS server verification uses the system CA bundle.

```json
{
  "type": "https_pull",
  "config": {
    "url":         "https://api.example.com/readings",
    "interval_ms": 30000,
    "device_id":   "remote_api"
  }
}
```

---

### `http_listen` — Accept HTTP POST requests

```json
{
  "type": "http_listen",
  "config": {
    "port":        8080,
    "uri":         "/ingest",
    "device_auth": false
  }
}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `port` | number | `8080` | TCP port to listen on |
| `uri` | string | `"/ingest"` | URL path to accept POST requests on |
| `device_auth` | boolean | `false` | If `true`, authenticate device from `X-Device-Id` request header |

---

### `https_listen` — Accept HTTPS POST requests

Same as `http_listen` but served over TLS.

> **Note:** TLS certificate provisioning (loading the server cert/key from ATECC608B or embedded PEM blobs) is not yet wired up in the current implementation. The server starts with a default TLS config that requires a certificate to be set before production use.

```json
{
  "type": "https_listen",
  "config": {
    "port":        8443,
    "uri":         "/ingest",
    "device_auth": true
  }
}
```

---

### `tcp_listen` — Accept raw TCP connections

```json
{
  "type": "tcp_listen",
  "config": {
    "port":        9000,
    "device_auth": false
  }
}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `port` | number | `9000` | TCP port to listen on |
| `device_auth` | boolean | `false` | If `true`, expects the first received message to be a JSON auth frame `{"id":"<device_id>","token":"<credential>"}` before accepting data |

---

### `gpio_adc` — Read an ADC channel

Reads a GPIO-mapped ADC channel on the ESP32-C6 (or C3) at a fixed interval and emits readings as JSON.

```json
{
  "type": "gpio_adc",
  "config": {
    "channel":   0,
    "unit":      0,
    "sample_ms": 1000,
    "device_id": "adc_local",
    "field":     "raw"
  }
}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `channel` | number | `0` | ADC channel index (0–4 on ESP32-C6/C3) |
| `unit` | number | `0` | ADC unit (0 = ADC1) |
| `sample_ms` | number | `1000` | Sampling period in milliseconds |
| `device_id` | string | `"adc_local"` | Device ID stamped onto each reading |
| `field` | string | `"raw"` | JSON key for the ADC value in the output payload |

Emitted payload example:
```json
{ "raw": 2048, "device_id": "adc_local", "timestamp_ms": 12345 }
```

### `ble_scan` — BLE advertisement scanner

Passively scans for BLE advertisements and decodes manufacturer-specific data.
Currently supports RuuviTag Data Format 5 (RAWv2). Requires `CONFIG_GATEWAY_INGRESS_BLE=y`
in menuconfig (adds NimBLE stack, ~100 KB). Only one `ble_scan` instance per device (single BLE radio).

```json
{
  "type": "ble_scan",
  "config": {
    "scan_interval_ms": 100,
    "scan_window_ms": 50,
    "scan_duration_ms": 0,
    "active_scan": false,
    "filter_duplicates": true,
    "min_rssi": -80,
    "manufacturer_ids": [1177],
    "devices": [
      {"mac": "AA:BB:CC:DD:EE:01", "device_id": "ruuvi_kitchen"}
    ]
  }
}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `scan_interval_ms` | number | `100` | BLE scan interval (how often the controller starts a scan window) |
| `scan_window_ms` | number | `50` | BLE scan window duration (must be <= interval) |
| `scan_duration_ms` | number | `0` | Total scan duration; `0` = scan continuously forever |
| `active_scan` | boolean | `false` | `false` = passive scan (sufficient for RuuviTag broadcasts) |
| `filter_duplicates` | boolean | `true` | NimBLE-level duplicate advertisement filtering |
| `min_rssi` | number | `0` | Minimum RSSI in dBm to accept; `0` = no filtering |
| `manufacturer_ids` | array | *(all)* | BT SIG company IDs to accept (RuuviTag = `1177` / 0x0499) |
| `devices` | array | `[]` | MAC→device_id mappings (up to `CONFIG_BLE_SCAN_MAX_DEVICES`, default 16) |

The `devices` array maps BLE MAC addresses to device IDs. Mapped devices get the
`DEV_FLAG_KNOWN_DEVICE` flag. Unmapped MACs use the MAC string as a fallback device_id.
BLE advertisements are inherently unauthenticated, so `DEV_FLAG_AUTHENTICATED` is never set.

Emitted payload example (RuuviTag DF5):
```json
{"type":"ruuvitag","format":5,"temperature":24.30,"humidity":53.49,"pressure":1005.44,"acc_x":4,"acc_y":-4,"acc_z":1036,"battery":2977,"tx_power":4,"movement":66,"sequence":205,"rssi":-67}
```

Fields with invalid sentinel values per the RuuviTag spec are omitted from the output.

---

## 4. Filter stages

Filters inspect a message and either pass it forward or drop it into the dead-letter queue.
Order matters — they execute top to bottom.

```json
{ "type": "filter", "name": "<module>", "config": { ... } }
```

---

### `range_check` — Drop readings outside a numeric range

```json
{ "type": "filter", "name": "range_check", "config": {
    "field": "temperature",
    "min":   -40.0,
    "max":    85.0
}}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `field` | string | required | JSON key in the payload to check |
| `min` | number | `-∞` | Minimum allowed value (inclusive) |
| `max` | number | `+∞` | Maximum allowed value (inclusive) |

Messages where `payload[field] < min` or `payload[field] > max` are dropped to the DLQ.

---

### `deduplicate` — Suppress repeated identical messages

```json
{ "type": "filter", "name": "deduplicate", "config": {
    "window_ms": 5000
}}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `window_ms` | number | `5000` | Time window in ms. Identical payloads within this window are dropped |

Uses a truncated SHA-256 hash of the **device ID + payload bytes** for comparison. Two different devices sending identical payloads are treated as distinct messages.

---

### `rate_limit` — Token-bucket rate limiter

```json
{ "type": "filter", "name": "rate_limit", "config": {
    "max_tokens": 10,
    "refill_ms":  1000,
    "key":        "device"
}}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `max_tokens` | number | `10` | Maximum burst size (bucket capacity) |
| `refill_ms` | number | `1000` | One token is added every `refill_ms` milliseconds |
| `key` | string | `"device"` | Intended key for rate limiting: `"device"` (by `device_id`) or `"topic"`. Currently stored but not yet used — the implementation maintains a **single shared token bucket** for the whole filter instance regardless of this value |

Example: `max_tokens: 5, refill_ms: 2000` allows a burst of 5 messages then 1 message per 2 seconds across all devices on the pipeline.

---

### `topic_match` — Filter by MQTT topic pattern

```json
{ "type": "filter", "name": "topic_match", "config": {
    "pattern": "sensors/+/temperature",
    "invert":  false
}}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `pattern` | string | required | MQTT-style wildcard. `+` matches one level, `#` matches remaining levels |
| `invert` | boolean | `false` | If `true`, **drop** messages whose topic matches the pattern (blocklist mode) |

---

### `change_detect` — Dead-band / hysteresis filter

Only forward a message if a numeric field has changed by at least `delta` from the last forwarded value.

```json
{ "type": "filter", "name": "change_detect", "config": {
    "field": "temperature",
    "delta": 0.5
}}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `field` | string | required | JSON key of the numeric field to monitor |
| `delta` | number | `1.0` | Minimum change required to pass the message forward |

---

### `device_filter` — Whitelist / require authentication

```json
{ "type": "filter", "name": "device_filter", "config": {
    "device_ids":             ["sensor_01", "sensor_02"],
    "require_authenticated":  true,
    "tag_key":                "zone",
    "tag_value":              "production"
}}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `device_ids` | array of strings | *(allow all)* | Whitelist up to 8 device IDs. Messages from other devices are dropped |
| `require_authenticated` | boolean | `false` | Drop messages from devices not authenticated by the device registry |
| `tag_key` | string | *(disabled)* | Only pass messages from devices that have this tag |
| `tag_value` | string | *(any value)* | Required tag value. Omit to require only key presence |

All specified conditions must be satisfied simultaneously.

---

## 5. Transform stages

Transforms mutate the message payload in place. They cannot drop messages — use a filter for that.

```json
{ "type": "transform", "name": "<module>", "config": { ... } }
```

---

### `enrich_metadata` — Add metadata fields to JSON payload

```json
{ "type": "transform", "name": "enrich_metadata", "config": {
    "device_id": true,
    "timestamp":  true,
    "topic":      false,
    "tags":       false
}}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `device_id` | boolean | `true` | Inject `"device_id"` field from the message envelope |
| `timestamp` | boolean | `true` | Inject `"timestamp_ms"` (milliseconds since boot) |
| `topic` | boolean | `false` | Inject `"topic"` field |
| `tags` | boolean | `false` | Inject `"tags"` object from the device registry entry |

---

### `unit_convert` — Linear unit conversion

Applies the formula `output = m × input + b` to a numeric JSON field.

```json
{ "type": "transform", "name": "unit_convert", "config": {
    "field": "temperature_raw",
    "m":     0.0625,
    "b":     -273.15,
    "label": "temperature_c"
}}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `field` | string | required | Source JSON key |
| `m` | number | `1.0` | Multiplier |
| `b` | number | `0.0` | Offset (applied after multiply) |
| `label` | string | same as `field` | Output key name. Use a different name to keep the original field alongside the converted one |

---

### `json_map` — Rename or remove JSON fields

```json
{ "type": "transform", "name": "json_map", "config": {
    "mappings": [
        { "from": "temp",  "to": "temperature" },
        { "from": "hum",   "to": "humidity" },
        { "from": "debug", "to": "" }
    ]
}}
```

Each mapping object:

| Field | Type | Description |
|-------|------|-------------|
| `from` | string | Source field name |
| `to` | string | Destination field name. Empty string `""` drops the field |

---

### `aggregate` — Windowed statistics

Collects N messages (or messages over T ms) and emits a single message with `min`, `max`, `avg`, `count`.

```json
{ "type": "transform", "name": "aggregate", "config": {
    "field":        "temperature",
    "window_count": 10,
    "window_ms":    0
}}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `field` | string | required | Numeric JSON field to aggregate |
| `window_count` | number | `10` | Emit after collecting this many values. `0` = disabled |
| `window_ms` | number | `0` | Emit after this many milliseconds. `0` = disabled |

If both are non-zero, whichever threshold is reached first triggers the output.

Output payload example (for `field: "temperature"`):
```json
{ "avg": 22.4, "min": 21.3, "max": 23.7, "count": 10 }
```

> The output keys are always `avg`, `min`, `max`, and `count` — they are **not** prefixed with the source field name.

---

### `nanopb_encode` — Encode JSON payload to compact binary (TLV)

Encodes the current JSON payload into a lightweight TLV binary format before sending to egress.
Use this before egress targets that prefer binary (e.g., a `tcp_send` to a data logger).

```json
{ "type": "transform", "name": "nanopb_encode", "config": {
    "proto": "sensor_reading"
}}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `proto` | string | `""` | Protocol/schema name (informational only; logged at init) |

---

### `nanopb_decode` — Decode binary TLV payload to JSON

Inverse of `nanopb_encode`. Place before any filter or egress that expects JSON.

```json
{ "type": "transform", "name": "nanopb_decode", "config": {} }
```

No configuration fields.

---

### `sign_payload` — Append ECDSA signature

Requires an ATECC608B. Appends a 64-byte ECDSA signature of the payload to the message.
On hardware without the secure element this stage is a no-op.

```json
{ "type": "transform", "name": "sign_payload", "config": {} }
```

No configuration fields.

---

### `tinyml_inference` — Run TinyML model on JSON payload

Runs a TensorFlow Lite Micro model on the message payload. The model is loaded from a **flash partition** (memory-mapped); it is **not** compiled into the firmware. Reads input from a configured JSON field (number or array of numbers), runs inference, and writes the model output into a configured JSON field. The Tensor Arena and interpreter are allocated once at init; no per-message allocation. Requires `CONFIG_GATEWAY_TRANSFORMS_TINYML=y` and a partition whose **label** equals the config `model` string, containing a valid `.tflite` file (see `components/gateway_transforms/models/README.md`). Firmware OTA does not modify the model partition; to update the model, re-flash that partition or use the **Model OTA** flow (see README § OTA updates).

```json
{ "type": "transform", "name": "tinyml_inference", "config": {
    "model":                 "tflite_model",
    "input_field":           "samples",
    "output_field":          "anomaly_score",
    "output_low_confidence": false,
    "min_confidence":       0.0
}}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `model` | string | required | **Partition label** of the flash partition that holds the `.tflite` model (e.g. `tflite_model`) |
| `input_field` | string | `"samples"` | JSON key for model input (number or array of numbers) |
| `output_field` | string | `"anomaly_score"` | JSON key where the first model output is written (4 decimal places) |
| `output_low_confidence` | boolean | `false` | If true, add `"low_confidence": true` when score &lt; `min_confidence` |
| `min_confidence` | number | `0.0` | Threshold below which output is considered low confidence (only used if `output_low_confidence` is true) |

Model input/output shapes and types are fixed by the model; the config only maps JSON fields to the first input and first output tensor. At init, `arena_used_bytes` is logged for RAM tuning. Prefer int8 quantized models to reduce payload size; increase `CONFIG_MSG_PAYLOAD_MAX` if needed for large inputs.

---

## 6. Egress modules

Egress modules are destinations. A pipeline can fan-out to up to 4 egress targets simultaneously.

```json
"egress": [
  { "type": "<module>", "config": { ... } }
]
```

---

### `mqtt_pub` — Publish to an MQTT broker

```json
{
  "type": "mqtt_pub",
  "config": {
    "broker": "mqtt://broker.example.com:1883",
    "topic":  "out/{device_id}/data",
    "qos":    1
  }
}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `broker` | string | required | MQTT broker URI |
| `topic` | string | required | Publish topic. `{device_id}` is replaced with the message's `device_id` at runtime |
| `qos` | number | `0` | MQTT QoS level (0 or 1) |

---

### `https_post` — Generic HTTPS POST

```json
{
  "type": "https_post",
  "config": {
    "url":               "https://ingest.example.com/api/v1/{device_id}",
    "auth_header":       "Bearer eyJhbGci...",
    "include_device_id": true
  }
}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `url` | string | required | HTTPS URL. `{device_id}` is replaced when `include_device_id` is true |
| `auth_header` | string | *(none)* | Value for the `Authorization` HTTP header |
| `include_device_id` | boolean | `false` | Accepted but currently has no effect — `{device_id}` in the URL is expanded whenever `device_id` is non-empty, regardless of this flag |

---

### `tcp_send` — Send raw payload over TCP

```json
{
  "type": "tcp_send",
  "config": {
    "host": "192.168.1.50",
    "port": 5000
  }
}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `host` | string | required | Hostname or IP of the TCP server |
| `port` | number | required | TCP port |

The gateway reconnects automatically on connection failure.

---

### `aws_iot` — AWS IoT Core

Publishes via the AWS IoT HTTPS API. Uses mTLS with the device certificate in ATECC608B slot 8.

```json
{
  "type": "aws_iot",
  "config": {
    "endpoint":          "abcdef1234567-ats.iot.us-east-1.amazonaws.com",
    "thing_name":        "my-gateway",
    "topic_prefix":      "dt/sensor",
    "include_device_id": true
  }
}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `endpoint` | string | required | AWS IoT custom endpoint hostname |
| `thing_name` | string | required | AWS IoT Thing name |
| `topic_prefix` | string | *(empty)* | Prefix prepended to all published topics (e.g. `"dt/sensor"`) |
| `include_device_id` | boolean | `false` | Append `device_id` to the topic path |

---

### `azure_iot` — Azure IoT Hub

Publishes via the Azure IoT Hub HTTPS API using SAS token authentication.

```json
{
  "type": "azure_iot",
  "config": {
    "hub_hostname":      "MyHub.azure-devices.net",
    "device_id":         "gateway-01",
    "sas_ttl_s":         3600,
    "include_device_id": false
  }
}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `hub_hostname` | string | required | Azure IoT Hub hostname |
| `device_id` | string | required | Device ID registered in Azure IoT Hub |
| `sas_ttl_s` | number | `3600` | SAS token validity period in seconds |
| `include_device_id` | boolean | `false` | If `true`, adds the source `device_id` as the `iothub-app-device-id` HTTP request header |

> **Azure SAS key**: the HMAC-SHA256 used to sign SAS tokens is derived from ATECC608B slot 1.

---

### `gcp_wif` — Google Cloud Run via Workload Identity Federation (X.509)

Sends messages to a **Cloud Run** service using **Workload Identity Federation** with an X.509 device certificate. The gateway exchanges the device certificate (from ATECC608B or config) for a federated token via STS, then for a Cloud Run **ID token** via IAM Credentials, and POSTs each message with `Authorization: Bearer <id_token>`. No service account JSON key is stored on the device.

**Requirements:** A GCP Workload Identity Pool with an X.509 provider (trust anchor = device CA), a service account with `roles/iam.workloadIdentityUser` bound to the pool principal, and the device certificate’s CN (or mapped attribute) matching the pool’s attribute mapping. See [GCP WIF setup](docs/GCP_WIF_SETUP.md) for step-by-step instructions.

```json
{
  "type": "gcp_wif",
  "config": {
    "audience":                 "//iam.googleapis.com/projects/123456789/locations/global/workloadIdentityPools/my-pool/providers/my-x509",
    "service_account_email":   "gateway@my-project.iam.gserviceaccount.com",
    "cloud_run_url":           "https://my-service-xxxx.run.app/ingest",
    "client_key_pem":           "-----BEGIN EC PRIVATE KEY-----\n...\n-----END EC PRIVATE KEY-----\n",
    "client_cert_pem":         ""
  }
}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `audience` | string | required | Full WIF pool audience (project, pool, provider). Used in STS token exchange |
| `service_account_email` | string | required | Service account used to call `generateIdToken` (must have WIF binding) |
| `cloud_run_url` | string | required | Cloud Run service URL; also used as ID token audience |
| `client_key_pem` | string | required | PEM of the private key for the device certificate (P-256). Required for mTLS to STS |
| `client_cert_pem` | string | *(empty)* | If empty, the device certificate is read from **ATECC608B slot 8**. If set, this PEM is used instead |

ID tokens are cached for 55 minutes and refreshed automatically. On HTTP 401 from Cloud Run, the cached token is cleared and refreshed on the next send.

---

## 7. Device registry

The `"devices"` array registers known devices, their authentication credentials, and optional metadata.
Devices in the registry can be authenticated by ingress modules and filtered by `device_filter`.

```json
"devices": [
  {
    "id":      "sensor_01",
    "label":   "Warehouse temperature sensor",
    "auth": {
      "method": "psk",
      "psk":    "secret-shared-key"
    },
    "tags": { "zone": "warehouse", "floor": 2 },
    "stages": null
  }
]
```

### Device fields

| Field | Required | Description |
|-------|----------|-------------|
| `id` | yes | Unique device identifier (max 31 chars). Must match what the device sends as its ID |
| `label` | no | Human-readable name shown in the CLI `status` output |
| `auth` | no | Authentication credentials (see below) |
| `tags` | no | Any JSON value — attached to each message from this device and available to stages |
| `stages` | no | Pipeline stage overrides specific to this device (see below) |

### Authentication methods

Set `auth.method` to one of:

| Method | Description | Credential field |
|--------|-------------|-----------------|
| `"none"` | No authentication (default) | — |
| `"psk"` | Pre-shared key. Device must present the exact PSK string | `"psk"` |
| `"token"` | Bearer token. Device must present the exact token string | `"token"` |
| `"cert"` | X.509 certificate. Validated via the TLS layer | — |

```json
{ "auth": { "method": "psk",   "psk":   "my-secret-key" } }
{ "auth": { "method": "token", "token": "eyJhbGciOiJFUzI1NiJ9..." } }
{ "auth": { "method": "cert" } }
{ "auth": { "method": "none" } }
```

> **Security note**: PSK and token values in the JSON config are stored in NVS flash.
> For production use, prefer `"cert"` (validated by the TLS stack) or `"token"` with short-lived JWTs.

### Per-device stage overrides

A device can have its own private stage chain that replaces the pipeline's default `"stages"` list
when a message from that device passes through.

```json
{
  "id": "legacy_sensor",
  "stages": [
    { "type": "transform", "name": "nanopb_decode", "config": {} },
    { "type": "transform", "name": "unit_convert",  "config": { "field": "raw", "m": 0.01 } },
    { "type": "filter",    "name": "range_check",   "config": { "field": "raw", "min": 0, "max": 5000 } }
  ]
}
```

If `stages` is `null` or absent, the pipeline's default stages apply.

---

## 8. Credentials and security

### Wi-Fi credentials

The recommended way to set Wi-Fi credentials is via a local overrides file that is
**never committed to git**:

```bash
# Option A — interactive helper script (recommended):
./setup_wifi.sh            # main app (default)
./setup_wifi.sh --both     # main app + system_test

# Option B — copy the template and edit manually:
cp sdkconfig.defaults.local.template sdkconfig.defaults.local
# then fill in CONFIG_ESP_WIFI_SSID and CONFIG_ESP_WIFI_PASSWORD

# After either option, rebuild:
rm -f sdkconfig && idf.py build
```

The `sdkconfig.defaults.local` file is gitignored and loaded after `sdkconfig.defaults`,
so values in it take precedence. You can also use `idf.py menuconfig` →
*IoT Edge Gateway Configuration → Wi-Fi*, but do **not** put real credentials in the
committed `sdkconfig.defaults` files.

### ATECC608B key slots

The hardware secure element stores all long-lived secrets. You never provision private keys in the JSON config — they live in the chip.

| Slot | Name | Used for |
|------|------|---------|
| 0 | `IDENTITY_KEY` | Device ECDSA private key — signs payloads (`sign_payload` transform) |
| 1 | `CONFIG_HMAC` | HMAC-SHA256 key — verifies config OTA, model OTA, and Azure SAS tokens |
| 2 | `FW_SIGN_PUBKEY` | Public key for firmware signature verification |
| 3 | `EPHEMERAL_TLS` | Ephemeral TLS key (reserved for future forward secrecy) |
| 4–5 | `PSK_HMAC_0/1` | PSK-based HMAC keys for device authentication |
| 6 | `CRED_AES` | AES-128-GCM key for credential encryption at rest (primary) |
| 7 | `CRED_AES_ROTATE` | AES-128-GCM key for credential encryption (rotation target) |
| 8 | `GW_CERTIFICATE` | DER-encoded device certificate for AWS/GCP mTLS |
| 10 | `OTA_VERIFY_KEY` | ECC P-256 public key for firmware OTA signature verification (rotatable) |
| 13 | `KDF_MASTER` | HMAC-SHA256 key — credential KDF for `$enc:v1b:` blobs (key separation from slot 1) |
| 15 | `FUTURE_AUTH` | HMAC-SHA256 key — WiFi credential protection (challenge/response lock) |

Slot provisioning is done once during manufacturing using the ATECC608B configuration tools (out of scope for runtime config).

**Key separation:** Credential encryption KDF uses slot 13 (dedicated), not slot 1 (which is shared with OTA auth and Azure SAS). Legacy `$enc:v1:` blobs (slot 1) can be migrated to `$enc:v1b:` (slot 13) using the `crypto migrate` CLI command.

**Key rotation:** The active AES slot for `$enc:v2:` encryption can be rotated between slot 6 and slot 7 via the `crypto rotate` CLI command. Both slots are tried during decryption, so old blobs remain readable after rotation.

### Running without ATECC608B

The gateway detects the secure element at boot. If the chip is absent (e.g., on a development board without the secure element populated):

- `sign_payload` transform is a no-op (messages pass through unsigned)
- `aws_iot` mTLS is disabled
- **Config OTA and Model OTA are disabled** (HMAC verification is mandatory)
- Device HMAC auth falls back to software HMAC with stored key
- Credential encryption falls back to software AES-256-GCM with zero key (dev mode, `$enc:v1b:` format)
- WiFi credential HMAC protection is disabled (credentials remain UNLOCKED)
- A warning is logged: `ATECC608B not found, using software fallback`

---

## 9. Pushing config at runtime

### Via MQTT (recommended for production)

Subscribe the gateway's OTA config module to your broker. It listens on the topic `config/update`.

**Push a new config:**

```json
{
  "version": 42,
  "json": {
    "devices":   [ ... ],
    "pipelines": [ ... ]
  },
  "hmac": "a3f1b2c4..."
}
```

| Field | Required | Description |
|-------|----------|-------------|
| `version` | yes | Monotonically increasing integer. Must be **strictly greater** than the previously accepted version. It is **not** covered by the HMAC. The stored version counter persists across reboots in NVS |
| `json` | yes | The complete config object (the same structure as §1) |
| `hmac` | yes | 64-char hex string (32 bytes). HMAC-SHA256 of the `json` field using ATECC608B slot 1. **Mandatory** — config OTA is disabled if ATECC is unavailable |

The gateway replies on topic `config/ack`:
```json
{ "version": 42, "status": "ok" }
{ "version": 42, "status": "hmac_failed" }
{ "version": 42, "status": "version_rejected", "stored_version": 42 }
```

> **Version check:** If `version <= stored_version`, the update is rejected with `"version_rejected"` even if HMAC is valid. On a fresh device the stored version defaults to 0, so the first update must use `version >= 1`. This is not replay protection: the version is not signed, so an old signed config can be resent with a higher version.

Config is applied **atomically** — the pipeline router hot-reloads without rebooting.

### Via the serial CLI

Use the `status` command to inspect the current state, or the `dlq` command to see rejected messages.
Use `config set <json>` for small configs: the whole command must fit in 255 characters. For larger ones, use the MQTT path.

### Via `idf.py`

For initial provisioning on a bench, write a JSON config directly to the `config` NVS partition:

```bash
# Write a JSON file to NVS config namespace using NVS partition tool
idf.py -p /dev/ttyUSB0 nvs-flash --namespace cfg_user --key config_0 --value-file my_config.json
```

---

## 10. WireGuard VPN

The optional `"wireguard"` top-level key configures a WireGuard tunnel that runs alongside the pipeline router. Traffic matching the peer's `allowed_ips` is transparently routed through the tunnel — existing egress modules require no changes.

Requires `CONFIG_GATEWAY_VPN_ENABLED=y` (default). Disable to save ~40-60 KB flash.

```json
{
  "wireguard": {
    "enabled":       true,
    "private_key":   "$enc:v2:...",
    "address":       "10.0.0.2",
    "netmask":       "255.255.255.0",
    "dns":           "1.1.1.1",
    "listen_port":   0,
    "peer": {
      "public_key":           "base64-encoded-peer-public-key",
      "preshared_key":        "$enc:v2:...",
      "endpoint":             "vpn.example.com:51820",
      "allowed_ips":          "10.0.0.0/24, 172.16.0.0/12",
      "persistent_keepalive": 25
    },
    "reconnect_interval_sec": 30,
    "connect_timeout_sec":    60
  }
}
```

### Top-level fields

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `enabled` | boolean | `true` | Set to `false` to keep the section in config but disable the tunnel |
| `private_key` | string | required | WireGuard private key (base64). Supports encrypted values (`$enc:v2:...`) via `crypto_store` |
| `address` | string | required | Tunnel interface IP address (e.g. `"10.0.0.2"`) |
| `netmask` | string | `"255.255.255.0"` | Tunnel interface subnet mask |
| `dns` | string | *(none)* | DNS server for the tunnel (optional) |
| `listen_port` | number | `0` | Local UDP port for WireGuard. `0` = kernel-assigned |
| `reconnect_interval_sec` | number | `30` | Seconds between reconnection attempts on failure |
| `connect_timeout_sec` | number | `60` | Seconds to wait for handshake before giving up and starting pipelines without VPN |

### Peer fields (`peer` object, required)

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `public_key` | string | required | Peer's WireGuard public key (base64) |
| `preshared_key` | string | *(none)* | Optional preshared key for additional symmetric encryption. Supports encrypted values |
| `endpoint` | string | required | Peer endpoint as `"host:port"` or just `"host"` (defaults to port 51820) |
| `allowed_ips` | string | tunnel address | Comma-separated CIDR list (e.g. `"10.0.0.0/24, 0.0.0.0/0"`). `0.0.0.0/0` enables full tunnel |
| `persistent_keepalive` | number | `25` | Keepalive interval in seconds. Set to `0` to disable (not recommended behind NAT) |

### Boot sequence

1. After WiFi connects, the VPN task initiates a WireGuard handshake
2. `vpn_mgr_wait_connected()` blocks pipeline startup up to `connect_timeout_sec`
3. If the handshake succeeds, routes for `allowed_ips` are injected into lwIP
4. If the handshake times out, pipelines start without VPN (warning logged)

### Config OTA hot-reload

When a config OTA update includes a changed `wireguard` section, the tunnel is torn down, keys are zeroed, and a new tunnel is established with the updated config — no reboot required.

### Serial CLI

```
gw> vpn status    — state (disabled/waiting_wifi/connecting/connected/error),
                    configured flag, tunnel IP, peer endpoint
gw> vpn start     — manually start tunnel (if configured but not running)
gw> vpn stop      — manually stop tunnel and zero keys
```

---

## 11. Complete worked examples

### Example A — ADC sensor → MQTT broker (minimal)

Reads the onboard ADC every 2 seconds, converts the raw value to millivolts, and publishes to MQTT.

```json
{
  "devices": [],
  "pipelines": [
    {
      "id": "adc_to_mqtt",
      "ingress": {
        "type": "gpio_adc",
        "config": {
          "channel":   0,
          "sample_ms": 2000,
          "device_id": "board_adc",
          "field":     "raw_mv"
        }
      },
      "stages": [
        {
          "type": "transform",
          "name": "unit_convert",
          "config": {
            "field": "raw_mv",
            "m":     0.8056,
            "b":     0.0,
            "label": "millivolts"
          }
        },
        {
          "type": "transform",
          "name": "enrich_metadata",
          "config": { "device_id": true, "timestamp": true }
        }
      ],
      "egress": [
        {
          "type": "mqtt_pub",
          "config": {
            "broker": "mqtt://broker.hivemq.com:1883",
            "topic":  "sensors/{device_id}/voltage",
            "qos":    1
          }
        }
      ]
    }
  ]
}
```

---

### Example B — MQTT sensor data → AWS IoT Core (authenticated, filtered)

Accepts readings from two known sensors on MQTT, validates them, and forwards to AWS IoT.

```json
{
  "devices": [
    {
      "id": "temp_sensor_A",
      "label": "Freezer A",
      "auth": { "method": "psk", "psk": "freezer-key-alpha" },
      "tags": { "zone": "cold_storage", "unit": "celsius" }
    },
    {
      "id": "temp_sensor_B",
      "label": "Freezer B",
      "auth": { "method": "psk", "psk": "freezer-key-beta" },
      "tags": { "zone": "cold_storage", "unit": "celsius" }
    }
  ],
  "pipelines": [
    {
      "id": "freezer_monitor",
      "ingress": {
        "type": "mqtt_sub",
        "config": {
          "broker":      "mqtt://10.0.0.1:1883",
          "topic":       "freezers/+/temperature",
          "device_auth": true
        }
      },
      "stages": [
        {
          "type": "filter",
          "name": "device_filter",
          "config": {
            "device_ids":            ["temp_sensor_A", "temp_sensor_B"],
            "require_authenticated": true,
            "tag_key":               "zone"
          }
        },
        {
          "type": "filter",
          "name": "range_check",
          "config": { "field": "temperature", "min": -50.0, "max": 10.0 }
        },
        {
          "type": "filter",
          "name": "change_detect",
          "config": { "field": "temperature", "delta": 0.2 }
        },
        {
          "type": "transform",
          "name": "enrich_metadata",
          "config": { "device_id": true, "timestamp": true, "tags": true }
        }
      ],
      "egress": [
        {
          "type": "aws_iot",
          "config": {
            "endpoint":          "abcdef1234567-ats.iot.us-east-1.amazonaws.com",
            "thing_name":        "gateway-01",
            "topic_prefix":      "dt/freezers",
            "include_device_id": true
          }
        }
      ]
    }
  ]
}
```

---

### Example C — HTTP pull → multiple cloud targets (fan-out)

Polls a local sensor API every 30 seconds and forwards to both AWS IoT and an HTTPS webhook simultaneously.

```json
{
  "devices": [],
  "pipelines": [
    {
      "id":   "api_fanout",
      "exec": "dedicated",
      "ingress": {
        "type": "http_pull",
        "config": {
          "url":         "http://192.168.1.10/api/readings",
          "interval_ms": 30000,
          "device_id":   "local_api"
        }
      },
      "stages": [
        {
          "type": "transform",
          "name": "json_map",
          "config": {
            "mappings": [
              { "from": "v",   "to": "value" },
              { "from": "dbg", "to": "" }
            ]
          }
        },
        {
          "type": "transform",
          "name": "enrich_metadata",
          "config": { "timestamp": true }
        }
      ],
      "egress": [
        {
          "type": "aws_iot",
          "config": {
            "endpoint":    "abc123-ats.iot.eu-west-1.amazonaws.com",
            "thing_name":  "edge-gateway-01",
            "topic_prefix": "dt/sensors"
          }
        },
        {
          "type": "https_post",
          "config": {
            "url":         "https://hooks.example.com/sensor-ingest",
            "auth_header": "Bearer my-webhook-token"
          }
        }
      ]
    }
  ]
}
```

---

### Example D — TCP data → binary encode → MQTT (mixed protocol)

Receives raw binary data from a legacy device over TCP, decodes it, validates the range, encodes to compact binary, and ships it to MQTT.

```json
{
  "devices": [
    {
      "id":    "legacy_plc",
      "label": "Production line PLC",
      "auth":  { "method": "token", "token": "plc-secret-token-9x2k" }
    }
  ],
  "pipelines": [
    {
      "id": "plc_pipeline",
      "ingress": {
        "type": "tcp_listen",
        "config": { "port": 9000, "device_auth": true }
      },
      "stages": [
        {
          "type": "transform",
          "name": "nanopb_decode",
          "config": {}
        },
        {
          "type": "filter",
          "name": "range_check",
          "config": { "field": "rpm", "min": 0, "max": 6000 }
        },
        {
          "type": "filter",
          "name": "rate_limit",
          "config": { "max_tokens": 5, "refill_ms": 1000, "key": "device" }
        },
        {
          "type": "transform",
          "name": "nanopb_encode",
          "config": { "proto": "sensor_reading" }
        }
      ],
      "egress": [
        {
          "type": "mqtt_pub",
          "config": {
            "broker": "mqtt://internal-broker:1883",
            "topic":  "plc/{device_id}/telemetry"
          }
        }
      ]
    }
  ]
}
```
