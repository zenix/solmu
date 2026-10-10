# SOLMU portal

A web-based configuration tool for SOLMU gateways. Use it to build and manage data pipelines, register device identities, and deploy configurations to devices over MQTT or Serial.

> [!CAUTION]
> **The portal has no authentication or authorization.** Anyone who can reach
> the API or UI can read stored credentials, change configurations, and push
> firmware to your gateways.
>
> By default both ports bind to `127.0.0.1`. Only change `BIND_ADDRESS` on an
> isolated network you trust. See [../SECURITY.md](../SECURITY.md).

## Prerequisites

- [Docker](https://docs.docker.com/get-docker/) 24+
- [Docker Compose](https://docs.docker.com/compose/) v2 (bundled with Docker Desktop or install the `docker-compose-plugin`)

## Quick Start

```bash
# 1. Copy the example environment file, then set POSTGRES_PASSWORD and
#    CREDENTIAL_ENCRYPTION_KEY (both required) in .env
cp .env.example .env
python3 -c "import base64,os; print(base64.urlsafe_b64encode(os.urandom(32)).decode())"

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
POSTGRES_PASSWORD=change-me
POSTGRES_DB=iot_gateway_ui
BIND_ADDRESS=127.0.0.1              # keep on localhost: the API has no auth
BACKEND_PORT=8000
FRONTEND_PORT=3000
LOG_LEVEL=info
CREDENTIAL_ENCRYPTION_KEY=          # required; Fernet key for encrypting secrets at rest in PostgreSQL
```

Generate a Fernet key with:

```bash
python3 -c "from cryptography.fernet import Fernet; print(Fernet.generate_key().decode())"
```

## Development Mode

`docker-compose.override.yml` is gitignored, so you can keep local tweaks
there, such as mounting `./backend` and `./frontend` for hot reload. Compose
picks the file up automatically.

## Serial Port Access

To push configurations to devices via the serial CLI, the backend container needs access to host serial devices (e.g. `/dev/ttyUSB0`, `/dev/ttyACM0`).

Serial access is opt-in. Copy `docker-compose.override.yml.example` to `docker-compose.override.yml`, which mounts `/dev` into the backend container. Only do this on a development machine. On Linux you may also need to add your user to the `dialout` group:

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
