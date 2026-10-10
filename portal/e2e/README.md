# Config-UI End-to-End Tests

Integration tests that drive the Config-UI to build, push, and verify IoT gateway
configurations on a real ESP32 device. Uses Playwright for browser automation and
MQTT for device verification.

**~80 tests across 24 spec files**, organized in three tiers.

## Prerequisites

- **Node.js 20+**
- **Docker** — Config-UI services (frontend, backend, postgres) must be running
- **Mosquitto** — installed on the host (`apt install mosquitto`)
- **ESP32 device** — flashed with system test firmware, connected via USB, on same WiFi as host
  (only required for Tier 1 and Tier 2 tests; smoke tests run without a device)
- **HMAC key file** — `iotesp32/tests/system/.config_hmac_key` must exist
- **PSK key file** — `iotesp32/tests/system/.psk_key` must exist

## Quick Start

```bash
# 1. Start Config-UI services
cd ../
docker compose up -d

# 2. Install test dependencies
cd e2e/
npm install

# 3. Copy and edit environment config
cp .env.example .env
# Set MQTT_HOST and HOST_IP to your machine's LAN IP (not 127.0.0.1)

# 4. Run smoke tests (no device needed)
npx playwright test --project=smoke

# 5. Run all tests (device required)
npx playwright test
```

## Environment Variables

Copy `.env.example` to `.env` and configure:

| Variable | Default | Description |
|----------|---------|-------------|
| `MQTT_HOST` | `192.168.1.100` | MQTT broker host reachable by Docker and the ESP32 |
| `MQTT_PORT` | `1883` | MQTT broker port |
| `HOST_IP` | `192.168.1.100` | Host LAN IP for mock HTTP/TCP servers (must be reachable by the ESP32) |
| `FRONTEND_URL` | `http://localhost:3000` | Config-UI frontend URL |
| `BACKEND_URL` | `http://localhost:8000` | Config-UI backend API URL |
| `ST_CONFIGS_DIR` | `../../iotesp32/tests/system/configs` | Path to ST*.json config files |
| `HMAC_KEY_FILE` | `../../iotesp32/tests/system/.config_hmac_key` | HMAC key for OTA signing |
| `PSK_KEY_FILE` | `../../iotesp32/tests/system/.psk_key` | PSK key for auth tests |
| `DEVICE_ACK_TIMEOUT` | `30000` | Timeout (ms) waiting for device config/ack |
| `MESSAGE_TIMEOUT` | `15000` | Timeout (ms) waiting for MQTT messages |
| `BLE_AVAILABLE` | `false` | Set `true` if a Ruuvi tag or BLE beacon is in range |

## Running Tests

### NPM Scripts

```bash
npm test              # Run all tests
npm run test:smoke    # Smoke tests only (no device needed)
npm run test:tier1    # Tier 1: full UI workflow tests
npm run test:tier2    # Tier 2: API-seeded push tests
npm run test:ota      # OTA tests only (@ota tag)
npm run report        # Open HTML test report
```

### Playwright CLI

```bash
# Run a specific test file
npx playwright test tests/tier2-api-push/filters.spec.ts

# Run tests matching a pattern
npx playwright test --grep "ST002"

# Run with headed browser (useful for debugging)
npx playwright test --headed

# Run with Playwright Inspector
npx playwright test --debug

# Generate HTML report
npx playwright show-report
```

## Running in Docker

Docker Compose files are provided for running tests in containers. Two services
are available depending on whether you need device access.

### Smoke Tests (no device needed)

Runs inside Docker networking — frontend, backend, and mosquitto are all
reachable via Docker service names.

```bash
# From config-ui/ directory
docker compose -f docker-compose.yml -f docker-compose.e2e.yml run --rm e2e-smoke
```

### Full Suite (device required)

Uses `network_mode: host` so the container can reach the ESP32 on the LAN and
expose mock servers the device can reach.

```bash
# Set HOST_IP to your machine's LAN IP
export HOST_IP=192.168.1.100

# From config-ui/ directory
docker compose -f docker-compose.yml -f docker-compose.e2e.yml run --rm e2e

# Run a specific tier
docker compose -f docker-compose.yml -f docker-compose.e2e.yml run --rm e2e \
  npx playwright test tests/tier2-api-push/

# Run OTA tests only
docker compose -f docker-compose.yml -f docker-compose.e2e.yml run --rm e2e \
  npx playwright test --grep @ota
```

### Build Docker Images

```bash
# From config-ui/ directory
docker compose -f docker-compose.yml -f docker-compose.e2e.yml build e2e e2e-smoke

# Or from e2e/ directory
npm run docker:build
```

## Test Tiers

### Smoke (`tests/smoke/`)

Quick health checks that verify the Config-UI stack is up and running.
No device needed. Runs in ~30 seconds.

- Backend API reachable
- Frontend loads
- Sidebar navigation renders
- MQTT broker connects
- API endpoints return valid responses

### Tier 1 — Full UI (`tests/tier1-full-ui/`)

9 tests that drive Playwright through every form field, creating entities
entirely via the browser UI. These verify the complete user workflow from
pipeline creation through configuration deployment.

| Test | ST | Description |
|------|----|-------------|
| 01-mqtt-passthrough | ST001 | Create pipeline + config via UI, push, verify MQTT passthrough |
| 02-filter-pipeline | ST002 | range_check filter via UI forms |
| 03-transform | ST009 | json_map transform via UI |
| 04-multi-stage | ST014 | Chained pipeline stages via UI |
| 05-http-auth | ST024 | HTTP bearer auth with device + auth profile |
| 06-config-ota | ST022 | Config OTA: push, update, re-push |
| 07-model-ota | ST023 | Upload model via UI, push to device |
| 08-cred-encrypt | ST049 | Encrypted credential push |
| 09-wifi-provision | ST065+ | WiFi credential provisioning via HMAC challenge |

### Tier 2 — API-Seeded (`tests/tier2-api-push/`)

~60 tests that create entities via the REST API (fast), then use the Deploy
page to push configurations and verify device behavior via MQTT. Covers all
system test cases not covered by Tier 1.

| Spec | ST Cases | Description |
|------|----------|-------------|
| filters | ST002-008 | Filter stage types |
| transforms | ST009-013 | Transform stage types |
| mqtt-ingress | ST001,015,021,035 | MQTT subscribe ingress variants |
| http-ingress | ST016,018 | HTTP POST ingress |
| tcp-ingress | ST017,019 | TCP ingress |
| http-auth | ST024-028,032,048,060-061 | HTTP authentication methods |
| tcp-auth | ST029-030,033 | TCP authentication |
| mqtt-auth | ST031,034,051-053,059 | MQTT authentication |
| egress | ST035-041 | Egress output verification |
| cloud-egress | ST042-047 | Cloud provider egress |
| cred-encrypt | ST049-050,058 | Credential encryption |
| ota-config | ST022,062 | Config OTA push + rejection |
| ota-model | ST023,063 | Model OTA push + rejection |
| ble | ST064 | BLE scan (requires beacon) |

## Directory Structure

```
e2e/
├── playwright.config.ts          # Test configuration (3 projects, 1 worker)
├── global-setup.ts               # Start broker, configure backend, cleanup
├── global-teardown.ts            # Cleanup entities, stop broker
├── package.json
├── tsconfig.json
├── .env.example
├── Dockerfile                    # Playwright + mosquitto image
│
├── fixtures/
│   ├── test-base.ts              # Extended test with api + mqtt fixtures
│   ├── api-client.ts             # REST API client (mirrors frontend/lib/api.ts)
│   ├── mqtt-helper.ts            # MQTT subscribe/publish/wait helpers
│   └── st-config-loader.ts       # Reads ST*.json config files
│
├── helpers/
│   ├── config-mapper.ts          # ST*.json → API entity creation calls
│   ├── broker-manager.ts         # Start/stop local Mosquitto
│   ├── mock-servers.ts           # HTTP/TCP listener mocks for egress tests
│   └── cleanup.ts                # Delete e2e_ prefixed entities
│
├── page-objects/
│   ├── sidebar.po.ts             # Sidebar navigation
│   ├── pipelines.po.ts           # Pipeline list, create, editor
│   ├── devices.po.ts             # Device list + create
│   ├── auth-profiles.po.ts       # Auth profile list + create
│   ├── configurations.po.ts      # Configuration list, create, detail
│   ├── deploy.po.ts              # MQTT connect, push config/model
│   ├── models.po.ts              # Model upload + list
│   └── settings.po.ts            # App settings
│
└── tests/
    ├── smoke/                    # Health checks (~30s)
    ├── tier1-full-ui/            # Full browser workflow (9 tests)
    └── tier2-api-push/           # API-seeded push tests (~60 tests)
```

## Writing New Tests

### Adding a Tier 2 test

Tier 2 tests seed entities via the API and push via the Deploy page:

```typescript
import { test, expect } from '../../fixtures/test-base'
import { DeployPO } from '../../page-objects/deploy.po'
import { loadAndSeedSTConfig } from '../../helpers/config-mapper'
import { cleanupE2eEntities } from '../../helpers/cleanup'

test.describe('My new test', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('ST0XX: description', async ({ page, api, mqtt }) => {
    // 1. Seed config from ST JSON
    const st = await loadAndSeedSTConfig(42, api)

    // 2. Push via Deploy page
    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(`mqtt://${process.env.MQTT_HOST}:${process.env.MQTT_PORT}`)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // 3. Verify via MQTT
    if (st.egressTopic) {
      const received = mqtt.subscribeBg(st.egressTopic, 30_000)
      await mqtt.publish(st.ingressTopic!, '{"value":42}')
      const payload = JSON.parse(await received)
      expect(payload).toHaveProperty('value', 42)
    }
  })
})
```

### Naming conventions

- All test entities use the `e2e_` prefix (e.g., `e2e_st001_pipe`) so cleanup can find them
- Config names use `E2E-STXXX` format
- Test files map to system test numbers in their descriptions

## Troubleshooting

### Backend not reachable

Make sure Docker services are running:
```bash
cd config-ui/
docker compose up -d
curl http://localhost:8000/api/settings
```

### MQTT connection refused

Mosquitto is started automatically by `global-setup.ts`. If it fails:
```bash
# Check if port 1883 is already in use
ss -tlnp | grep 1883

# Start manually
mosquitto -p 1883 -v
```

### Device not responding

- Verify the device is on the same WiFi network as the host
- Check that `HOST_IP` in `.env` is set to your LAN IP (not `127.0.0.1`)
- Confirm system test firmware is flashed: `cd iotesp32 && idf.py flash`
- Check device serial output: `idf.py monitor`

### Tests timing out

- Increase `DEVICE_ACK_TIMEOUT` and `MESSAGE_TIMEOUT` in `.env`
- Run with `--debug` to step through interactively
- Check the HTML report: `npx playwright show-report`

### Docker permission denied

Make sure your user is in the `docker` group:
```bash
sudo usermod -aG docker $USER
# Log out and back in
```
