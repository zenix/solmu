// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Playwright global setup — runs once before all tests.
 *
 * 1. Verify Docker containers are running
 * 2. Start Mosquitto on host
 * 3. Configure backend HMAC key
 * 4. Configure default MQTT broker URL
 * 5. Clean up leftover e2e_ entities
 */

import { startBroker } from './helpers/broker-manager'
import { cleanupE2eEntities } from './helpers/cleanup'
import { ApiClient } from './fixtures/api-client'
import { readHmacKey } from './fixtures/st-config-loader'

const BACKEND_URL = process.env.BACKEND_URL ?? 'http://localhost:8000'
const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = parseInt(process.env.MQTT_PORT ?? '1883', 10)
const HOST_IP = process.env.HOST_IP ?? MQTT_HOST

async function globalSetup() {
  console.log('\n[global-setup] Starting E2E test setup...\n')

  // 1. Verify backend is reachable
  console.log('[global-setup] Checking backend health...')
  for (let attempt = 0; attempt < 10; attempt++) {
    try {
      const res = await fetch(`${BACKEND_URL}/api/settings`)
      if (res.ok) {
        console.log('[global-setup] Backend is healthy')
        break
      }
    } catch {
      // retry
    }
    if (attempt === 9) {
      throw new Error(
        `Backend not reachable at ${BACKEND_URL}/api/settings after 10 attempts. ` +
        'Make sure Docker containers are running: cd config-ui && docker compose up -d',
      )
    }
    await new Promise((r) => setTimeout(r, 2_000))
  }

  // 2. Start Mosquitto (skip if Docker mosquitto service is already running)
  console.log(`[global-setup] Checking Mosquitto on port ${MQTT_PORT}...`)
  try {
    await startBroker(MQTT_PORT)
  } catch (err) {
    console.log(`[global-setup] Mosquitto start skipped (port ${MQTT_PORT} likely managed by Docker):`, err)
  }

  // 3. Configure MQTT broker + clean up + create per-device edge device
  const api = new ApiClient()
  try {
    console.log('[global-setup] Configuring MQTT broker settings...')
    await api.updateSettings({
      default_mqtt_broker: `mqtt://${HOST_IP}:${MQTT_PORT}`,
      ota_broker: `mqtt://${HOST_IP}:${MQTT_PORT}`,
    })
    console.log('[global-setup] Settings updated')
  } catch (err) {
    console.warn('[global-setup] Warning: Could not configure settings:', err)
  }

  // 4. Clean up leftover entities from previous runs (BEFORE creating test device)
  console.log('[global-setup] Cleaning up leftover e2e entities...')
  const cleaned = await cleanupE2eEntities(api)
  const total = Object.values(cleaned).reduce((a, b) => a + b, 0)
  if (total > 0) {
    console.log(`[global-setup] Cleaned up ${total} entities:`, cleaned)
  } else {
    console.log('[global-setup] No leftover entities found')
  }

  // 5. Create edge device with per-device HMAC key (AFTER cleanup so it doesn't get deleted)
  try {
    const hmacKey = readHmacKey()
    console.log('[global-setup] Creating e2e_test_device with per-device HMAC key...')
    try {
      await api.addEdgeDevice({
        id: 'e2e_test_device',
        label: 'E2E Test Device',
        hmac_key_hex: hmacKey,
        topic_prefix: 'config',
      })
    } catch (err: any) {
      if (err?.message?.includes('409')) {
        await api.updateEdgeDevice('e2e_test_device', {
          hmac_key_hex: hmacKey,
          topic_prefix: 'config',
        })
      } else {
        throw err
      }
    }
    console.log('[global-setup] Edge device ready')
  } catch (err) {
    console.warn('[global-setup] Warning: Could not create edge device:', err)
  }

  console.log('\n[global-setup] Setup complete\n')
}

export default globalSetup
