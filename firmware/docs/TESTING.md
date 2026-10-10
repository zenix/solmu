# IoT Edge Gateway — Testing Guide

This document covers the two test layers in this repository: **unit/integration tests**
and the **system test suite**.

---

## Table of Contents

1. [Test Architecture Overview](#1-test-architecture-overview)
2. [Unit and Integration Tests (`test/`)](#2-unit-and-integration-tests-test)
3. [System Tests (`tests/system/`)](#3-system-tests-testssystem)
4. [System Test Network Flow Diagrams](#4-system-test-network-flow-diagrams)
5. [Environment Variables Reference](#5-environment-variables-reference)
6. [Prerequisites](#6-prerequisites)
7. [Troubleshooting](#7-troubleshooting)

---

## 1. Test Architecture Overview

```
┌─────────────────────────────────────────────────────────────────────┐
│                     TEST LAYERS (innermost = fastest)               │
│                                                                     │
│  ┌──────────────────────────────────────────────────────────────┐   │
│  │  UNIT / INTEGRATION TESTS  (test/)                           │   │
│  │  • C + Unity, runs on real ESP32                             │   │
│  │  • No external services: all in-process with mock modules    │   │
│  │  • 62 tests across all components (core, ingress, egress,    │   │
│  │    filters, transforms, security, OTA, diagnostics, VPN)      │   │
│  └──────────────────────────────────────────────────────────────┘   │
│                                                                     │
│  ┌──────────────────────────────────────────────────────────────┐   │
│  │  SYSTEM TESTS  (tests/system/, ST001–ST080)                   │   │
│  │  • Full system firmware, per-test NVS pipeline configs        │   │
│  │  • 80 tests on real device: pipelines, auth, OTA, crypto,    │   │
│  │    signed egress, credential encryption, mTLS, WiFi, VPN     │   │
│  └──────────────────────────────────────────────────────────────┘   │
│                                                                     │
│  ┌──────────────────────────────────────────────────────────────┐   │
│  │  LOAD TESTS  (tests/load/, LT001–LT025)                      │   │
│  │  • Throughput and stress testing on real device                │   │
│  │  • 25 tests: baseline, crypto, fan-out, multi-pipeline, ramp  │   │
│  └──────────────────────────────────────────────────────────────┘   │
│                                                                     │
└─────────────────────────────────────────────────────────────────────┘
```

### File structure

```
iotesp32/
├── run_tests.sh                   # Unit test entry point
├── run_system_tests.sh            # System test entry point
│
├── test/                          # Unit + integration test subproject
│   ├── CMakeLists.txt
│   ├── sdkconfig
│   ├── build.sh
│   └── main/
│       ├── CMakeLists.txt
│       └── unit_test_main.c       # Unity runner (runs all TEST_CASEs)
│
├── system_test/                   # System test firmware subproject
│   ├── CMakeLists.txt
│   ├── sdkconfig.defaults
│   ├── build.sh
│   └── main/
│       ├── CMakeLists.txt
│       └── system_test_main.c     # Boots full gateway stack, loads NVS config
│
├── tests/
│   ├── README.md
│   ├── system/
│   │   ├── common.sh              # Shared helpers (broker, HTTP, TCP, NVS gen)
│   │   ├── run_all.sh             # Iterates ST001–ST068, reports pass/fail/skip
│   │   ├── RUNNING_TESTS.md       # Detailed operator guide
│   │   ├── ST001_*.sh … ST080_*.sh # 80 system test scripts
│   │   ├── configs/               # Per-test pipeline JSON configs
│   │   ├── ecdsa_verify.py        # ECDSA P-256 signature verification
│   │   ├── hmac_tool.py           # HMAC-SHA256 computation helper
│   │   ├── mqtt5_auth_client.py   # MQTT 5.0 Enhanced Auth test client
│   │   ├── cloud_mock_server.py   # Mock Azure/AWS/GCP endpoints
│   │   ├── http_auth_server.py    # HTTP authentication test server
│   │   └── http_post_receiver.py  # HTTP POST capture helper
│   └── load/
│       ├── common_load.sh         # Load test shared helpers
│       ├── run_all_load.sh        # Iterates LT001–LT025
│       ├── LT001_*.sh … LT025_*.sh # 25 load test scripts
│       ├── configs/               # Per-test pipeline JSON configs
│       └── tools/                 # Load test tools
│
└── components/
    ├── gateway_core/test/         # 7 Unity tests: msg_pool, DLQ, device_registry,
    │                              #   config_manager, pipeline_router (+ mocks)
    ├── gateway_ingress/test/      # 10 Unity tests: all ingress modules + auth
    ├── gateway_egress/test/       # 7 Unity tests: all egress modules
    ├── gateway_filters/test/      # 6 Unity tests: all filter modules
    ├── gateway_transforms/test/   # 8 Unity tests: all transform modules + tinyml
    ├── gateway_security/test/     # 2 Unity tests: security_mgr, tls_helper
    ├── gateway_ota/test/          # 3 Unity tests: config, firmware, model OTA
    ├── gateway_diagnostics/test/  # 2 Unity tests: diag_reporter, serial_cli
    ├── gateway_provisioning/test/ # 1 Unity test: wifi_prov
    └── gateway_vpn/test/          # 22 Unity tests: vpn_mgr config parsing, state machine
```

---

## 2. Unit and Integration Tests (`test/`)

### What they cover

| Component | Test file | Cases |
|-----------|-----------|-------|
| **gateway_core** | `test_message_pool.c` | Init, alloc/free, pool exhaustion, high watermark |
| | `test_dead_letter.c` | Push, count, peek order, overflow eviction, clear |
| | `test_device_registry.c` | Load JSON, find, auth method parse, update_seen, clear |
| | `test_config_manager.c` | Factory defaults, user config, OTA override, merge order |
| | `test_pipeline_router.c` | Message flows to egress, filtered message goes to DLQ |
| | `test_ingress.c` | Mock ingress module for pipeline router tests |
| | `test_egress.c` | Mock egress module for pipeline router tests |
| **gateway_ingress** | `test_mqtt_sub.c` | MQTT subscribe, message delivery, QoS handling |
| | `test_mqtt_listen.c` | Embedded broker, MQTT 5.0 Enhanced Auth |
| | `test_http_listen.c` | HTTP POST ingress, device auth |
| | `test_http_pull.c` | HTTP GET polling, interval handling |
| | `test_https_listen.c` | HTTPS ingress with TLS |
| | `test_https_pull.c` | HTTPS GET polling |
| | `test_tcp_listen.c` | TCP server, auth frame parsing |
| | `test_gpio_adc.c` | ADC channel reading, sampling |
| | `test_http_auth.c` | HTTP auth helpers (HMAC, Bearer, Basic) |
| | `test_ingress_auth.c` | Ingress auth routing |
| **gateway_egress** | `test_mqtt_pub.c` | MQTT publish, topic expansion |
| | `test_http_send.c` | HTTP egress, auth headers |
| | `test_https_post.c` | HTTPS POST with TLS |
| | `test_tcp_send.c` | TCP client egress |
| | `test_aws_iot.c` | AWS IoT Core mTLS |
| | `test_azure_iot.c` | Azure IoT Hub SAS tokens |
| | `test_gcp_wif.c` | GCP Workload Identity Federation |
| **gateway_filters** | `test_range_check.c` | In-range pass, out-of-range fail, invalid JSON |
| | `test_deduplicate.c` | Duplicate suppression, window expiry |
| | `test_rate_limit.c` | Token bucket, refill, burst |
| | `test_topic_match.c` | Wildcard matching, invert mode |
| | `test_change_detect.c` | Dead-band, delta threshold |
| | `test_device_filter.c` | Whitelist, tag filtering, auth requirement |
| **gateway_transforms** | `test_unit_convert.c` | Linear transform y = mx + b |
| | `test_json_map.c` | Field rename, field drop |
| | `test_aggregate.c` | Windowed min/max/avg/count |
| | `test_enrich_metadata.c` | Timestamp, topic, device_id injection |
| | `test_nanopb_encode.c` | JSON to TLV binary encoding |
| | `test_nanopb_decode.c` | TLV binary to JSON decoding |
| | `test_sign_payload.c` | ECDSA payload signing |
| | `test_tinyml_inference.c` | TFLite model inference |
| **gateway_security** | `test_security_mgr.c` | ATECC init, HMAC, ECDSA, cert read |
| | `test_tls_helper.c` | Certificate DER→PEM, mTLS config |
| **gateway_ota** | `test_ota_config.c` | Config OTA HMAC verification, version check |
| | `test_ota_firmware.c` | Firmware OTA wrapper |
| | `test_ota_model.c` | Model OTA chunked transfer, SHA+HMAC verify |
| **gateway_diagnostics** | `test_diag_reporter.c` | Periodic reporting |
| | `test_serial_cli.c` | CLI command parsing |
| **gateway_provisioning** | `test_wifi_prov.c` | Wi-Fi STA provisioning |
| **gateway_vpn** | `test_vpn_mgr.c` | VPN config parsing (valid/invalid/defaults), state machine (init, start, stop, reload, double-init), endpoint port parsing, credential encryption flag |

The pipeline router tests use **in-process mock modules** (`test_ingress`, `test_egress`) — no
external broker, HTTP server, or cloud API is required.

### How tests are wired together

```
┌────────────────────────────────────────────────────────┐
│  test/ subproject (iot_edge_gateway_test firmware)      │
│                                                         │
│   unit_test_main.c                                      │
│       └── UNITY_BEGIN()                                 │
│           unity_run_all_tests()   ← discovers all       │
│           UNITY_END()               TEST_CASE() macros  │
│                                     linked from:        │
│  gateway_core/test/*.c ─────────────┤                   │
│  gateway_filters/test/*.c ──────────┤                   │
│  gateway_transforms/test/*.c ───────┘                   │
│                                                         │
│  test_ingress (mock) ─► pipeline_router ─► test_egress  │
│                              │                (mock)    │
│                         gateway_filters                  │
│                         (real modules)                   │
└────────────────────────────────────────────────────────┘
```

### Build and run

**Option A — Build only (verify it compiles)**

```bash
./run_tests.sh
# or manually:
cd test && idf.py set-target esp32c6 && idf.py build
```

**Option B — Flash and monitor (real device)**

```bash
./run_tests.sh --flash
./run_tests.sh --flash /dev/ttyUSB0     # specify port
# or manually:
cd test && idf.py -p /dev/ttyUSB0 flash monitor
```

On the serial terminal, `unity_run_all_tests()` executes every `TEST_CASE` automatically
and prints a Unity summary:

```
===== IoT Edge Gateway unit tests =====

TEST(msg_pool, message pool init and single alloc/free) PASS
TEST(dlq, DLQ push and count) PASS
...
62 Tests 0 Failures 0 Ignored
OK
```

### Execution flow diagram

```
  Developer
     │
     ▼
./run_tests.sh ──► idf.py build (test/ subproject)
                        │
                        ▼
              iot_edge_gateway_test.elf
                        │
                   Real ESP32-C6
                   (USB serial)
                        │
                   FreeRTOS boot
                        │
                   app_main()
                        │
               unity_run_all_tests()
              ┌──────┬──────┬──────────┐
              │      │      │          │
          msg_pool  dlq  device    pipeline
          tests    tests  registry  router
                          tests     tests
                                  (mock I/O)
                        │
               Serial output: PASS/FAIL
```

---

## 3. System Tests (`tests/system/`)

### Overview

The system tests exercise the **complete gateway stack** end-to-end: real firmware with real
modules, real MQTT broker, optional HTTP/TCP helpers — one scenario per test.

Each test:
1. Generates an NVS partition image containing a scenario-specific JSON pipeline config
2. Flashes the firmware with that NVS image
3. Sets up any required host-side helper (MQTT broker, HTTP server, TCP listener)
4. Publishes/sends stimulus and asserts on egress output or DLQ state
5. Tears everything down

### System test firmware (`system_test/`)

The firmware (`system_test_main.c`) is a stripped-down boot that:

- Initialises NVS, event loop, message pool, DLQ, device registry, Wi-Fi
- Loads pipeline config from NVS (`config_manager_get()`)
- Registers **all** real ingress, egress, filter, and transform modules
- Starts `pipeline_router`
- Emits serial sentinel `[SYSTEST] pipeline ready` when ready
- Emits `[SYSTEST] dlq:<n>` every second (for DLQ assertions)

### NVS config injection

```
  tests/system/common.sh : gen_nvs_image()
          │
          │  reads  tests/system/configs/ST0XX_*.json
          │  substitutes 10.0.0.1 → HOST_IP
          │
          ▼
  nvs_partition_gen.py ──► /tmp/st0XX_nvs.bin
          │
          ▼
  esptool.py flashes only the NVS partition (fast, ~2 s)
```

### `common.sh` helper functions

| Function | Purpose |
|----------|---------|
| `systest_setup <config.json>` | Gen NVS image, start firmware, wait for `[SYSTEST] pipeline ready` |
| `systest_teardown` | Stop firmware + broker + any helpers |
| `mqtt_publish <topic> <payload>` | Publish with `mosquitto_pub` |
| `mqtt_subscribe_bg <topic> <timeout>` | Subscribe in background, return temp file path |
| `mqtt_wait_result <file> <timeout>` | Block until file has content or timeout |
| `assert_dlq_count <n> <timeout>` | Poll serial log for `[SYSTEST] dlq:<n>` |
| `start_http_server <dir> <port>` | Serve `<dir>` via Python `http.server` |
| `start_tcp_listener <port>` | Start `socat` TCP listener, return recv-file path |
| `systest_pass <ID>` | Print green PASS, exit 0 |
| `systest_fail <ID> <reason>` | Print red FAIL + reason, exit 1 |

### How to run

```bash
# Build system test firmware only (no run)
./run_system_tests.sh

# Run all tests on a real device
./run_system_tests.sh --flash
./run_system_tests.sh --flash /dev/ttyUSB0

# Run a single test
./run_system_tests.sh --flash --test ST014

# List available test IDs
./run_system_tests.sh --list
```

The runner `tests/system/run_all.sh` iterates ST001–ST080, captures stdout+stderr of each
script, infers PASS / FAIL / SKIP from exit code and output, and prints a summary:

```
===========================================
  Results: 17 PASS  0 FAIL  2 SKIP
===========================================
```

---

## 4. System Test Network Flow Diagrams

All system test configs use `mqtt://10.0.0.1:1884` as the broker address in the NVS JSON.
`common.sh` substitutes `10.0.0.1` with the actual host IP at NVS generation time.

In all diagrams:
- **DLQ** = Dead-Letter Queue; messages blocked by a filter land here
- Solid arrows `──►` = message flows through
- Dashed arrows `- - ►` = message blocked / goes to DLQ
- `[stage]` = pipeline stage on the ESP32

---

### ST001 — MQTT Passthrough

**Pipeline:** `mqtt_sub` → *(no stages)* → `mqtt_pub`

**Asserts:** Message received on egress topic with original payload intact.

```
  Host                   MQTT Broker              ESP32-C6
  ┌──────┐   publish     ┌──────────┐  subscribe  ┌──────────────────┐
  │ pub  ├──────────────►│ gw/      │◄────────────┤  mqtt_sub        │
  │      │  {"value":42} │ st001/in │             │       │          │
  └──────┘               └──────────┘             │   (no stages)    │
                                                  │       │          │
  ┌──────┐   subscribe   ┌──────────┐  publish    │  mqtt_pub        │
  │ sub  │◄──────────────┤ gw/      │◄────────────┤                  │
  │      │  {"value":42} │ st001/out│             └──────────────────┘
  └──────┘               └──────────┘
  ASSERT: payload contains "42"
```

---

### ST002 — Range Filter: In-Range Pass

**Pipeline:** `mqtt_sub` → `range_check(field=value, min=0, max=100)` → `mqtt_pub`

**Asserts:** Value 42 passes the filter and reaches egress.

```
  Host                   Broker                   ESP32-C6
  ┌──────┐               ┌──────────┐             ┌──────────────────┐
  │ pub  ├──{"value":42}►│ st002/in │─────────────►  mqtt_sub        │
  └──────┘               └──────────┘             │       │          │
                                                  │  range_check     │
                                                  │  0 ≤ 42 ≤ 100   │
                                                  │    PASS ✓        │
                                                  │       │          │
  ┌──────┐               ┌──────────┐             │  mqtt_pub        │
  │ sub  │◄──{"value":42}┤ st002/out│◄────────────┤                  │
  └──────┘               └──────────┘             └──────────────────┘
  ASSERT: payload received with "42"
```

---

### ST003 — Range Filter: Out-of-Range Block

**Pipeline:** same ST002 config — `range_check(0–100)`

**Asserts:** Value 150 is blocked; egress receives nothing; DLQ count = 1.

```
  Host                   Broker                   ESP32-C6
  ┌──────┐               ┌──────────┐             ┌──────────────────┐
  │ pub  ├─{"value":150}►│ st002/in │─────────────►  mqtt_sub        │
  └──────┘               └──────────┘             │       │          │
                                                  │  range_check     │
                                                  │  150 > 100       │
                                                  │    BLOCK ✗       │
                                                  │       │          │
                         ┌──────────┐             │  mqtt_pub        │
  (no message)           │ st002/out│             │  (not reached)   │
                         └──────────┘             │       │          │
                                                  │      DLQ ─► [1]  │
                                                  └──────────────────┘
  ASSERT: egress topic silent for 6 s
  ASSERT: [SYSTEST] dlq:1 seen in serial
```

---

### ST004 — Deduplicate

**Pipeline:** `mqtt_sub` → `deduplicate(window_ms=5000)` → `mqtt_pub`

**Asserts:** First message passes; identical second message (within 5 s window) is blocked; DLQ = 1.

```
  ESP32-C6  (dedup window = 5 s)
  ┌─────────────────────────────────────────────────┐
  │  msg1 {"value":7} ──► deduplicate ──► mqtt_pub  │ ✓ PASS → egress
  │                           │                     │
  │  msg2 {"value":7} ──► deduplicate               │ ✗ BLOCK (same value within window)
  │                           │                     │
  │                          DLQ [1]                │
  └─────────────────────────────────────────────────┘
  ASSERT: exactly 1 egress message with "7"
  ASSERT: dlq:1
```

---

### ST005 — Rate Limit

**Pipeline:** `mqtt_sub` → `rate_limit(max_tokens=3, refill_ms=30000)` → `mqtt_pub`

**Asserts:** 5 messages sent; only 3 pass (token bucket starts full); 2 go to DLQ.

```
  Host sends 5 messages rapidly:
  seq=1 ──► [token bucket: 3→2] ──► egress   ✓
  seq=2 ──► [token bucket: 2→1] ──► egress   ✓
  seq=3 ──► [token bucket: 1→0] ──► egress   ✓
  seq=4 ──► [token bucket: 0  ] ──► DLQ      ✗
  seq=5 ──► [token bucket: 0  ] ──► DLQ      ✗
                                              refill after 30 s

  ASSERT: 3 egress messages received
  ASSERT: dlq:2
```

---

### ST006 — Topic Match

**Pipeline:** `mqtt_sub(gw/st006/src/+)` → `topic_match(pattern=gw/st006/src/pass)` → `mqtt_pub`

**Asserts:** Message on matching sub-topic passes; non-matching sub-topic is blocked.

```
  Host publishes to two topics:

  gw/st006/src/pass  {"value":1}
       │
       ▼
  ESP32: topic_match("gw/st006/src/pass")
       │  MATCH ✓
       ▼
  gw/st006/result  ◄── egress
  ASSERT: received "1"

  gw/st006/src/skip  {"value":2}
       │
       ▼
  ESP32: topic_match("gw/st006/src/pass")
       │  NO MATCH ✗
       ▼
  DLQ [1]
  ASSERT: no second egress message within 6 s
  ASSERT: dlq:1
```

---

### ST007 — Change Detection

**Pipeline:** `mqtt_sub` → `change_detect(field=value, delta=5.0)` → `mqtt_pub`

**Asserts:** Initial value and changes ≥ 5 pass; change < 5 is suppressed.

```
  msg1: {"value":10}   first msg always passes ──► egress ✓
  msg2: {"value":12}   |12-10|=2 < 5  BLOCKED ──► DLQ    ✗
  msg3: {"value":20}   |20-10|=10 ≥ 5 PASSES  ──► egress ✓

  ASSERT: exactly 2 egress messages
  ASSERT: dlq:1
```

---

### ST008 — Device Filter

**Pipeline:** `mqtt_sub(device_auth=true)` → `device_filter(device_ids=[dev_allowed])` → `mqtt_pub`

**Registered devices:** `dev_allowed`, `dev_other` (both auth: none)

**Asserts:** Message from `dev_allowed` passes; `dev_other` is blocked.

```
  Topic: gw/st008/dev/dev_allowed  {"temp":22}
  Device ID extracted from topic suffix: "dev_allowed"
       │
  device_filter: dev_allowed ∈ whitelist ──► egress ✓
  ASSERT: received "22"

  Topic: gw/st008/dev/dev_other  {"temp":25}
  Device ID: "dev_other"
       │
  device_filter: dev_other ∉ whitelist ──► DLQ ✗
  ASSERT: no second egress message
  ASSERT: dlq:1
```

---

### ST009 — JSON Field Mapping

**Pipeline:** `mqtt_sub` → `json_map(value→reading, drop raw)` → `mqtt_pub`

**Asserts:** Field `value` renamed to `reading`; field `raw` dropped.

```
  Input:   {"value":55, "raw":999}
               │
           json_map:
             "value" → "reading"
             "raw"   → (drop, empty to-field)
               │
  Output:  {"reading":55}

  ASSERT: output contains "reading" and "55"
  ASSERT: output does NOT contain "raw"
```

---

### ST010 — Unit Conversion

**Pipeline:** `mqtt_sub` → `unit_convert(field=celsius, m=1.8, b=32, label=fahrenheit)` → `mqtt_pub`

**Asserts:** `fahrenheit` field added with value = 1.8 × celsius + 32.

```
  Input:   {"celsius":0}
               │
           unit_convert: y = 1.8 × 0 + 32 = 32
               │
  Output:  {"celsius":0, "fahrenheit":32}

  ASSERT: output contains "fahrenheit" with value 32
```

---

### ST011 — Aggregate (Windowed)

**Pipeline:** `mqtt_sub` → `aggregate(field=value, window_count=3)` → `mqtt_pub`

**Asserts:** After 3 messages, one aggregate output (avg=20, count=3); first 2 go to DLQ as
accumulated intermediates.

```
  msg1: {"value":10}  ──► accumulate (count=1)   DLQ[1]
  msg2: {"value":20}  ──► accumulate (count=2)   DLQ[2]
  msg3: {"value":30}  ──► window full → emit:
                          {"avg":20,"min":10,"max":30,"count":3}  ──► egress ✓

  ASSERT: 1 egress message with "avg", "count", avg=20
  ASSERT: dlq:2
```

---

### ST012 — Metadata Enrichment

**Pipeline:** `mqtt_sub` → `enrich_metadata(timestamp=true, topic=true)` → `mqtt_pub`

**Asserts:** Outgoing payload has `timestamp_ms` and `topic` fields injected.

```
  Input:   {"value":1}
               │
           enrich_metadata:
             inject timestamp_ms (gateway uptime ms)
             inject topic = "gw/st012/in"
               │
  Output:  {"value":1, "timestamp_ms":12345, "topic":"gw/st012/in"}

  ASSERT: output contains "timestamp_ms" and "topic" and "gw/st012/in"
```

---

### ST013 — Protobuf Roundtrip (nanopb)

**Pipeline:** `mqtt_sub` → `nanopb_encode` → `nanopb_decode` → `mqtt_pub`

**Asserts:** JSON value survives encode→decode roundtrip. Skipped automatically if nanopb
schema configuration is not present.

```
  Input JSON:  {"value":7}
       │
   nanopb_encode  →  binary protobuf blob
       │
   nanopb_decode  →  JSON reconstructed
       │
  Output JSON: {"value":7}

  ASSERT: output contains "7"
  (SKIP if nanopb modules not configured — schema-specific)
```

---

### ST014 — Multi-Stage Pipeline

**Pipeline:** `mqtt_sub` → `range_check(0–200)` → `unit_convert(value×0.5→half)` → `json_map(half→reading)` → `mqtt_pub`

**Asserts:** In-range input passes all stages; out-of-range input blocked at first stage.

```
  Input: {"value":100}
       │
  range_check: 0≤100≤200  PASS ──►
       │
  unit_convert: half = 0.5 × 100 = 50  ──►
       │
  json_map: half → reading  ──►
       │
  Output: {"value":100, "reading":50}   egress ✓
  ASSERT: output contains "reading" with value 50

  ─────────────────────────────────────────
  Input: {"value":300}
       │
  range_check: 300>200  BLOCK ──► DLQ ✗
  ASSERT: no second egress message within 6 s
```

---

### ST015 — Multiple Independent Pipelines

**Two pipelines running concurrently:**
- **Pipe 1:** `mqtt_sub(pipe1/in)` → *(no stages)* → `mqtt_pub(pipe1/out)`
- **Pipe 2:** `mqtt_sub(pipe2/in)` → `range_check(0–100)` → `mqtt_pub(pipe2/out)`

**Asserts:** Both pipelines deliver independent results; out-of-range input to pipe 2 is blocked.

```
  Host                              ESP32-C6
  ┌──────────────────────────────────────────────────────┐
  │  gw/st015/pipe1/in ──► [Pipe 1: passthrough]         │
  │  {"pipe":1,"value":10}         ──► gw/st015/pipe1/out│
  │                                                      │
  │  gw/st015/pipe2/in ──► [Pipe 2: range_check 0-100]   │
  │  {"pipe":2,"value":50}  PASS   ──► gw/st015/pipe2/out│
  │  {"pipe":2,"value":200} BLOCK  ──► DLQ               │
  └──────────────────────────────────────────────────────┘
  ASSERT: pipe1/out receives message with "pipe"
  ASSERT: pipe2/out receives {"value":50}
  ASSERT: no egress on pipe2/out for value=200
```

---

### ST016 — HTTP Ingress (Inbound POST) ⚠ Real Device Only

**Pipeline:** `http_listen(port=8080, path=/data)` → *(no stages)* → `mqtt_pub`

**Asserts:** An HTTP POST from the host reaches the device and the payload appears on MQTT.

> Requires `--flash` mode (inbound HTTP to the device requires LAN reachability).

```
  Host machine                        ESP32-C6 (real device, LAN)
  ┌────────────────────────┐          ┌───────────────────────────┐
  │  curl -X POST          │  HTTP    │  http_listen              │
  │  http://<DEVICE_IP>:   │─────────►│  port=8080, path=/data    │
  │  8080/data             │          │         │                 │
  │  '{"value":42}'        │          │    (no stages)            │
  └────────────────────────┘          │         │                 │
                                      │    mqtt_pub               │
  ┌────────────────────────┐  MQTT    │         │                 │
  │  mosquitto_sub         │◄─────────┤   Broker(local)           │
  │  -t gw/st016/out       │          └───────────────────────────┘
  └────────────────────────┘
  ASSERT: MQTT egress contains "42"
```

---

### ST017 — TCP Ingress (Inbound TCP) ⚠ Real Device Only

**Pipeline:** `tcp_listen(port=9000)` → *(no stages)* → `mqtt_pub`

**Asserts:** Raw TCP data sent to device port 9000 appears on MQTT egress.

> Requires `--flash` mode (inbound TCP to the device requires LAN reachability).

```
  Host machine                        ESP32-C6 (real device, LAN)
  ┌────────────────────────┐          ┌───────────────────────────┐
  │  echo '{"value":77}'   │  TCP     │  tcp_listen               │
  │  | nc <DEVICE_IP> 9000 │─────────►│  port=9000                │
  └────────────────────────┘          │         │                 │
                                      │    (no stages)            │
                                      │         │                 │
  ┌────────────────────────┐  MQTT    │    mqtt_pub               │
  │  mosquitto_sub         │◄─────────┤         │                 │
  │  -t gw/st017/out       │          │   Broker(local)           │
  └────────────────────────┘          └───────────────────────────┘
  ASSERT: MQTT egress contains "77"
```

---

### ST018 — HTTP Pull (Periodic GET) ⚠ Real Device Only

**Pipeline:** `http_pull(url=http://10.0.0.1:8080/data.json, interval_ms=2000)` → `mqtt_pub`

**Asserts:** Device periodically GETs a JSON file served by the host; payload appears on MQTT.

> Requires `--flash` mode (device must reach host HTTP server over LAN).

```
  Host machine                        ESP32-C6 (real device, LAN)
  ┌────────────────────────────────┐  ┌───────────────────────────┐
  │  python3 -m http.server 8080   │  │  http_pull                │
  │  serving /tmp/st018_http/      │◄─┤  GET http://10.0.0.1:8080 │
  │  data.json:                    │  │  /data.json               │
  │  {"value":88,"source":         │  │  every 2000 ms            │
  │   "http_pull"}                 │  │         │                 │
  └────────────────────────────────┘  │    (no stages)            │
                                      │         │                 │
  ┌────────────────────────┐  MQTT    │    mqtt_pub               │
  │  mosquitto_sub         │◄─────────┤         │                 │
  │  -t gw/st018/out       │          │   Broker(local)           │
  └────────────────────────┘          └───────────────────────────┘
  ASSERT: MQTT egress contains "88"
```

---

### ST019 — TCP Egress (Outbound TCP) ⚠ Real Device Only

**Pipeline:** `mqtt_sub` → *(no stages)* → `tcp_send(host=10.0.0.1, port=9001)`

**Asserts:** MQTT message received by device is forwarded over TCP to host listener.

> Requires `--flash` mode (host TCP listener must be reachable from device over LAN).

```
  Host machine                        ESP32-C6 (real device, LAN)
  ┌────────────────────────┐          ┌───────────────────────────┐
  │  mosquitto_pub         │  MQTT    │  mqtt_sub                 │
  │  -t gw/st019/in        │─────────►│  gw/st019/in              │
  │  '{"value":33}'        │  Broker  │         │                 │
  └────────────────────────┘          │    (no stages)            │
                                      │         │                 │
  ┌────────────────────────┐  TCP     │    tcp_send               │
  │  socat TCP-LISTEN:9001 │◄─────────┤  10.0.0.1:9001            │
  │  (host listener)       │          └───────────────────────────┘
  └────────────────────────┘
  ASSERT: TCP recv file contains "33"
```

---

### ST020 — TinyML Inference

**Pipeline:** `mqtt_sub` → `tinyml_inference(model=tflite_model)` → `mqtt_pub`

**Asserts:** Inference output contains model prediction field. Skips if model partition image not present.

---

### ST021 — MQTT Listen (Embedded Broker)

**Pipeline:** `mqtt_listen(port=1883)` → *(no stages)* → `mqtt_pub`

**Asserts:** Client connects to gateway's embedded MQTT broker and published data reaches MQTT egress.

---

### ST022–ST023 — OTA Security

| Test | What It Verifies |
|------|-----------------|
| ST022 | Config OTA: HMAC-authenticated config update accepted, pipeline reloads |
| ST023 | Model OTA: chunked TFLite transfer with SHA-256 + HMAC verification |

---

### ST024–ST031 — Ingress Authentication (Basic)

| Test | Protocol | Auth Method | What It Verifies |
|------|----------|------------|-----------------|
| ST024 | HTTP | Bearer token | `Authorization: Bearer id:token` accepted |
| ST025 | HTTP | Basic auth | `Authorization: Basic base64(id:psk)` accepted |
| ST026 | HTTP | X-Token header | Custom header token auth accepted |
| ST027 | HTTP | Invalid creds | Bad credentials rejected (401/403) |
| ST028 | HTTP | Missing headers | No auth headers → rejected |
| ST029 | TCP | Valid token | JSON auth frame `{"id":"...","token":"..."}` accepted |
| ST030 | TCP | Invalid token | Bad token rejected, connection closed |
| ST031 | MQTT | Username/password | MQTT 3.1.1 username/password auth |

---

### ST032–ST034 — Ingress Authentication (HMAC)

| Test | Protocol | What It Verifies |
|------|----------|-----------------|
| ST032 | HTTP | HMAC-signed request headers (X-Device-Signature) |
| ST033 | TCP | HMAC-signed JSON auth frame |
| ST034 | MQTT | Enhanced Auth challenge-response (IOTGW-HMAC-SHA256) |

---

### ST035–ST041 — Egress & Signed Egress

| Test | Egress Module | What It Verifies |
|------|---------------|-----------------|
| ST035 | mqtt_pub | Basic MQTT publish egress |
| ST036 | http_send | Plain HTTP egress |
| ST037 | https_post | HTTPS POST egress with auth header |
| ST038 | mqtt_pub | sign_payload → MQTT publish, ECDSA verified on host |
| ST039 | http_send | sign_payload → HTTP POST, ECDSA verified on host |
| ST040 | https_post | sign_payload → HTTPS POST + auth header, ECDSA verified |
| ST041 | tcp_send | sign_payload → TCP socket, ECDSA verified on host |

---

### ST042–ST047 — Cloud Egress

| Test | Cloud | What It Verifies |
|------|-------|-----------------|
| ST042 | AWS IoT | HTTPS egress to mock AWS IoT endpoint |
| ST043 | AWS IoT | mTLS with device certificate |
| ST044 | Azure IoT | SAS token auth to mock Azure IoT Hub |
| ST045 | GCP WIF | X.509 cert-based auth to mock Cloud Run |
| ST046 | GCP WIF | ATECC-backed certificate for GCP auth |
| ST047 | AWS IoT | Invalid endpoint rejection |

---

### ST048–ST050 — Credential Encryption

| Test | What It Verifies |
|------|-----------------|
| ST048 | HTTP auth using ATECC hardware slot (slot 4) |
| ST049 | Credential encryption via hardware AES-GCM (slot 6) |
| ST050 | Credential encryption via serial CLI `crypto encrypt` |

---

### ST051–ST061 — Advanced Auth & TLS

| Test | What It Verifies |
|------|-----------------|
| ST051 | MQTT username/password auth |
| ST052 | MQTT over TLS |
| ST053 | MQTT mutual TLS (mTLS) |
| ST054 | HTTP send egress with auth header |
| ST055 | HTTP pull ingress with auth |
| ST056 | HTTPS pull with TLS verification |
| ST057 | HTTPS POST with mTLS |
| ST058 | Credential encryption with auth pipeline |
| ST059 | mqtt_sub with username/password auth to upstream broker |
| ST060 | HTTP auth with username/password |
| ST061 | HTTP auth username/password rejection |

---

### ST062–ST063 — OTA Rejection

| Test | What It Verifies |
|------|-----------------|
| ST062 | Config OTA: invalid HMAC rejected, config unchanged |
| ST063 | Model OTA: invalid HMAC rejected, model partition unchanged |

---

### ST064 — BLE Ingress

| Test | What It Verifies |
|------|-----------------|
| ST064 | BLE scan: RuuviTag DF5 → range_check → mqtt_pub (requires `RUUVI_MAC`) |

---

### ST065–ST068 — WiFi Provisioning CLI

| Test | What It Verifies |
|------|-----------------|
| ST065 | WiFi CLI basic: `wifi scan`, `wifi get` commands |
| ST066 | WiFi set with UNLOCKED credentials (no HMAC needed) |
| ST067 | WiFi set with LOCKED credentials — invalid HMAC rejected |
| ST068 | WiFi set with LOCKED credentials — valid HMAC accepted |

ST067 and ST068 require `tests/system/.wifi_prov_key` (hex ATECC slot 15 key).

---

### ST069–ST072 — Firmware OTA

| Test | What It Verifies |
|------|-----------------|
| ST069 | Firmware OTA: valid ECDSA-signed image accepted, device reboots |
| ST070 | Firmware OTA: unsigned image rejected |
| ST071 | Firmware OTA: image signed with wrong key rejected |
| ST072 | Firmware OTA: invalid URL rejected gracefully |

ST069–ST072 require `tests/system/.ota_sign_privkey` (ECDSA P-256 PEM).

---

### ST073–ST074 — MTConnect

| Test | What It Verifies |
|------|-----------------|
| ST073 | MTConnect ingress: XML SHDR data parsed to JSON via mqtt_pub |
| ST074 | MTConnect ingress: condition/event data types |

---

### ST075–ST080 — VPN / WireGuard

| Test | What It Verifies |
|------|-----------------|
| ST075 | VPN CLI: `vpn status` with no wireguard config → `state: disabled`, `configured: no`; `vpn start` rejected; `vpn stop` succeeds |
| ST076 | VPN CLI: `vpn status` with wireguard config (unreachable peer) → `configured: yes`, correct peer endpoint; pipeline starts after connect timeout |
| ST077 | VPN disabled: wireguard section with `enabled: false` → VPN disabled log, pipeline operates normally |
| ST078 | VPN no section: no wireguard key in config → "No 'wireguard' section" log, pipeline starts without delay |
| ST079 | VPN bad config: wireguard section missing `private_key` → VPN init fails gracefully, pipeline starts normally |
| ST080 | VPN OTA reload: config OTA pushes wireguard section to device with no prior VPN → VPN reload triggered, pipeline hot-reloads |

ST075–ST076 require serial console access (`--flash` mode).
ST080 requires `tests/system/.config_hmac_key` (ATECC slot 1 HMAC key).

---

## 5. Environment Variables Reference

### `run_system_tests.sh` and `run_all.sh`

| Variable | Default | Description |
|----------|---------|-------------|
| `RUN_MODE` | `flash` | Set by `run_system_tests.sh`; read by every test |
| `DEVICE_PORT` | `/dev/ttyUSB0` or `$IDF_PORT` | Serial port for flash mode |
| `MQTT_PORT` | `1884` | Port used by host-side `mosquitto_pub/sub` |
| `HTTP_SERVER_PORT` | `8080` | Port for Python HTTP server (ST018) |
| `TCP_LISTENER_PORT` | `9001` | Port for socat TCP listener (ST019) |
| `DEVICE_IP` | *(auto-detected)* | Device LAN IP (ST016/ST017); auto-extracted from serial log |
| `DEBUG` | `0` | Debug level: `0`=off, `1`=debug logging, `2`=full bash tracing |
| `IDF_PATH` | *(auto-detected)* | ESP-IDF install path |

---

## 6. Prerequisites

### Unit tests

| Tool | Install |
|------|---------|
| ESP-IDF v5.3+ | `$HOME/.espressif/v5.5.3/esp-idf/export.sh` |
| Python 3 | system |

### System tests — all modes

| Tool | Install |
|------|---------|
| `mosquitto` | `apt install mosquitto` |
| `mosquitto_pub` / `mosquitto_sub` | `apt install mosquitto-clients` |
| `nvs_partition_gen.py` | Bundled with ESP-IDF |
| `esptool.py` | Bundled with ESP-IDF |

### System tests — flash mode (ST016–ST019)

| Tool | Install |
|------|---------|
| `curl` | `apt install curl` |
| `nc` (netcat) | `apt install netcat-openbsd` |
| `socat` | `apt install socat` |
| `python3 -m http.server` | Bundled with Python 3 |

---

## 7. Troubleshooting

### Unit tests

**`idf.py: command not found`**
Source ESP-IDF first: `. $HOME/.espressif/v5.5.3/esp-idf/export.sh`

**`TEST_ASSERT_EQUAL(ESP_OK, msg_pool_init())` FAIL repeatedly**
NVS may be corrupt from a previous run. The config_manager test erases NVS at the start; for other tests, re-flash with `idf.py erase-flash && idf.py flash`.

### System tests

**`[SYSTEST] pipeline ready` never appears**
- Check Wi-Fi credentials: create `tests/system/.wifi_credentials` with `WIFI_SSID=...` and `WIFI_PASS=...` (auto-injected into every NVS image), or set compile-time fallback in `system_test/sdkconfig.defaults` (`CONFIG_ESP_WIFI_SSID`).
- NVS image may be corrupt; check that `nvs_partition_gen.py` output is non-empty.
- If `.wifi_prov_key` exists and HMAC verification fails at boot, the device clears credentials and stays disconnected. Check serial log for "WiFi HMAC verification FAILED".

**All system tests SKIP**
`RUN_MODE` is not exported. Run via `./run_system_tests.sh --flash` rather than calling `run_all.sh` directly.

**ST013 always SKIP**
nanopb encode/decode requires a schema (`.proto` + generated `.pb.c/.pb.h` in `proto/`). Without schema-specific configuration the modules start but produce no output.

**ST016/ST017/ST018/ST019 require a real device on the local network**
These tests require network reachability between the host and the device. Run with `--flash` and a physical device on the local network.

**`mosquitto: address already in use`**
A previous test left a broker running. Kill it: `pkill mosquitto` then retry.

**DLQ assertion times out (`assert_dlq_count` fails)**
The `[SYSTEST] dlq:<n>` line is emitted every second. If the serial log file is stale or `socat` closed the serial pipe, `common.sh` will time out. Check the serial log directly: `tail -f /tmp/systest_*/serial.log`.
