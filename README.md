# SOLMU

**An open ESP32-C6 edge gateway.** It takes data from sensors, filters and
transforms it on the device, and forwards it to MQTT, HTTP or a cloud IoT
service. Pipelines are configured at runtime with JSON. An optional ATECC608B
secure element provides device identity, signed updates and credential
encryption.

*Solmu* is Finnish for "knot", the point where lines meet.

> [!WARNING]
> **Parked and unmaintained. Do not deploy.** SOLMU is published as a reference
> to read and learn from. It has **known, unfixed security problems**: signed
> config and model updates can be replayed, and the portal uses a Next.js
> version with critical vulnerabilities. Firmware updates over MQTT do not work
> in the shipped builds. Read [STATUS.md](STATUS.md) first. There is no
> support.
>
> **Pull requests are welcome**, especially for the problems listed in
> STATUS.md. Reviews may be slow. See [CONTRIBUTING.md](CONTRIBUTING.md).

> [!CAUTION]
> **The portal (control UI) has no authentication.** Anyone who can reach it
> can change device configuration, push firmware and read stored credentials.
> It binds to `127.0.0.1` by default. Run it only on localhost or an isolated,
> trusted network. See [SECURITY.md](SECURITY.md) for this and the other known
> limitations.

![SOLMU rev A board, top side, with the external antenna connected](hardware/rev-a/images/board-top.png)

## What is in this repository

| Directory | What it is | License |
|---|---|---|
| [`firmware/`](firmware/) | ESP-IDF 5.5 firmware for the ESP32-C6: pipeline router, plugins, OTA, ATECC608B integration | Apache-2.0 |
| [`portal/`](portal/) | Control portal: FastAPI + PostgreSQL backend and Next.js frontend for authoring configs and managing devices | Apache-2.0 |
| [`hardware/`](hardware/) | KiCad 9 design of the SOLMU board (ESP32-C6 + ATECC608B + Li-ion charger + fuel gauge) | CERN-OHL-P-2.0 |
| [`dev/`](dev/) | Local development services: Mosquitto broker, InfluxDB + Grafana | Apache-2.0 |
| [`docs/`](docs/) | Quickstart, security model, index of the deeper firmware docs | CC-BY-4.0 |

## How it works

```
 sensors ──► ingress ──► filter stages ──► transform stages ──► egress ──► broker / cloud
            (mqtt_sub,    (range_check,     (json_map,           (mqtt_pub, aws_iot,
             http_listen,  deduplicate,      unit_convert,        azure_iot, gcp_wif,
             ble_scan, …)  rate_limit, …)    aggregate, …)        https_post, …)
                                                │
                                      dead-letter queue
```

- **Pipelines are data, not code.** The configuration is a JSON document stored
  in flash. You change it over serial, or over MQTT as a signed config update,
  without rebuilding the firmware.
- **Each module is a plugin.** A new ingress, filter, transform or egress is
  one C file that registers itself. See
  [firmware/README.md](firmware/README.md#writing-a-new-module-plugin).
- **The memory budget is static.** The message pool has a fixed size and
  applies back-pressure. The pipeline path does not allocate from the heap.
- **Security uses the secure element when one is fitted.** With an ATECC608B,
  config and model updates are HMAC-authenticated (but
  [replayable](SECURITY.md#known-limitations)), firmware updates are ECDSA-verified, and credentials are encrypted with keys that never leave the
  chip. Without it, a clearly labelled *insecure development mode* lets you try
  everything on a stock DevKit.

## Get started

**[docs/quickstart.md](docs/quickstart.md)** takes you from a stock
ESP32-C6-DevKitC-1 to messages flowing through a local MQTT broker, in about
30 minutes. You need no custom hardware and no secure element.

Then go further:

- [docs/security-model.md](docs/security-model.md): the security model, what
  dev mode gives up, and the known limitations.
- [firmware/README.md](firmware/README.md): building, flashing, the serial CLI
  and the plugin API.
- [firmware/CONFIGURATION.md](firmware/CONFIGURATION.md): the full reference
  for the pipeline configuration.
- [firmware/docs/](firmware/docs/): architecture, ATECC608B provisioning,
  secure boot, GCP Workload Identity and testing.
- [portal/README.md](portal/README.md): running the control portal.
- [hardware/README.md](hardware/README.md): the board, fabrication files and
  errata.

## Status

| | |
|---|---|
| Version | 0.1.0, never released. Parked, see [STATUS.md](STATUS.md) |
| Firmware | Runs on the SOLMU rev A board and on stock ESP32-C6 DevKits (dev mode). ESP-IDF v5.5.3 |
| Tests | 80+ hardware-in-the-loop system tests and on-device unit tests. They need a bench setup and do not run in CI |
| Hardware | Rev A has been built and runs the firmware. See [ERRATA](hardware/rev-a/ERRATA.md) |

## License

- Code (`firmware/`, `portal/`, `dev/`): [Apache-2.0](LICENSES/Apache-2.0.txt).
- Hardware design files (`hardware/`):
  [CERN-OHL-P-2.0](LICENSES/CERN-OHL-P-2.0.txt).
- Documentation and diagrams: [CC-BY-4.0](LICENSES/CC-BY-4.0.txt).

Every file states its license, following the [REUSE](https://reuse.software)
convention. Third-party components keep their own licenses. Note that the
firmware links Microchip CryptoAuthLib, which may be used **only with
Microchip products**. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md),
and ship that file with any firmware binary you distribute.

SOLMU is not affiliated with Espressif Systems or Microchip Technology.
ESP32 is a trademark of Espressif Systems, and ATECC608B and CryptoAuthLib are
trademarks of Microchip Technology.
