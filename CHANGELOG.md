# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[Semantic Versioning](https://semver.org/). Until 1.0, minor versions may
include breaking changes.

## [0.1.0] - Unreleased

Never released: the project was parked first. See [STATUS.md](STATUS.md).

### Added

- ESP32-C6 firmware (ESP-IDF v5.5.3):
  - pipeline router with ingress, filter, transform and egress plugins
  - config, model and firmware OTA
  - ATECC608B integration
  - WireGuard VPN
  - serial CLI
- `devkit` build profile (`./build.sh --devkit`) for stock ESP32-C6 DevKits
  without a secure element (insecure development mode).
- Control portal: FastAPI + PostgreSQL backend and Next.js frontend.
- SOLMU rev A hardware design (KiCad 9) with fabrication outputs.
- Development stacks: Mosquitto, and InfluxDB + Grafana.
- Docs: quickstart, security model, third-party notices.
