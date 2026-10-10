# System Test Suite — Running Instructions

This document explains how to run the IoT Edge Gateway system test suite. Unlike
the unit tests (which use mocks), these tests exercise **real ingress, egress,
filter, and transform modules** end-to-end over a local network.

---

## Table of Contents

1. [How it works](#1-how-it-works)
2. [Prerequisites](#2-prerequisites)
3. [One-time setup](#3-one-time-setup)
4. [Running tests on a real device](#4-running-tests-on-a-real-device)
5. [Running a single test](#5-running-a-single-test)
6. [Test reference](#6-test-reference)
7. [Environment variables](#7-environment-variables)
8. [Troubleshooting](#8-troubleshooting)

---

## 1. How it works

```
Host machine                           Simulated/real ESP32-C6
─────────────────────────────          ─────────────────────────────────
Mosquitto broker (port 1884)  <──────> mqtt_sub ingress
                               <──────> mqtt_pub egress
Test script (mosquitto_pub)   ──────>  pipeline
Test script (mosquitto_sub)   <──────  pipeline
```

Each test:

1. **Generates a scenario-specific NVS partition image** containing the pipeline
   JSON config (using `nvs_partition_gen.py` from ESP-IDF).
2. Flashes only the 24 KB NVS partition (`esptool.py write_flash`) without
   reflashing the full firmware.
3. Waits for the serial sentinel `[SYSTEST] pipeline ready`.
4. Publishes test messages via `mosquitto_pub`, subscribes for responses via
   `mosquitto_sub`, and asserts payload contents and DLQ counts.
5. Tears down all background processes (broker, HTTP server, etc.).

All MQTT traffic uses a **local Mosquitto broker** on your host machine (never
a public broker).

---

## 2. Prerequisites

### All modes

| Tool | Install |
|------|---------|
| ESP-IDF v5.4+ | [ESP-IDF get started](https://docs.espressif.com/projects/esp-idf/en/latest/esp32c6/get-started/) |
| `mosquitto` | `sudo apt install mosquitto mosquitto-clients` |
| `python3` | pre-installed on most systems |
| `socat` | `sudo apt install socat` (needed for ST019) |

### Real device mode (`--flash`)

| Tool | Install |
|------|---------|
| `nc` (netcat) | `sudo apt install netcat-openbsd` (needed for ST017) |
| `curl` | `sudo apt install curl` (needed for ST016) |

### Verify your tools

```bash
mosquitto --version
mosquitto_pub --version
mosquitto_sub --version
python3 --version
socat -V
nc -h          # device only
curl --version # device only
```

---

## 3. One-time setup

### 3.1 Source ESP-IDF

```bash
. $HOME/.espressif/v5.5.3/esp-idf/export.sh
# or wherever you installed ESP-IDF
```

`run_system_tests.sh` will attempt to source it automatically from
`$HOME/.espressif/esp-idf` or `../esp-idf` relative to the repo root, but
sourcing it manually first is recommended.

### 3.2 Build the system test firmware

The test runner does this automatically, but you can also build manually:

```bash
cd system_test
idf.py set-target esp32c6   # only needed once
idf.py build
cd ..
```

The resulting firmware is at `system_test/build/iot_edge_gateway_systest.bin`.

---

## 4. Running tests on a real device

### 4.1 Connect your ESP32-C6 board

Plug in via USB. Identify the port:

```bash
ls /dev/ttyUSB* /dev/ttyACM*
# or on macOS:
ls /dev/cu.usbserial*
```

### 4.2 Configure credentials

Credentials are stored **per-device** under `tests/system/devices/<shortname>/`.
The default shortname is `default`.

#### First-time setup (single device)

Run the scaffolding helper once:

```bash
./tests/system/scripts/init_device.sh default
```

If you already have legacy flat dotfiles (e.g. `tests/system/.wifi_credentials`)
from a previous setup, this command moves them into `devices/default/`
automatically.

Then create `tests/system/devices/default/.wifi_credentials`:

```
WIFI_SSID=YourSSID
WIFI_PASS=YourPassword
```

WiFi credentials are **automatically injected** into every NVS image generated
by the test suite. If `.wifi_prov_key` also exists in the device directory
(hex ATECC slot 15 key), an HMAC is computed and stored alongside the
credentials for boot-time verification.

**Fallback:** If `.wifi_credentials` does not exist, the firmware falls back to
compile-time credentials in `system_test/sdkconfig.defaults`:

```
CONFIG_ESP_WIFI_SSID="YourSSID"
CONFIG_ESP_WIFI_PASSWORD="YourPassword"
```

Then rebuild: `cd system_test && idf.py build`.

#### Using multiple devices

Each physical board has its own directory under `tests/system/devices/`:

```
tests/system/devices/
├── default/         ← first board
│   ├── .wifi_credentials
│   ├── .psk_key
│   └── ...
└── bench2/          ← second board
    ├── .wifi_credentials
    ├── .psk_key
    └── ...
```

Scaffold a second device:

```bash
./tests/system/scripts/init_device.sh bench2
# Then populate tests/system/devices/bench2/ with that board's keys
```

Run tests against a specific device:

```bash
./run_system_tests.sh --flash /dev/ttyACM1 --device bench2
./run_system_tests_docker.sh --device bench2 --flash
```

Or via environment variable:

```bash
DEVICE_SHORTNAME=bench2 ./run_system_tests.sh --flash /dev/ttyACM1
```

### 4.3 Run all tests

```bash
./run_system_tests.sh --flash /dev/ttyUSB0
```

Replace `/dev/ttyUSB0` with your actual port. The runner will:

1. Flash the full system test firmware once.
2. For each test, flash **only the 24 KB NVS partition** with the scenario config
   (takes ~2 s), then monitor serial output.

```bash
# If your port is set in IDF_PORT, you can omit it:
export IDF_PORT=/dev/ttyUSB0
./run_system_tests.sh --flash
```

### 4.4 Real-device-only tests (ST016, ST017)

These tests require knowing the device's IP address. The test scripts attempt to
extract it from the serial log. If that fails, set it manually:

```bash
export DEVICE_IP=192.168.1.42
./run_system_tests.sh --flash --test ST016
```

---

## 5. Running a single test

Any test can be run in isolation. The test script is completely self-contained:
it starts all required services and tears them down on exit.

### Via the top-level runner

```bash
./run_system_tests.sh --flash /dev/ttyUSB0 --test ST011

# Run multiple specific tests
./run_system_tests.sh --flash /dev/ttyUSB0 --test ST001 ST005 ST051

# Skip firmware rebuild (reuse last build)
./run_system_tests.sh --skip-build --flash /dev/ttyUSB0 --test ST011

# Enable debug logging
./run_system_tests.sh --debug --flash /dev/ttyUSB0 --test ST011
```

### Directly (after exporting env)

```bash
. $HOME/.espressif/v5.5.3/esp-idf/export.sh
export RUN_MODE=flash
export DEVICE_PORT=/dev/ttyUSB0
export MQTT_PORT=1884

bash tests/system/ST009_json_map.sh
```

### List all available test IDs

```bash
./run_system_tests.sh --list
```

---

## 6. Test reference

### Pipeline & Module Tests (ST001–ST020)

| ID | Ingress | Stages | Egress |
|----|---------|--------|--------|
| ST001 | `mqtt_sub` | — | `mqtt_pub` |
| ST002 | `mqtt_sub` | `range_check` (pass) | `mqtt_pub` |
| ST003 | `mqtt_sub` | `range_check` (block) | `mqtt_pub` |
| ST004 | `mqtt_sub` | `deduplicate` | `mqtt_pub` |
| ST005 | `mqtt_sub` | `rate_limit` | `mqtt_pub` |
| ST006 | `mqtt_sub` (wildcard) | `topic_match` | `mqtt_pub` |
| ST007 | `mqtt_sub` | `change_detect` | `mqtt_pub` |
| ST008 | `mqtt_sub` (device_auth) | `device_filter` | `mqtt_pub` |
| ST009 | `mqtt_sub` | `json_map` | `mqtt_pub` |
| ST010 | `mqtt_sub` | `unit_convert` | `mqtt_pub` |
| ST011 | `mqtt_sub` | `aggregate` (window=3) | `mqtt_pub` |
| ST012 | `mqtt_sub` | `enrich_metadata` | `mqtt_pub` |
| ST013 | `mqtt_sub` | `nanopb_encode` → `nanopb_decode` | `mqtt_pub` |
| ST014 | `mqtt_sub` | `range_check` → `unit_convert` → `json_map` | `mqtt_pub` |
| ST015 | `mqtt_sub` ×2 | per-pipeline | `mqtt_pub` ×2 |
| ST016 | `http_listen` | — | `mqtt_pub` |
| ST017 | `tcp_listen` | — | `mqtt_pub` |
| ST018 | `http_pull` | — | `mqtt_pub` |
| ST019 | `mqtt_sub` | — | `tcp_send` |
| ST020 | `mqtt_sub` | `tinyml_inference` (partition `tflite_model`) | `mqtt_pub` |

### Embedded Broker & OTA (ST021–ST023)

| ID | Description |
|----|-------------|
| ST021 | `mqtt_listen` embedded broker ingress → `mqtt_pub` |
| ST022 | Config OTA: HMAC-authenticated config update, pipeline reloads |
| ST023 | Model OTA: chunked TFLite transfer with SHA-256 + HMAC verification |

### Ingress Authentication — Basic (ST024–ST031)

| ID | Protocol | Auth Method |
|----|----------|------------|
| ST024 | HTTP | Bearer token |
| ST025 | HTTP | Basic auth |
| ST026 | HTTP | X-Token header |
| ST027 | HTTP | Invalid credentials (rejected) |
| ST028 | HTTP | Missing auth headers (rejected) |
| ST029 | TCP | Valid token auth frame |
| ST030 | TCP | Invalid token (rejected) |
| ST031 | MQTT | Username/password |

### Ingress Authentication — HMAC (ST032–ST034)

| ID | Protocol | Auth Method |
|----|----------|------------|
| ST032 | HTTP | HMAC-signed request (X-Device-Signature) |
| ST033 | TCP | HMAC-signed JSON auth frame |
| ST034 | MQTT | Enhanced Auth (IOTGW-HMAC-SHA256) |

### Egress Tests (ST035–ST037)

| ID | Egress Module | Description |
|----|---------------|-------------|
| ST035 | `mqtt_pub` | Basic MQTT publish egress |
| ST036 | `http_send` | Plain HTTP egress |
| ST037 | `https_post` | HTTPS POST with auth header |

### Signed Egress (ST038–ST041)

| ID | Egress Module | Description |
|----|---------------|-------------|
| ST038 | `mqtt_pub` | sign_payload → MQTT, ECDSA verified on host |
| ST039 | `http_send` | sign_payload → HTTP POST, ECDSA verified |
| ST040 | `https_post` | sign_payload → HTTPS POST, ECDSA verified |
| ST041 | `tcp_send` | sign_payload → TCP, ECDSA verified on host |

### Cloud Egress (ST042–ST047)

| ID | Cloud | Description |
|----|-------|-------------|
| ST042 | AWS IoT | HTTPS egress to mock AWS IoT endpoint |
| ST043 | AWS IoT | mTLS with device certificate |
| ST044 | Azure IoT | SAS token auth to mock Azure IoT Hub |
| ST045 | GCP WIF | X.509 cert-based auth to mock Cloud Run |
| ST046 | GCP WIF | ATECC-backed certificate for GCP auth |
| ST047 | AWS IoT | Invalid endpoint rejection |

### Credential Encryption (ST048–ST050)

| ID | Description |
|----|-------------|
| ST048 | HTTP auth using ATECC hardware slot (slot 4) |
| ST049 | Credential encryption via hardware AES-GCM (slot 6) |
| ST050 | Credential encryption via serial CLI `crypto encrypt` |

### Advanced Auth & TLS (ST051–ST061)

| ID | Description |
|----|-------------|
| ST051 | MQTT username/password auth |
| ST052 | MQTT over TLS |
| ST053 | MQTT mutual TLS (mTLS) |
| ST054 | HTTP send egress with auth header |
| ST055 | HTTP pull ingress with auth |
| ST056 | HTTPS pull with TLS verification |
| ST057 | HTTPS POST with mTLS |
| ST058 | Credential encryption with auth pipeline |
| ST059 | mqtt_sub with userpass catch-all device attribution (anonymous broker) |
| ST060 | HTTP auth with username/password |
| ST061 | HTTP auth username/password rejection |

### OTA Rejection (ST062–ST063)

| ID | Description |
|----|-------------|
| ST062 | Config OTA: invalid HMAC rejected, config unchanged |
| ST063 | Model OTA: invalid HMAC rejected, model partition unchanged |

### BLE Ingress (ST064)

| ID | Description |
|----|-------------|
| ST064 | BLE scan: RuuviTag DF5 → range_check → mqtt_pub (requires `RUUVI_MAC` env var) |

### WiFi Provisioning CLI (ST065–ST068)

| ID | Description |
|----|-------------|
| ST065 | WiFi CLI basic: `wifi scan`, `wifi get` commands |
| ST066 | WiFi set with UNLOCKED credentials (no HMAC needed) |
| ST067 | WiFi set with LOCKED credentials — invalid HMAC rejected |
| ST068 | WiFi set with LOCKED credentials — valid HMAC accepted |

### Firmware OTA (ST069–ST072)

| ID | Description |
|----|-------------|
| ST069 | Firmware OTA: valid ECDSA-signed firmware accepted (requires `.ota_sign_privkey`) |
| ST070 | Firmware OTA: unsigned firmware rejected |
| ST071 | Firmware OTA: wrong ECDSA signature rejected |
| ST072 | Firmware OTA: bad download URL rejected |

### MTConnect (ST073–ST074)

| ID | Description |
|----|-------------|
| ST073 | MTConnect Current request ingress → mqtt_pub |
| ST074 | MTConnect Sample request ingress → mqtt_pub |

### VPN / WireGuard (ST075–ST081)

| ID | Description |
|----|-------------|
| ST075 | VPN CLI: `vpn status/start/stop` with no wireguard config (all commands respond correctly) |
| ST076 | VPN CLI: configured with unreachable peer; verifies `configured: yes`, pipeline starts after connect timeout |
| ST077 | VPN disabled: wireguard section with `enabled:false` — VPN skipped, pipeline operates normally |
| ST078 | VPN absent: no wireguard section in config — VPN disabled log, pipeline operates normally |
| ST079 | VPN bad config: missing `private_key` — init fails gracefully, pipeline operates normally |
| ST080 | VPN OTA reload: config OTA pushes wireguard section, verifies VPN reload triggered and pipeline hot-reloads (requires `.config_hmac_key`) |
| ST081 | VPN tunnel UP: real WireGuard connection to Docker server; verifies tunnel handshake, CLI status, server-side peer check, pipeline passthrough (requires `docker` + `wireguard-tools`) |

---

**What each test asserts (ST001–ST020):**

- **ST001** — Payload received at egress unchanged.
- **ST002** — In-range value (`42`) reaches egress.
- **ST003** — Out-of-range value (`150`) is blocked; DLQ count = 1.
- **ST004** — First message passes; identical duplicate is suppressed; DLQ count = 1.
- **ST005** — 5 messages sent; only 3 (the token bucket) reach egress; DLQ count = 2.
- **ST006** — Topic matching pattern passes; non-matching topic goes to DLQ.
- **ST007** — Value within deadband is suppressed; value exceeding deadband passes.
- **ST008** — Whitelisted device ID passes; non-whitelisted device is filtered.
- **ST009** — Field `value` renamed to `reading`; field `raw` dropped.
- **ST010** — `celsius=0` converted to `fahrenheit=32`.
- **ST011** — First 2 of 3 messages accumulate (DLQ=2); 3rd emits `{avg, min, max, count}`.
- **ST012** — Output contains injected `timestamp_ms` and `topic` fields.
- **ST013** — Protobuf encode+decode roundtrip; original value preserved. *(Requires proto schema — auto-skips if not configured.)*
- **ST014** — Multi-stage: range gate → halve value → rename field → verify `reading=50`.
- **ST015** — Two concurrent pipelines operate independently; pipeline 2 filter still works.
- **ST016** — HTTP POST to device → message appears at MQTT egress.
- **ST017** — TCP send to device → message appears at MQTT egress.
- **ST018** — Device polls local HTTP server → message appears at MQTT egress.
- **ST019** — MQTT ingress → TCP data received at host socat listener.
- **ST020** — MQTT ingress → TinyML inference (model from `tflite_model` partition) → MQTT egress. *(SKIP if model partition image not present; generate with `scripts/gen_minimal_model.py` and `scripts/build_model_partition.sh`.)*

**What each test asserts (ST065–ST081):**

- **ST065** — `wifi get` reports factory state (no SSID, unlocked); `wifi scan` runs; `wifi clear` succeeds as no-op.
- **ST066** — `wifi set` writes SSID/password on UNLOCKED device; `wifi get` reflects new credentials.
- **ST067** — `wifi set` rejected on LOCKED device with invalid HMAC.
- **ST068** — `wifi set` accepted on LOCKED device with valid HMAC; credentials updated.
- **ST069** — Firmware OTA: valid ECDSA-signed binary downloaded and verified. *(SKIP if `.ota_sign_privkey` missing.)*
- **ST070** — Firmware OTA: unsigned binary rejected with error.
- **ST071** — Firmware OTA: binary with wrong ECDSA signature rejected.
- **ST072** — Firmware OTA: unreachable URL produces download error.
- **ST073** — MTConnect Current request ingress; data arrives at MQTT egress.
- **ST074** — MTConnect Sample request ingress; data arrives at MQTT egress.
- **ST075** — VPN CLI: `vpn status` shows `disabled`/`configured: no`; `vpn start` rejected; `vpn stop` succeeds.
- **ST076** — VPN configured with unreachable peer (192.0.2.1); `vpn status` shows `configured: yes`; pipeline starts after VPN connect timeout.
- **ST077** — WireGuard `enabled:false`; serial confirms VPN disabled; `vpn status` shows `disabled`; pipeline works normally.
- **ST078** — No wireguard section; serial confirms no VPN; pipeline starts without delay.
- **ST079** — Invalid wireguard config (missing `private_key`); VPN init fails gracefully; pipeline starts normally.
- **ST080** — Config OTA injects wireguard section; serial shows VPN reload; pipeline hot-reloads. *(SKIP if `.config_hmac_key` missing.)*
- **ST081** — Real WireGuard tunnel: Docker server with fresh keypairs; device connects, tunnel UP confirmed on serial + CLI + server-side `wg show`; pipeline passthrough verified. *(SKIP if `docker` or `wg` not available.)*

---

## 7. Environment variables

All variables have sensible defaults and can be overridden before calling
`run_system_tests.sh` or any individual test script.

| Variable | Default | Description |
|----------|---------|-------------|
| `RUN_MODE` | `flash` | Must be `flash` |
| `MQTT_PORT` | `1884` | Local Mosquitto port |
| `DEVICE_PORT` | `/dev/ttyUSB0` | Serial port (flash mode) |
| `DEVICE_SHORTNAME` | `default` | Device credential dir under `tests/system/devices/`; also set via `--device` |
| `DEVICE_IP` | *(auto)* | Device IP (ST016/ST017 only); auto-extracted from serial log |
| `DEBUG` | `0` | Debug level: `0`=off, `1`=debug logging, `2`=full bash tracing |
| `HTTP_SERVER_PORT` | `8080` | Port for ST018 HTTP server |
| `TCP_LISTENER_PORT` | `9001` | Port for ST019 TCP listener |
| `IDF_TARGET` | `esp32c6` | Chip target for firmware build |
| `IDF_PATH` | *(auto-sourced)* | Path to your ESP-IDF installation |

### Example: run with a different MQTT port

```bash
MQTT_PORT=1885 ./run_system_tests.sh --flash /dev/ttyUSB0
```

---

## 8. Troubleshooting

### "IDF_PATH not set"

Source ESP-IDF before running:

```bash
. $HOME/.espressif/v5.5.3/esp-idf/export.sh
```

The runner auto-sources from `$HOME/.espressif/esp-idf` or `../esp-idf` but
may not find your installation if it's in a non-standard path.

---

### "Failed to start Mosquitto (port 1884 already in use)"

Another Mosquitto instance is already running on that port:

```bash
# Kill any stale broker
pkill mosquitto || true

# Or use a different port
MQTT_PORT=1885 ./run_system_tests.sh --flash /dev/ttyUSB0
```

---

### "[SYSTEST] pipeline ready" never appears

The firmware booted but the pipeline failed to start. Check the serial log:

```bash
cat .systest_tmp/serial.log | grep -E "ERR|WARN|\[SYSTEST\]"
```

Common causes:
- Wi-Fi connection failed — create `tests/system/.wifi_credentials` or check `system_test/sdkconfig.defaults`.
- WiFi HMAC verification failed at boot — check serial log for "WiFi HMAC verification FAILED". This means `.wifi_prov_key` doesn't match the ATECC slot 15 key on the device. Either fix the key file or remove it to skip HMAC verification.
- Pipeline config JSON is malformed — validate with `python3 -c "import json; json.load(open('tests/system/configs/STxxx.json'))"`.
- A module name in the config doesn't match a registered module — check the `module_registry_dump` log lines.

---

### "No message received at egress"

The firmware is running but the message didn't make it through the pipeline:

1. Check that the MQTT broker is reachable from the device:
   - Ensure the device and host are on the same network and Mosquitto is running (`ps aux | grep mosquitto`).

2. Check the serial log for MQTT connection events:
   ```bash
   grep -i "connected\|mqtt\|broker" .systest_tmp/serial.log
   ```

3. Check the DLQ — the message may have been filtered:
   ```bash
   grep "\[SYSTEST\] dlq" .systest_tmp/serial.log | tail -5
   ```

---

### ST013 proto roundtrip skipped or fails

ST013 requires the `nanopb_encode` and `nanopb_decode` modules to be compiled
against your project's protobuf schema in `proto/`. If the schema is not
configured, the test skips automatically with a clear message. To enable it:

1. Confirm that `proto/` contains your `.proto` files and the generated
   `*.pb.c` / `*.pb.h` files.
2. Verify `nanopb_encode` and `nanopb_decode` appear in the `module_registry_dump`
   serial log lines after boot.
3. Adjust `tests/system/configs/ST013_proto_roundtrip.json` with the config your
   nanopb modules expect.

---

### Cleaning up temp files

```bash
rm -rf .systest_tmp/
```

This removes NVS images, serial logs, and HTTP fixtures from previous test runs.
