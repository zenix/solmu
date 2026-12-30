# SOLMU firmware

Pipeline-driven edge gateway firmware for the ESP32-C6, built on ESP-IDF 5.5 and FreeRTOS. It ingests sensor data, filters and transforms it, and forwards it to brokers and clouds. Everything is configured at runtime through a JSON document stored in flash.

> Part of [SOLMU](../README.md). New here? Start with the [quickstart](../docs/quickstart.md). Before deploying anything, read the [security model](../docs/security-model.md) and the [known limitations](../SECURITY.md#known-limitations).

---

## Why

Most IoT firmware is hard-coded: to change the cloud target, change a filter threshold or add a sensor, you rebuild and reflash. SOLMU moves that into configuration:

- **The pipeline config lives in NVS, not in code.** Change it over the serial console, or over MQTT as a signed config update (needs the ATECC608B). The router reloads in place, with no reboot and no recompile.
- **Every module is a plugin.** A new ingress source or egress target is one `.c` file, with no changes to the router or to `main`.
- **Hardware security is optional but first-class.** An ATECC608B secure element provides:
  - ECDSA device identity
  - HMAC-authenticated config updates
  - AES-128-GCM credential encryption
  - mTLS client certificates

  An insecure software fallback lets you develop on a stock DevKit.

---

## Features

### Connectivity & Protocols

| Direction | Modules |
|-----------|---------|
| **Ingress** | `mqtt_sub`, `mqtt_listen`, `http_pull`, `https_pull`, `http_listen`, `https_listen`, `tcp_listen`, `gpio_adc`, `ble_scan` |
| **Egress** | `mqtt_pub`, `http_send`, `https_post`, `aws_iot`, `azure_iot`, `tcp_send`, `gcp_wif` |

### Pipeline Processing

| Category | Modules |
|----------|---------|
| **Filters** | `range_check`, `deduplicate`, `rate_limit`, `topic_match`, `change_detect`, `device_filter` |
| **Transforms** | `json_map`, `unit_convert`, `aggregate`, `enrich_metadata`, `sign_payload`, `nanopb_encode`, `nanopb_decode` |

### Device Management

- **Device registry** — pre-register known devices with authentication (`none`, `psk`, `token`, `cert`) and metadata tags
- **Per-device stage overrides** — route messages from a legacy sensor through a different transform chain without touching other pipelines
- **Dead-letter queue** — dropped or failed messages are captured, inspectable via CLI

### Security

- **ATECC608B** secure element — ECDSA identity key, HMAC config authentication, AES-128-GCM credential encryption, mTLS certificates
- **SAS tokens** for Azure IoT Hub (hardware-signed via slot 1)
- **Workload Identity Federation** for GCP Cloud Run (X.509 certificate-based)
- **Credential encryption** at rest via hardware AES-GCM (slot 6/7 with rotation) or HMAC-KDF (slot 13, key-separated)
- **Key rotation** — AES credential keys rotatable between slot 6 and 7 via CLI; legacy v1 blobs migratable to slot 13
- **WiFi credential protection** — HMAC-SHA256 challenge/response via ATECC slot 15 locks credential changes; factory reset via GPIO9 boot button (3 s hold)
- Software fallback when no secure element is present (dev boards, **insecure**: see the [security model](../docs/security-model.md))

### OTA Updates

- **Firmware OTA** over HTTP(S) with ECDSA verification (ATECC slot 10, mandatory when ATECC present) and A/B partitions. **Over MQTT this fails in the shipped builds**, and rollback only covers failures very early in boot: see [known limitations](../SECURITY.md#known-limitations)
- **Config OTA** via MQTT — HMAC-authenticated (slot 1, mandatory), version counter (not signed, so **not** replay protection), applied at runtime, no reboot
- **Model OTA** via MQTT — chunked TFLite transfer with SHA-256 + HMAC verification (slot 1, mandatory), verified in RAM before the partition is erased; the version counter is not signed
- Config and model OTA are **disabled** when ATECC608B is unavailable

### VPN / WireGuard

- **WireGuard tunnel** — optional, configured via `"wireguard"` section in JSON config
- Encrypted private keys via `crypto_store` (hardware AES-GCM or HMAC-KDF)
- Background task: waits for WiFi → WireGuard handshake → monitors peer → auto-reconnects
- Split-tunnel or full-tunnel via `allowed_ips` CIDR routing
- Hot-reload on config OTA (tunnel restarts with new config, no reboot)
- Compile-time disable via `CONFIG_GATEWAY_VPN_ENABLED=n` (saves ~40-60 KB flash)
- Serial CLI: `vpn status`, `vpn start`, `vpn stop`

### Developer Experience

- **Serial CLI** (`gw>` prompt) — `config set/get/clear`, `status`, `heap`, `dlq`, `crypto status/encrypt/migrate/rotate`, `wifi scan/get/set/clear/factory-reset`, `vpn status/start/stop`
- **Layered config** — factory defaults → user NVS → OTA override, highest priority wins
- **Static message pool** — zero heap allocation at runtime, back-pressure built in
- **Diagnostics reporter** — periodic heap, pool watermark, drop counter, RSSI logging

---

## Table of Contents

- [Hardware](#hardware)
- [Architecture overview](#architecture-overview)
- [Project structure](#project-structure)
- [Prerequisites & install](#prerequisites)
- [Build and flash (real hardware)](#build-and-flash-real-hardware)
- [System tests](#system-tests)
- [Configuration](#configuration)
- [Serial CLI](#serial-cli)
- [Writing a new module (plugin)](#writing-a-new-module-plugin)
- [Partition layout](#partition-layout)
- [OTA updates](#ota-updates)

---

## Hardware

| Component | Part | Notes |
|-----------|------|-------|
| MCU | ESP32-C6 (8 MB flash), e.g. the [SOLMU board](../hardware/README.md) or ESP32-C6-DevKitC-1 | RISC-V, Wi-Fi 6 |
| Secure element | ATECC608B via STEMMA QT | I²C on GPIO 6/7, addr 0x60 |
| Connectivity | Wi-Fi STA | Ethernet deferred |

---

## Architecture overview

```
Ingress modules  ──►  Pipeline router  ──►  Filter stages
                            │
                            ▼
                      Transform stages
                            │
                            ▼
                       Egress modules
                            │
                            ▼
                    Dead-letter queue (failures)
```

- **Modules** are self-registering plugins (one `.c` file + `REGISTER_MODULE()`).
- **Pipelines** are declared in JSON config stored in NVS; no recompile needed.
- **Config layering**: factory defaults → user NVS → OTA override.
- **Message pool**: fixed-size static pool with back-pressure (no heap alloc at runtime).

---

## Project structure

```
iotesp32/
├── main/
│   ├── main.c                  # app_main — init sequence
│   └── Kconfig.projbuild       # menuconfig options (Wi-Fi, pool sizes, …)
├── components/
│   ├── gateway_core/           # message pool, module registry, pipeline router,
│   │                           #   config manager, device registry, dead-letter queue
│   ├── gateway_security/       # ATECC608B driver, TLS helper
│   ├── gateway_crypto/         # credential encryption at rest (AES-GCM, HMAC-KDF)
│   ├── gateway_ota/            # firmware OTA, config OTA, model OTA via MQTT
│   ├── gateway_provisioning/   # Wi-Fi STA connection
│   ├── gateway_ingress/        # mqtt_sub, mqtt_listen, http_pull, https_pull,
│   │                           #   http_listen, https_listen, tcp_listen, gpio_adc,
│   │                           #   ble_scan, ble_decoders, ingress_auth, http_auth_helper
│   ├── gateway_egress/         # mqtt_pub, http_send, https_post, aws_iot,
│   │                           #   azure_iot, tcp_send, gcp_wif
│   ├── gateway_transforms/     # nanopb_encode/decode, json_map, unit_convert,
│   │                           #   aggregate, sign_payload, enrich_metadata,
│   │                           #   tinyml_inference (optional, CONFIG_GATEWAY_TRANSFORMS_TINYML)
│   ├── gateway_filters/        # range_check, deduplicate, rate_limit,
│   │                           #   topic_match, change_detect, device_filter
│   ├── gateway_vpn/            # WireGuard VPN tunnel manager (optional,
│   │                           #   CONFIG_GATEWAY_VPN_ENABLED)
│   └── gateway_diagnostics/    # periodic heap/pool/DLQ reporter, serial CLI
├── test/
│   └── main/unit_test_main.c   # Unity unit test firmware (62 tests across components)
├── system_test/
│   ├── main/system_test_main.c # System test firmware (boots full stack)
│   └── sdkconfig.defaults      # System test Kconfig defaults
├── tests/
│   ├── system/                 # 80 system tests (ST001–ST080)
│   │   ├── common.sh           # Shared helpers: broker, firmware, NVS, MQTT, assertions
│   │   ├── run_all.sh          # Iterate all tests, collect pass/fail/skip
│   │   ├── ST001_*.sh … ST080_*.sh # Individual test scripts
│   │   ├── configs/            # Per-test pipeline JSON configs
│   │   └── *.py                # Test helpers (ecdsa_verify, hmac_tool, mqtt5_auth_client, …)
│   └── load/                   # 23 load/stress tests (LT001–LT023)
│       ├── common_load.sh      # Load test shared helpers
│       ├── run_all_load.sh     # Run all load tests
│       ├── LT001_*.sh … LT023_*.sh
│       └── configs/            # Per-test pipeline JSON configs
├── scripts/
│   ├── provision_atecc608b/    # 7-step ATECC provisioning tools
│   └── gen_credentials.sh      # Generate PSK and token credentials
├── proto/
│   └── sensor_reading.proto    # Protobuf schema for sensor data
├── partitions.csv              # Custom partition table (OTA A/B + config + coredump + model)
├── sdkconfig.defaults          # Default build-time settings
├── setup_wifi.sh               # Interactive Wi-Fi credential setup
├── docker-build.sh             # Docker-based firmware build
├── run_tests.sh                # Unit test entry point
└── run_system_tests.sh         # System test entry point (--flash, --test, --list)
```

---

## Prerequisites

Run the install script — it handles everything on both **macOS (Intel/ARM)** and **Ubuntu/Debian**:

```bash
./install.sh          # installs Docker, Python, esptool, pyserial, nvs tools
./install.sh -d       # also adds your user to the dialout group (Linux serial access)
```

No local ESP-IDF installation is required. Firmware builds run inside the official `espressif/idf:v5.5.3` Docker image.

**What gets installed:**

| Tool | Purpose |
|------|---------|
| Docker + Compose v2 | Firmware build environment |
| Python 3 | Test helpers, serial monitor |
| `esptool` (pip) | Flashing firmware to the device |
| `pyserial` (pip) | Serial port access and monitoring |
| `paho-mqtt` (pip) | Load test Python scripts |
| `esp-idf-nvs-partition-gen` (pip) | NVS partition generation (no IDF needed) |
| `coreutils` (macOS, brew) | Portable `realpath`, `timeout` |
| `socat`, `mosquitto-clients` (Ubuntu) | System test tooling |

After install, set your Wi-Fi credentials once:

```bash
./setup_wifi.sh       # interactive helper, writes sdkconfig.defaults.local
# or copy and edit the template manually:
cp sdkconfig.defaults.local.template sdkconfig.defaults.local
```

---

## Build and flash (real hardware)

### Build

```bash
./build.sh            # build in Docker — artifacts in ./build/ (macOS + Ubuntu)
./build.sh --clean    # full clean build
./build.sh --devkit   # stock DevKit without ATECC608B (INSECURE dev mode) — artifacts in ./build-devkit/
```

No `source activate.sh` needed. The build runs inside `espressif/idf:v5.5.3`.

### Flash

```bash
./run_firmware.sh --flash              # auto-detect port, build + flash
./run_firmware.sh --flash --monitor    # build, flash, then open serial monitor
./run_firmware.sh --flash /dev/cu.usbmodem101    # macOS: explicit port
./run_firmware.sh --flash /dev/ttyACM0           # Linux: explicit port
./run_firmware.sh --skip-build --flash           # skip build, flash last build
```

### Finding your serial port

| OS | Typical pattern | Quick command |
|----|----------------|---------------|
| macOS | `/dev/cu.usbmodem*` or `/dev/cu.SLAB_USBtoUART` | `ls /dev/cu.*` |
| Linux | `/dev/ttyACM*` or `/dev/ttyUSB*` | `ls /dev/ttyACM* /dev/ttyUSB*` |

Override at any time with `export DEVICE_PORT=/dev/cu.usbmodem101` (macOS) or `DEVICE_PORT=/dev/ttyACM0` (Linux).

### Serial monitor (without reflashing)

```bash
./run_firmware.sh --monitor            # opens monitor on auto-detected port
# or directly with pyserial:
python3 -m serial.tools.miniterm --eol CR /dev/cu.usbmodem101 115200
```

### Build with Docker directly

```bash
# Standard build
./docker-build.sh

# Build to a separate output directory (CI)
./docker-build.sh --out-dir ./out

# Build a subproject (system test firmware)
./docker-build.sh --project-dir system_test

# Full clean
./docker-build.sh --clean

# Different IDF image
./docker-build.sh --image espressif/idf:v5.3
```

### Native IDF build (advanced)

If you have ESP-IDF installed locally (`source ./activate.sh` to load it):

```bash
source ./activate.sh   # finds IDF at $HOME/.espressif/v5.5.3/esp-idf or common paths
./build-native.sh      # idf.py set-target esp32c6 && idf.py build
```

---

## System tests

The project ships **80 system tests** (`ST001`–`ST080`) and **23 load tests** (`LT001`–`LT023`) that exercise every ingress, egress, filter, transform, auth, OTA, crypto, WiFi provisioning, and VPN module against the full gateway stack. Tests are driven by host-side shell scripts; the firmware runs on a real device and communicates over MQTT and serial.

### Test matrix

| Mode | Command | Networking |
|------|---------|-----------|
| **Real device** | `--flash [PORT]` | Local Mosquitto via LAN IP |

### Running on real hardware

```bash
# Flash the system test firmware and run all tests
./run_system_tests.sh --flash /dev/cu.usbmodem101   # macOS
./run_system_tests.sh --flash /dev/ttyACM0           # Linux
./run_system_tests.sh --flash                        # auto-detect port

# Run a single test
./run_system_tests.sh --flash --test ST016
./run_system_tests.sh --flash --test ST016 ST019 ST049

# Debug output
DEBUG=1 ./run_system_tests.sh --flash
DEBUG=2 ./run_system_tests.sh --flash   # full bash trace
```

### Listing available tests

```bash
./run_system_tests.sh --list
./run_load_tests.sh --list
./run_unit_tests.sh --list
```

### Prerequisites

Run `./install.sh` — it installs everything needed on both macOS and Ubuntu. The test infrastructure (Mosquitto broker) is provided by Docker:

```bash
# Start the test broker manually (run_system_tests.sh does this automatically)
docker compose -f docker-compose.test.yml up -d mosquitto

# Tear down after testing
docker compose -f docker-compose.test.yml down -v
```

The ESP32 device must be on the **same Wi-Fi LAN** as the host so it can reach the local broker and mock HTTP/TCP servers.

**Manual prerequisite install (if not using install.sh):**

| Tool | macOS | Ubuntu |
|------|-------|--------|
| Docker | `brew install --cask docker` | [docs.docker.com](https://docs.docker.com/engine/install/ubuntu/) |
| `esptool`, `pyserial`, `paho-mqtt` | `pip3 install esptool pyserial paho-mqtt` | same |
| `esp-idf-nvs-partition-gen` | `pip3 install esp-idf-nvs-partition-gen` | same |
| `mosquitto-clients` | via Docker runner | `sudo apt install mosquitto-clients` |
| `socat`, `nc`, `curl` | `brew install socat` + built-in | `sudo apt install socat netcat-openbsd curl` |
| `coreutils` (realpath, timeout) | `brew install coreutils` | built-in |

---

## Configuration

### Compile-time settings (`sdkconfig.defaults` / `idf.py menuconfig`)

| Key | Default | Description |
|-----|---------|-------------|
| `CONFIG_ESP_WIFI_SSID` | *(empty)* | Wi-Fi SSID |
| `CONFIG_ESP_WIFI_PASSWORD` | *(empty)* | Wi-Fi password |
| `CONFIG_MSG_POOL_SIZE` | `32` | Number of pre-allocated message envelopes |
| `CONFIG_MSG_PAYLOAD_MAX` | `512` | Max payload bytes per envelope |
| `CONFIG_BACKPRESSURE_MS` | `500` | Back-pressure timeout for QoS 1 when pool is full |
| `CONFIG_DLQ_SIZE` | `16` | Dead-letter queue capacity |
| `CONFIG_DEVICE_REGISTRY_MAX` | `32` | Maximum registered devices |
| `CONFIG_MAX_PIPELINES` | `8` | Maximum pipelines |
| `CONFIG_MAX_STAGES_PER_PIPELINE` | `8` | Max filter/transform stages per pipeline |
| `CONFIG_MAX_EGRESS_PER_PIPELINE` | `4` | Max egress targets per pipeline |
| `CONFIG_ATECC608C_I2C_SDA` | `6` | I²C SDA GPIO (STEMMA QT) |
| `CONFIG_ATECC608C_I2C_SCL` | `7` | I²C SCL GPIO (STEMMA QT) |
| `CONFIG_ATECC608C_I2C_ADDR` | `0x60` | I²C address for ATECC608B |
| `CONFIG_GATEWAY_TRANSFORMS_TINYML` | `n` | Enable TinyML inference transform |
| `CONFIG_GATEWAY_VPN_ENABLED` | `y` | Enable WireGuard VPN support (disable to save ~40-60 KB flash) |

### Runtime pipeline config (JSON via NVS)

Pipelines are loaded from NVS on boot. Push new config via the OTA config topic or the CLI.

Example pipeline JSON:

```json
{
  "pipelines": [
    {
      "id": "demo",
      "ingress": "mqtt_sub",
      "ingress_config": { "broker": "mqtt://broker.hivemq.com", "topic": "gw/in/#" },
      "stages": [
        { "type": "filter",    "module": "range_check",  "config": { "min": 0, "max": 100 } },
        { "type": "transform", "module": "json_map",     "config": { "key": "value" } }
      ],
      "egress": [
        { "module": "mqtt_pub", "config": { "broker": "mqtt://broker.hivemq.com", "topic": "gw/out" } }
      ]
    }
  ]
}
```

Write it to NVS using the serial CLI `config set` command or the OTA config MQTT topic.

---

## Serial CLI

Once the gateway is running, an interactive prompt is available on the serial port:

```
gw> status              — print heap, pool, pipeline, device, and DLQ statistics
gw> heap                — print heap statistics
gw> dlq                 — dump all dead-letter queue entries
gw> config get          — print current pipeline config JSON
gw> config set <j>      — set pipeline config JSON and reload router
gw> config clear        — clear pipeline config from NVS
gw> crypto status       — show ATECC/AES crypto availability, mode, and active AES slot
gw> crypto encrypt      — encrypt a base64 plaintext with hardware AES
gw> crypto migrate      — migrate $enc:v1: blobs to $enc:v1b: (slot 1 → slot 13 KDF)
gw> crypto rotate       — rotate v2 AES credential key (slot 6 ↔ slot 7)
gw> wifi scan           — scan for nearby WiFi networks
gw> wifi get            — show current SSID and credential lock state
gw> wifi set            — set WiFi credentials (HMAC-protected if locked)
gw> wifi clear          — clear WiFi credentials (HMAC-protected if locked)
gw> wifi factory-reset  — reset to UNLOCKED state (requires GPIO9 boot button hold 3 s)
gw> vpn status          — show VPN state, configured flag, tunnel IP, peer endpoint
gw> vpn start           — manually start VPN tunnel
gw> vpn stop            — manually stop VPN tunnel
```

On **real hardware** the CLI uses the USB Serial JTAG peripheral (no separate USB-UART chip needed on
ESP32-C6 DevKitC-1).

---

## Writing a new module (plugin)

Create a single `.c` file in the appropriate component directory, implement the callbacks you need,
declare the descriptor, and register it — no other file changes required.

```c
// components/gateway_ingress/my_sensor.c
#include "module_registry.h"
#include "message.h"

static esp_err_t my_init(const cJSON *cfg, void **ctx) { ... }
static esp_err_t my_start(void *ctx, QueueHandle_t out) { ... }
static void      my_stop(void *ctx)                      { ... }

static const module_descriptor_t my_sensor_descriptor = {
    .name    = "my_sensor",
    .type    = MODULE_INGRESS,
    .init    = my_init,
    .start   = my_start,
    .stop    = my_stop,
};

REGISTER_MODULE(my_sensor_descriptor);
```

The `REGISTER_MODULE` macro uses `__attribute__((constructor))` so the module self-registers at
startup before `app_main` runs.

Then add the file to `components/gateway_ingress/CMakeLists.txt`:

```cmake
idf_component_register(
    SRCS
        ...
        "my_sensor.c"
    ...
)
```

Reference it by name in your pipeline JSON — no router changes needed.

---

## Partition layout

```
Address     Partition     Size     Notes
──────────────────────────────────────────────────────
0x009000    nvs           24 KB    System NVS
0x00f000    otadata        8 KB    OTA state
0x011000    phy_init       4 KB    RF calibration
0x020000    ota_0        1792 KB   Application slot A  ← runs here normally
0x1e0000    ota_1        1792 KB   Application slot B  ← OTA target
0x3a0000    config        64 KB    User/OTA JSON config (NVS format)
0x3b0000    coredump      64 KB    Panic core dump
0x3c0000    tflite_model  256 KB   TFLite model for tinyml_inference
```

Total flash required: **4 MB** minimum. Compatible with ESP32-C3-MINI-1 (4 MB) and ESP32-C6 N8 (8 MB). The `tflite_model` partition fits within the 4 MB boundary.

---

## OTA updates

### Firmware OTA

The `ota_firmware` module subscribes to an MQTT topic and downloads firmware via HTTP(S).
Firmware images are verified using ECDSA P-256 against ATECC608B slot 10:

- When ATECC is present, the ECDSA signature is **mandatory** — missing or invalid signatures are rejected
- The signature is verified after download but before committing the image
- The signing key in slot 10 can be updated via provisioning (rotatable)
- If verification fails, the OTA is aborted without committing

On successful flash the gateway reboots into the new slot; it rolls back only if the new image fails before the start of `app_main`, where it is marked valid (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`).

> **Known problem:** the MQTT path fails in the shipped profiles because no server verification is configured. See [STATUS.md](../STATUS.md).

> **Note:** Secure Boot V2 (eFuse-based verification) is documented in `docs/SECURE_BOOT.md` but not currently enabled. When enabled, it would add an additional permanent verification layer at `esp_https_ota_finish()`.

```
MQTT topic (subscribe): config/firmware_update
Payload: { "url": "https://your-server.com/firmware.bin", "signature": "<base64 64-byte ECDSA sig>" }
```

### Config OTA

The `ota_config` module accepts pipeline JSON on a separate topic and stores it in NVS.
Updates are HMAC-authenticated (ATECC608B slot 1, mandatory). Versions must increase, but the
version is not covered by the HMAC, so an old signed config **can be replayed** with a higher
version. The router reloads without a reboot.

```
MQTT topic (subscribe): config/update
Payload: { "json": {...}, "version": N, "hmac": "hex" }
```

### Model OTA

The `ota_model` module accepts chunked TFLite model transfers on MQTT. Each transfer
is verified with SHA-256 integrity + HMAC-SHA256 authentication (slot 1). The model
is verified in RAM before the partition is erased. Versions must increase, but the version is not
covered by the HMAC, so an old signed model **can be replayed** with a higher version.

```
MQTT topic (subscribe): model/chunk
Payload: { "session_id": "...", "chunk_index": N, "total_chunks": N,
           "total_size": N, "version": N, "data_b64": "...",
           "sha256": "hex", "hmac": "hex" }
```

---

## Troubleshooting

| Symptom | Likely cause | Fix |
|---------|-------------|-----|
| `NVS_NO_FREE_PAGES` on boot | Flash corrupted | `idf.py erase-flash` then reflash |
| `ATECC608B not found` | No STEMMA QT connected | Expected in development; on hardware check SDA/SCL wiring |
| `No pipeline config found` | Fresh NVS | Push a pipeline config via MQTT or CLI |
| Wi-Fi keeps retrying | Wrong SSID/password | Run `./setup_wifi.sh` or `idf.py menuconfig` and update Wi-Fi credentials |
| `Component not found: gateway_core` | ESP-IDF version < 5.4 | Upgrade to ESP-IDF v5.4+ (tested with v5.5.3) |
