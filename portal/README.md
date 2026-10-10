# IoT Edge Gateway Configuration UI

A web-based configuration tool for ESP32-based IoT edge gateway devices. Build and manage data pipelines, register device identities, and deploy configurations to devices over MQTT or Serial.

## Prerequisites

- [Docker](https://docs.docker.com/get-docker/) 24+
- [Docker Compose](https://docs.docker.com/compose/) v2 (bundled with Docker Desktop or install the `docker-compose-plugin`)

## Quick Start

```bash
# 1. Copy the example environment file
cp .env.example .env

# 2. Build and start all services
docker compose up --build
```

The UI will be available at **http://localhost:3000**.

The backend API is exposed at **http://localhost:8000** (docs at http://localhost:8000/docs).

## Services

| Service      | Description                          | Default Port    |
|--------------|--------------------------------------|-----------------|
| `frontend`   | Next.js configuration UI             | 3000            |
| `backend`    | FastAPI REST API                     | 8000            |
| `postgres`   | PostgreSQL 16 (config persistence)   | 5432 (internal) |
| `mosquitto`  | Eclipse Mosquitto 2 MQTT broker (e2e compose only) | 1883 (internal) |

## Configuration

Copy `.env.example` to `.env` and adjust as needed:

```
POSTGRES_USER=iotui
POSTGRES_PASSWORD=iotui_secret
POSTGRES_DB=iot_gateway_ui
BACKEND_PORT=8000
FRONTEND_PORT=3000
LOG_LEVEL=info
CREDENTIAL_ENCRYPTION_KEY=          # Fernet key for encrypting secrets at rest in PostgreSQL
```

Generate a Fernet key with:

```bash
python3 -c "from cryptography.fernet import Fernet; print(Fernet.generate_key().decode())"
```

## Development Mode

Use the override file to mount source directories and enable hot-reload:

```bash
docker compose -f docker-compose.yml -f docker-compose.override.yml up --build
```

This mounts `./backend` and `./frontend` into their respective containers so changes are reflected without rebuilding images.

## Serial Port Access

To push configurations to devices via the serial CLI, the backend container needs access to host serial devices (e.g. `/dev/ttyUSB0`, `/dev/ttyACM0`).

The `docker-compose.yml` mounts `/dev` into the backend container. On Linux you may also need to add your user to the `dialout` group:

```bash
sudo usermod -aG dialout $USER
# then log out and back in
```

On systems where device permissions are restrictive, run the backend with `privileged: true` in `docker-compose.override.yml`:

```yaml
services:
  backend:
    privileged: true
```

## Architecture Notes

- **Frontend**: Next.js 14 (App Router), TypeScript, Tailwind CSS, shadcn/ui
- **Backend**: FastAPI + SQLAlchemy (asyncpg) + Alembic migrations
- **Database**: PostgreSQL 16, storing config versions, push event history, edge devices, auth profiles, and TFLite models
- **MQTT**: paho-mqtt bridge for OTA config and model delivery
- **Serial**: pyserial bridge for NVS config delivery and device crypto operations via serial CLI
- **WebSocket**: real-time serial output streaming (`/ws/serial`), MQTT config ACK (`/ws/mqtt_ack`), and model OTA ACK (`/ws/model_ack`)

### Backend API

The backend exposes REST endpoints for all management operations:

| Router | Base path | Description |
|--------|-----------|-------------|
| `configurations` | `/api/configurations` | Named configurations with versioning, push history, and export |
| `config` | `/api/config` | Legacy compatibility shim for the "Default" named configuration |
| `pipelines` | `/api/pipelines` | Global pipeline pool with credential encryption support |
| `devices` | `/api/devices` | Global device pool (referenced by configurations) |
| `auth_profiles` | `/api/auth-profiles` | Reusable auth templates (PSK, token, username/password, ATECC slot) |
| `edge_devices` | `/api/edge-devices` | Edge device registry with last-push tracking |
| `tflite_models` | `/api/tflite` | TFLite model upload, storage, and OTA push via MQTT chunks |
| `mqtt` | `/api/mqtt` | MQTT broker connection management |
| `serial_bridge` | `/api/serial` | Serial port connection and command bridge |
| `crypto` | `/api/crypto` | Device-side credential encryption via serial bridge |
| `settings` | `/api/settings` | App settings (HMAC key, OTA broker, default MQTT broker) |
| `wifi_provision` | `/api/wifi-provision` | HMAC-SHA256 computation for WiFi credential challenges |
