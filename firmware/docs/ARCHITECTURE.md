# SOLMU — Software Architecture

> **Target Hardware**: ESP32-C6 N8 (512 KB SRAM, 8 MB flash, primary) · ESP32-C3-MINI-1 (400 KB SRAM, 4 MB flash)
> **RTOS**: FreeRTOS (ESP-IDF 5.x)  
> **Secure Element**: ATECC608B via I²C (STEMMA QT)  
> **Connectivity**: Wi-Fi (STA) — Ethernet (W5500) deferred

## 1. Design Goals

| Goal | Rationale |
|---|---|
| **Modular & pluggable** | Add/remove protocol adapters without recompiling the core |
| **Pipeline-driven routing** | Data flows through configurable chains of transforms & filters |
| **Demand-driven lifecycle** | Only modules referenced by active pipelines consume RAM/tasks |
| **OTA-configurable** | A JSON config pushed from the cloud redefines pipelines at runtime |
| **Per-device customization** | Each sending device can have unique auth, filters, and transforms |
| **Hardware-rooted security** | Private keys never leave the ATECC608B; all cloud auth uses HW-signed JWTs |
| **Memory-frugal** | Target < 200 KB heap; Nanopb, static allocation, bounded queues |
| **Dual execution modes** | Per-pipeline tasks (low latency) or shared executor (low RAM) |

---

## 2. High-Level Architecture

```
┌────────────────────────────────────────────────────────────────────────┐
│                      ESP32-C3 / C6  (FreeRTOS)                         │
│                                                                        │
│  ┌────────────┐  ┌──────────────────────────────────┐  ┌────────────┐ │
│  │ Config Mgr │─▷│        Pipeline Router           │◁─│  OTA Mgr   │ │
│  │ (NVS+JSON) │  │  route ▸ filter ▸ xform ▸ route  │  │  (MQTT)    │ │
│  └────────────┘  └────┬────────────────────┬─────────┘  └────────────┘ │
│                       │                    │                           │
│  ┌────────────────┐   │                    │                           │
│  │Device Registry │───┤                    │                           │
│  │ (ID+auth+stages│   │                    │                           │
│  └────────────────┘   │                    │                           │
│        ┌──────────────▼──┐          ┌──────▼───────────┐               │
│        │  INGRESS POOL   │          │  EGRESS POOL     │               │
│        │  (on-demand)    │          │  (on-demand)     │               │
│        │ ┌─────────────┐ │          │ ┌──────────────┐ │               │
│        │ │ MQTT Sub    │ │          │ │ MQTT Pub     │ │               │
│        │ │ HTTP Pull   │ │          │ │ HTTPS Post   │ │               │
│        │ │ HTTPS Pull  │ │          │ │ GCP IoT      │ │               │
│        │ │ HTTP Listen │ │          │ │ AWS IoT      │ │               │
│        │ │ HTTPS Listen│ │          │ │ Azure IoT    │ │               │
│        │ │ TCP Socket  │ │          │ │ TCP Send     │ │               │
│        │ │ GPIO/ADC    │ │          │ └──────────────┘ │               │
│        │ └─────────────┘ │          └──────────────────┘               │
│        └─────────────────┘                                             │
│  ┌──────────────┐                                                      │
│  │ Dead-Letter Q │ ◁── rejected / failed messages                      │
│  └──────────────┘                                                      │
│  ┌──────────────┐  ┌───────────────┐  ┌────────────────────────────┐   │
│  │ Security Mgr │  │ Watchdog /    │  │ Diagnostics & Telemetry    │   │
│  │ (ATECC608B)  │  │ Health Monitor│  │ (heap, RSSI, uptime, …)   │   │
│  └──────────────┘  └───────────────┘  └────────────────────────────┘   │
│  ┌─────────────────────────────────────────────────────────────────┐   │
│  │ Wi-Fi Provisioning  (BLE / SoftAP onboarding on first boot)    │   │
│  └─────────────────────────────────────────────────────────────────┘   │
└────────────────────────────────────────────────────────────────────────┘
         │ I²C (STEMMA QT)                        │ Wi-Fi (STA)
    ┌────▼─────┐                             ┌────▼──────┐
    │ATECC608B │                             │ Cloud/LAN │
    └──────────┘                             └───────────┘
```

---

## 3. Core Subsystems

### 3.1 Message Envelope

Every piece of data is wrapped in a **Message Envelope** — a fixed struct that travels through FreeRTOS queues:

```c
typedef struct {
    char      topic[64];       // routing key, e.g. "sensor/temp/1"
    uint8_t   payload[CONFIG_MSG_PAYLOAD_MAX]; // default 512 B
    uint16_t  payload_len;
    uint32_t  timestamp_ms;    // xTaskGetTickCount at ingestion
    uint8_t   qos;             // 0 = best-effort, 1 = at-least-once
    uint8_t   flags;           // bit 0: needs_sign, bit 1: signed
    char      source_id[16];   // ingress module id
    char      pipeline_id[16]; // which pipeline owns this message
    char      device_id[32];   // originating device unique ID
    uint8_t   device_flags;    // bit 0: authenticated, bit 1: known_device
} message_envelope_t;
```

**Pool management**: Envelopes are pre-allocated in a static pool (default 32). When pool is exhausted:
- QoS 0 messages → **drop** (counter incremented, diagnostic event)
- QoS 1 messages → **back-pressure** (ingress blocks up to `CONFIG_BACKPRESSURE_MS`, then drops)

> [!NOTE]
> `CONFIG_MSG_PAYLOAD_MAX` and pool size are compile-time options in `sdkconfig`. 512 B × 32 = 16 KB — tune based on deployment.

### 3.2 Pipeline Router

The **Pipeline Router** reads a JSON config and wires ingress → stages → egress at runtime.

```mermaid
flowchart LR
    subgraph Pipeline "pipeline: climate_to_aws"
        A["MQTT Sub<br/><i>sensor/temp/#</i>"] --> B["Filter<br/><i>range_check</i>"]
        B --> C["Transform<br/><i>nanopb_encode</i>"]
        C --> D["Egress<br/><i>aws_iot</i>"]
        C --> E["Egress<br/><i>mqtt_pub (local)</i>"]
    end
```

**Per-device stage overrides:**

When a message arrives, the router checks if the originating `device_id` has its own `stages` array. If so, those stages run **instead of** the pipeline defaults for that message.

```mermaid
flowchart TD
    A["Message arrives\ndevice_id = X"] --> B{"Device X has\ncustom stages?"}
    B -->|Yes| C["Run device X stages"]
    B -->|No| D["Run pipeline default stages"]
    C --> E["Egress(es)"]
    D --> E
```

| Scenario | Stages used | Example |
|---|---|---|
| Device has `stages` array | Device-specific only | `sensor-temp-01`: custom range + unit conversion |
| Device has no `stages` | Pipeline defaults | `plc-line-04`: inherits pipeline's `range_check` + `nanopb_encode` |
| Device has `stages: []` (empty) | No stages — raw passthrough to egress | A device that needs no filtering |

**Fan-out egress**: A pipeline can define multiple egress targets — e.g. send to both GCP and a local MQTT broker simultaneously. Each egress runs independently.

**Pipeline definition (JSON stored in NVS):**

```json
{
  "devices": [
    {
      "id": "sensor-temp-01",
      "label": "Floor 2 climate sensor",
      "auth": {
        "method": "psk",
        "psk": "base64-encoded-key"
      },
      "tags": { "zone": "B", "type": "climate" },
      "stages": [
        {
          "type": "filter",
          "name": "range_check",
          "config": { "field": "temperature", "min": -20, "max": 60 }
        },
        {
          "type": "transform",
          "name": "unit_convert",
          "config": { "field": "temperature", "m": 1.8, "b": 32, "label": "temp_f" }
        }
      ]
    },
    {
      "id": "plc-line-04",
      "label": "Assembly line 4 PLC",
      "auth": {
        "method": "token",
        "token": "bearer-token-value"
      },
      "tags": { "zone": "A", "type": "plc" }
    }
  ],
  "pipelines": [
    {
      "id": "climate_to_gcp",
      "exec": "dedicated",
      "ingress": {
        "type": "mqtt_sub",
        "config": {
          "broker": "mqtt://192.168.1.50",
          "topic": "sensor/temp/#",
          "qos": 1,
          "device_auth": true
        }
      },
      "stages": [
        {
          "type": "filter",
          "name": "range_check",
          "config": { "field": "temperature", "min": -40, "max": 125 }
        },
        {
          "type": "transform",
          "name": "nanopb_encode",
          "config": { "proto": "sensor_reading" }
        }
      ],
      "egress": [
        {
          "type": "aws_iot",
          "config": {
            "endpoint": "abcdef1234567-ats.iot.eu-west-1.amazonaws.com",
            "thing_name": "gw-001",
            "topic_prefix": "dt/factory-floor",
            "include_device_id": true
          }
        },
        {
          "type": "mqtt_pub",
          "config": {
            "broker": "mqtt://192.168.1.50",
            "topic": "gateway/processed/{device_id}",
            "qos": 0
          }
        }
      ]
    }
  ]
}
```

**Execution modes** (per pipeline):

| Mode | JSON key | Behavior | Trade-off |
|---|---|---|---|
| **`dedicated`** | `"exec": "dedicated"` | One FreeRTOS task per pipeline | Lowest latency; ~4 KB stack each |
| **`shared`** | `"exec": "shared"` | All shared pipelines on one task, round-robin | Saves RAM; slight latency |

Default is `dedicated`.

> [!IMPORTANT]
> **Config size**: NVS has a 4 KB blob limit per key. For large deployments (many devices), the config is chunked across multiple NVS keys (`config_0`, `config_1`, …) and reassembled by `config_manager`. On the C6 N8 with 8 MB flash, a dedicated config partition (64 KB) can be used instead.

### 3.3 Module Registry & Demand-Driven Lifecycle

Modules register via a **descriptor table**. The plugin architecture is the core design principle — adding a new protocol = a **single `.c` file** with no core changes.

**Registration ≠ running.** The linker section is a *catalog*. A module is only instantiated when referenced by an active pipeline (or a device's custom stages).

```c
typedef enum {
    MODULE_INGRESS,
    MODULE_EGRESS,
    MODULE_FILTER,
    MODULE_TRANSFORM,
} module_type_t;

typedef struct {
    const char       *name;          // "mqtt_sub", "aws_iot", "range_check"
    module_type_t     type;
    esp_err_t       (*init)(const cJSON *config, void **ctx);
    esp_err_t       (*process)(void *ctx, message_envelope_t *msg);
    esp_err_t       (*start)(void *ctx, QueueHandle_t out_queue);
    esp_err_t       (*send)(void *ctx, const message_envelope_t *msg);
    void            (*stop)(void *ctx);
} module_descriptor_t;

#define REGISTER_MODULE(desc) \
    __attribute__((used, section(".module_registry"))) \
    static const module_descriptor_t *_reg_##desc = &desc;
```

**Lifecycle state machine:**

```mermaid
stateDiagram-v2
    [*] --> Registered : Firmware boots, linker collects descriptors
    Registered --> Initialized : Pipeline or device stages reference it → init()
    Initialized --> Running : start() / first process()
    Running --> Stopped : Config reload, no longer referenced → stop()
    Stopped --> Initialized : Re-referenced by new config
    Stopped --> Registered : Context freed

    note right of Registered : Zero cost — pointer in .rodata
    note right of Running : Owns task stack, buffers, connections
```

| State | RAM | Tasks | When |
|---|---|---|---|
| **Registered** | 0 (flash) | 0 | Compiled in, no pipeline uses it |
| **Initialized** | Context struct | 0 | `init()` called |
| **Running** | Full (TLS, buffers) | 0–1 | Actively processing |
| **Stopped** | 0 | 0 | `stop()`, all freed |

On **config reload**, the router scans both pipeline-level and device-level stage references:
1. Modules no longer referenced anywhere → `stop()` + free
2. Newly referenced → `init()` + `start()`
3. Changed config → `stop()` → `init(new)` → `start()`

> [!TIP]
> **Plugin contract**: One `.c` file implementing `init()` + one of `start()`/`send()`/`process()` + `REGISTER_MODULE()`. No router changes, no headers. If nothing uses it, it costs nothing.

### 3.4 Device Registry

Every upstream data source gets a unique, configurable identity. Devices authenticate when sending data to the gateway, and their identity flows through the pipeline to egress.

```mermaid
flowchart LR
    subgraph Ingress
        A["Incoming Message"] --> B{"Device Registry\nLookup"}
        B -->|"Known + valid creds"| C["Stamp envelope\nwith device_id"]
        B -->|"Unknown / bad creds"| D["Dead-Letter Q"]
    end
    C --> E["Pipeline stages\n(device-specific or default)"]
    E --> F["Egress"]
    F -->|"device_id in payload\nor headers"| G["Cloud"]
```

**Registry entry:**

```c
typedef enum {
    DEVICE_AUTH_NONE,      // open (e.g. local GPIO sensors)
    DEVICE_AUTH_PSK,       // pre-shared key (HMAC via ATECC608B)
    DEVICE_AUTH_TOKEN,     // bearer token (constant-time compare)
    DEVICE_AUTH_CERT,      // X.509 client certificate CN match
} device_auth_method_t;

typedef struct {
    char                  id[32];
    char                  label[48];
    device_auth_method_t  auth_method;
    uint8_t               auth_secret[64];
    uint8_t               auth_secret_len;
    char                  tags[128];       // flat JSON string, parsed on demand
    bool                  enabled;
    uint32_t              last_seen_ms;
    uint32_t              msg_count;
} device_entry_t;
```

> [!NOTE]
> Changed `tags` from a heap-allocated `cJSON*` to a flat 128-byte JSON string. Avoids heap fragmentation on a constrained MCU — parsed only when a filter or egress actually reads tags.

**Identity flow:**

| Stage | What happens with `device_id` |
|---|---|
| **Ingress** | Extract credentials, look up registry. On success: stamp `device_id`, set `device_flags.authenticated`. On failure: route to dead-letter queue. |
| **Filter / Transform** | Can read `device_id`, `device_flags`, and `tags`. Filters can combine topic + device identity. Transforms can inject device metadata into payload. |
| **Egress** | When `include_device_id: true`, injects `device_id` into outgoing payload/headers. Supports `{device_id}` template in topic strings. |

**Auth per ingress type:**

| Ingress | Credential source | Auth flow |
|---|---|---|
| `mqtt_sub` | username = `device_id`, password = PSK/token | Verify per session |
| `http_pull` | N/A (gateway pulls; device_id from config) | Pre-configured |
| `tcp_listen` | First frame = `{id, token}` | Verify per connection |
| `gpio_adc` | GPIO pin mapped to device_id in config | Always trusted |

> [!IMPORTANT]
> PSK auth uses the ATECC608B for HMAC verification — the raw key comparison happens in the secure element, never in MCU RAM.

### 3.5 Dead-Letter Queue

Messages that fail at any stage are routed to a **dead-letter queue** instead of being silently dropped:

| Failure | Action |
|---|---|
| Auth failure (unknown/bad device) | → DLQ with reason `AUTH_FAILED` |
| Filter rejection | → DLQ with reason `FILTERED` (if `dlq_on_filter: true`) |
| Egress failure (network error, timeout) | → DLQ with reason `EGRESS_FAILED` + retry count |
| Pool exhaustion (QoS 1 after timeout) | → DLQ with reason `POOL_FULL` |

The DLQ is a bounded ring buffer (configurable, default 16 entries). Entries are accessible via:
- Serial CLI: `dlq dump` command
- Diagnostics telemetry: periodically reported to cloud
- Local HTTP status endpoint (development mode)

---

## 4. Module Catalog

### 4.1 Ingress (Data In)

| Module | Transport | Pattern |
|---|---|---|
| `mqtt_sub` | MQTT 3.1.1 / 5.0 | Event-driven callback → pipeline queue |
| `mqtt_listen` | Embedded MQTT broker | Receive-only broker, MQTT 5.0 Enhanced Auth |
| `http_pull` | HTTP GET (polling) | Timer-triggered, configurable interval |
| `https_pull` | HTTPS GET (polling) | Same as `http_pull` but with TLS |
| `http_listen` | HTTP POST webhook | Lightweight `httpd` server, receives pushes |
| `https_listen` | HTTPS POST webhook | Same as `http_listen` but with TLS (mbedTLS) |
| `tcp_listen` | Raw TCP server | `lwip` accept loop, one connection |
| `gpio_adc` | Local analog/digital | FreeRTOS timer / GPIO ISR |
| `ble_scan` | BLE advertisements | NimBLE observer, RuuviTag DF5 |

### 4.2 Egress (Data Out)

| Module | Target | Auth |
|---|---|---|
| `mqtt_pub` | Any MQTT broker | TLS + client cert or user/pass |
| `http_send` | Any HTTP API | Bearer token / Basic auth / mTLS |
| `https_post` | Any REST API | Bearer token / mTLS |
| `aws_iot` | AWS IoT Core | mTLS with ATECC608B |
| `azure_iot` | Azure IoT Hub | SAS token via ATECC608B |
| `tcp_send` | Raw TCP client | Optional TLS |
| `gcp_wif` | GCP Cloud Run | X.509 WIF + mTLS |

### 4.3 Transforms

| Module | Purpose |
|---|---|
| `nanopb_encode` | Serialize payload into Protobuf |
| `nanopb_decode` | Protobuf → JSON for downstream processing |
| `json_map` | Rename / restructure JSON keys |
| `unit_convert` | Linear `y = mx + b` scaling |
| `aggregate` | Windowed min/max/avg over N messages or T seconds |
| `sign_payload` | ECDSA-sign with ATECC608B |
| `enrich_metadata` | Inject `device_id`, `tags`, `timestamp` into payload |

### 4.4 Filters

| Module | Purpose |
|---|---|
| `range_check` | Drop if numeric field outside `[min, max]` |
| `deduplicate` | Suppress duplicates within time window |
| `rate_limit` | Token-bucket per device or per topic |
| `topic_match` | Wildcard/regex match on `topic` |
| `change_detect` | Dead-band: forward only if value changed ≥ delta |
| `device_filter` | Match on `device_id`, `tags`, or `device_flags` |

---

## 5. Configuration & OTA

### 5.1 Configuration Layering

```
┌─────────────────────────┐
│  3. OTA Override (JSON)  │  ← pushed from cloud via MQTT, NVS "ota" namespace
├─────────────────────────┤
│  2. User Config (JSON)   │  ← set via local AP provisioning portal
├─────────────────────────┤
│  1. Factory Defaults     │  ← compiled into firmware, read-only
└─────────────────────────┘
```

Merge order: OTA > User > Factory.

### 5.2 OTA Config Update Flow

```mermaid
sequenceDiagram
    participant Cloud as Cloud Service
    participant GW as Gateway (OTA Mgr)
    participant NVS as NVS Flash
    participant Router as Pipeline Router

    Cloud->>GW: MQTT "config/update" {json, version, hmac}
    GW->>GW: Verify HMAC (ATECC608B)
    GW->>GW: Check version > stored (version is not signed)
    GW->>NVS: Persist new version counter
    GW->>NVS: Write (chunked if >4 KB)
    GW->>Router: router_reload()
    Router->>Router: Diff old vs new → stop/start modules
    Router-->>Cloud: MQTT "config/ack" {version, status}
```

> [!IMPORTANT]
> Config updates are **atomic**: if validation or any module init fails, the previous config is retained and an error is reported.

### 5.3 Firmware OTA

Uses ESP-IDF `esp_https_ota` with ATECC608B signature verification:
- **ATECC slot 10 (rotatable):** ECDSA P-256 verified after download, before commit. Mandatory when ATECC present. Signing key can be updated via provisioning.
- A/B partitions. Rollback only covers failures before `app_main` marks the image valid
- **Known problem:** the MQTT path fails in the shipped profiles (see `STATUS.md`)
- Secure Boot V2 (eFuse) is documented but **not currently enabled** — see `docs/SECURE_BOOT.md`

### 5.4 Wi-Fi Provisioning

First-boot or factory-reset flow:
1. Gateway starts in **SoftAP mode** (fallback) or **BLE provisioning** (preferred on C6)
2. User connects via phone app (ESP RainMaker compatible) or laptop
3. Provides Wi-Fi SSID/password + optional initial device config
4. Credentials stored in NVS, gateway reboots into STA mode

---

## 6. Security Architecture

```mermaid
flowchart TB
    subgraph MCU ["ESP32-C3/C6"]
        A["Security Manager"] -->|I²C| B["ATECC608B"]
        A --> C["TLS (mbedTLS)"]
        A --> D["JWT Builder"]
        A --> E["Device Auth"]
    end

    B -->|"ECDSA Sign (key never leaves chip)"| D
    B -->|"HMAC verify (PSK auth)"| E
    D --> F["Cloud Auth"]
    C -->|"mTLS (priv key in ATECC608B)"| G["TLS Handshake"]

    style B fill:#f59e0b,stroke:#d97706,color:#000
```

### Key Principles

1. **Private keys generated ON the ATECC608B** — never extractable
2. **JWT signing** — ATECC608B returns only the signature bytes
3. **mTLS** — mbedTLS opaque key callback delegates to ATECC608B
4. **Config integrity** — HMAC-SHA256 verified via locked ATECC608B slot
5. **Device PSK auth** — HMAC comparison inside secure element
6. **Key separation** — credential KDF uses dedicated slot 13; OTA auth uses slot 1; AES encryption uses slot 6/7
7. **Key rotation** — v2 credential keys can be rotated between slot 6 and 7 via `crypto rotate` CLI
8. **Firmware OTA verification** — ATECC slot 10 ECDSA (mandatory when ATECC present; Secure Boot V2 not yet enabled)

### ATECC608B Slot Allocation

| Slot | Usage | Locked | Runtime |
|---|---|---|---|
| 0 | Gateway identity private key (ECDSA P-256) | Yes | `sign_payload`, mTLS identity |
| 1 | Config/Model OTA HMAC + Azure SAS (SHA/HMAC) | Yes | `ota_config`, `ota_model`, `azure_iot` |
| 2 | Firmware signing public key | Writable | — |
| 3 | Ephemeral TLS session keys (ECDSA P-256) | Yes | *(deferred — future TLS forward secrecy)* |
| 4–5 | Device PSK HMAC verification keys | Yes | `ingress_auth` |
| 6 | Credential encryption AES-128-GCM (primary) | Yes | `crypto_store` v2 encrypt/decrypt |
| 7 | Credential encryption AES-128-GCM (rotation) | Yes | `crypto_store` v2 after `crypto rotate` |
| 8 | Device certificate (data blob, 416 B) | Always writable | mTLS client cert |
| 9 | Signer CA certificate (data blob) | Writable | — |
| 10 | OTA firmware verify key (ECC P-256 public) | Writable | `ota_firmware` ECDSA pre-verify |
| 11 | Root CA cert (data blob) | Writable | — |
| 13 | KDF master key (SHA/HMAC) | Yes | `crypto_store` v1b credential KDF |
| 15 | WiFi credential HMAC (SHA/HMAC) | Yes | `wifi set`/`wifi clear` challenge/response |

---

## 7. FreeRTOS Task Model

```
Task                       Stack   Priority  Core  Notes
────────────────────────────────────────────────────────────────
wifi_manager               3 KB    7         0     Connection keep-alive
security_mgr               2 KB    6         0     I²C to ATECC608B (mutex)
ota_manager                4 KB    5         0     Firmware + config OTA
pipeline_N (× active)      4 KB    4         *     One per dedicated pipeline
shared_executor            4 KB    4         *     Round-robin for shared pipelines
ingress_N (× active)       3 KB    3         *     Protocol-specific ingest
diagnostics                2 KB    1         0     Heap/RSSI/DLQ reporting
idle                       min     0         any   Tickless deep-sleep hook
```

> [!NOTE]
> C3-MINI-1: single-core, all tasks share core 0. C6 N8: LP core handles deep-sleep wake/GPIO; main core handles all application tasks.

### Memory Budget

| Component | C3-MINI-1 (400 KB) | C6 N8 (512 KB) |
|---|---|---|
| FreeRTOS kernel + idle | ~20 KB | ~20 KB |
| Wi-Fi + lwIP stack | ~80 KB | ~90 KB (Wi-Fi 6) |
| mbedTLS (TLS 1.2) | ~40 KB | ~40 KB |
| MQTT client | ~10 KB | ~10 KB |
| Pipeline engine + queues | ~20 KB | ~20 KB |
| Message envelope pool (32×) | ~20 KB | ~20 KB |
| Device registry (32 devices) | ~8 KB | ~8 KB |
| Dead-letter queue (16 entries) | ~4 KB | ~4 KB |
| NVS + config buffer | ~8 KB | ~8 KB |
| **Total estimated** | **~210 KB** | **~220 KB** |
| **Remaining heap** | **~190 KB** | **~292 KB** |

---

## 8. ESP-IDF Component Layout

```
iotesp32/
├── CMakeLists.txt
├── sdkconfig.defaults
├── partitions.csv               # custom partition table (OTA A/B + config + coredump + model)
├── main/
│   ├── main.c                   # app_main(), init sequence
│   └── Kconfig.projbuild        # menuconfig options
├── components/
│   ├── gateway_core/
│   │   ├── message.c/h          # message_envelope_t, pool allocator
│   │   ├── device_registry.c/h  # device CRUD, auth, NVS storage
│   │   ├── module_registry.c/h  # module_descriptor_t, REGISTER_MODULE
│   │   ├── pipeline_router.c/h  # pipeline parsing, task lifecycle, stage resolution
│   │   ├── config_manager.c/h   # NVS layered read/write, chunking
│   │   └── dead_letter.c/h      # DLQ ring buffer
│   ├── gateway_security/
│   │   ├── security_mgr.c/h     # ATECC608B abstraction, HMAC, ECDSA, AES-GCM
│   │   └── tls_helper.c/h       # Certificate DER→PEM, mTLS config
│   ├── gateway_crypto/
│   │   └── crypto_store.c/h     # Credential encryption at rest (v1/v1b/v2)
│   ├── gateway_ota/
│   │   ├── ota_config.c/h       # MQTT-triggered config OTA (HMAC mandatory)
│   │   ├── ota_firmware.c/h     # esp_https_ota wrapper
│   │   └── ota_model.c/h        # MQTT chunked model OTA (SHA-256 + HMAC)
│   ├── gateway_provisioning/
│   │   └── wifi_prov.c/h        # Wi-Fi STA provisioning
│   ├── gateway_ingress/
│   │   ├── mqtt_sub.c
│   │   ├── mqtt_listen.c        # embedded receive-only MQTT broker
│   │   ├── http_pull.c
│   │   ├── http_listen.c
│   │   ├── https_listen.c
│   │   ├── tcp_listen.c
│   │   ├── gpio_adc.c
│   │   ├── ble_scan.c           # BLE advertisement scanner (NimBLE observer)
│   │   ├── ble_decoders.c       # RuuviTag DF5 decoder
│   │   ├── ingress_auth.c       # ingress auth routing
│   │   ├── http_auth_helper.c   # HTTP HMAC/Bearer/Basic auth
│   │   └── modules_register.c
│   ├── gateway_egress/
│   │   ├── mqtt_pub.c
│   │   ├── http_send.c          # plain HTTP egress (POST/PUT/PATCH)
│   │   ├── https_post.c
│   │   ├── aws_iot.c
│   │   ├── azure_iot.c
│   │   ├── tcp_send.c
│   │   ├── gcp_wif.c            # GCP Workload Identity Federation
│   │   └── modules_register.c
│   ├── gateway_transforms/
│   │   ├── nanopb_encode.c
│   │   ├── nanopb_decode.c
│   │   ├── json_map.c
│   │   ├── unit_convert.c
│   │   ├── aggregate.c
│   │   ├── sign_payload.c
│   │   ├── enrich_metadata.c
│   │   └── modules_register.c
│   ├── gateway_filters/
│   │   ├── range_check.c
│   │   ├── deduplicate.c
│   │   ├── rate_limit.c
│   │   ├── topic_match.c
│   │   ├── change_detect.c
│   │   ├── device_filter.c
│   │   └── modules_register.c
│   └── gateway_diagnostics/
│       ├── diag_reporter.c/h    # periodic heap/pool/RSSI/DLQ reporting
│       └── serial_cli.c/h       # CLI: status, heap, dlq, config, crypto
├── test/                        # unit test subproject (49 tests)
├── system_test/                 # system test firmware
├── tests/
│   ├── system/                  # 68 system tests (ST001–ST068)
│   └── load/                    # 23 load tests (LT001–LT023)
├── scripts/
│   ├── provision_atecc608b/     # 8-step ATECC provisioning
│   └── gen_credentials.sh
└── proto/
    └── sensor_reading.proto     # Nanopb proto definitions
```

---

## 9. Data Flow — End-to-End Example

> **Scenario**: `sensor-temp-01` publishes to a local MQTT broker. The gateway authenticates it, applies device-specific stages, and pushes to GCP + local MQTT.

```mermaid
sequenceDiagram
    participant Sensor as sensor-temp-01
    participant Broker as Local MQTT Broker
    participant Ingress as mqtt_sub
    participant DevReg as Device Registry
    participant Filter as range_check (device)
    participant Xform as unit_convert (device)
    participant Egress1 as aws_iot
    participant Egress2 as mqtt_pub
    participant Cloud as AWS IoT Core

    Sensor->>Broker: PUBLISH sensor/temp/1 {"t":22.5}
    Broker->>Ingress: Deliver
    Ingress->>DevReg: Auth lookup (user="sensor-temp-01")
    DevReg-->>Ingress: ✓ PSK valid, stamp device_id
    Ingress->>Filter: Envelope {device_id, t:22.5}
    Filter->>Filter: 22.5 ∈ [-20, 60] → PASS
    Filter->>Xform: Forward
    Xform->>Xform: 22.5°C → 72.5°F
    Xform->>Egress1: Forward (fan-out)
    Xform->>Egress2: Forward (fan-out)
    Egress1->>Cloud: HTTPS POST {device_id, temp_f: 72.5} (mTLS)
    Cloud-->>Egress1: 200 OK
    Egress2->>Broker: PUBLISH gateway/processed/sensor-temp-01
```


