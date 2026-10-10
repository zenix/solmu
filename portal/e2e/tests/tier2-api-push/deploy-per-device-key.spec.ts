// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API Tests: Config push with per-device HMAC key
 *
 * Tests the HMAC key resolution chain:
 * on-the-fly key > per-device key > reject
 */

import { test, expect } from '../../fixtures/test-base'
import { loadAndSeedSTConfig } from '../../helpers/config-mapper'
import { cleanupE2eEntities } from '../../helpers/cleanup'
import { readHmacKey } from '../../fixtures/st-config-loader'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`

const DEVICE_WITH_KEY = 'e2e_deploy_keyed'
const DEVICE_NO_KEY = 'e2e_deploy_nokey'

test.describe('Tier 2: Deploy with per-device HMAC key', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test.beforeAll(async () => {
    const api = new (await import('../../fixtures/api-client')).ApiClient()
    const hmacKey = readHmacKey()

    // Device with correct per-device HMAC key
    try {
      await api.addEdgeDevice({
        id: DEVICE_WITH_KEY,
        label: 'Keyed Device',
        hmac_key_hex: hmacKey,
        topic_prefix: 'config',
      })
    } catch {
      await api.updateEdgeDevice(DEVICE_WITH_KEY, {
        hmac_key_hex: hmacKey,
        topic_prefix: 'config',
      })
    }

    // Device without HMAC key
    try {
      await api.addEdgeDevice({ id: DEVICE_NO_KEY, label: 'No Key Device' })
    } catch { /* exists */ }
  })

  test('push with per-device stored key succeeds', async ({ api, mqtt }) => {
    const st = await loadAndSeedSTConfig(22, api, 'dk1')
    await api.saveConfigurationVersion(st.configId, st.namedConfig.mappings, 'v1')

    await api.connectMqtt(BROKER_URL)

    // Verify backend publishes to config/update (key resolution worked)
    const updateSub = mqtt.subscribeBg('config/update', 15_000)
    await updateSub.ready

    const push = await api.pushConfigurationMqtt(st.configId, undefined, DEVICE_WITH_KEY)
    expect(push.status).toBe('sent')

    const msg = await updateSub.result
    const parsed = JSON.parse(msg)
    expect(parsed).toHaveProperty('hmac')  // HMAC present = key was resolved
    expect(parsed).toHaveProperty('json')
  })

  test('push with on-the-fly key succeeds', async ({ api, mqtt }) => {
    const st = await loadAndSeedSTConfig(22, api, 'dk2')
    await api.saveConfigurationVersion(st.configId, st.namedConfig.mappings, 'v1')

    await api.connectMqtt(BROKER_URL)

    // Verify backend publishes with HMAC (on-the-fly key was used)
    const updateSub = mqtt.subscribeBg('config/update', 15_000)
    await updateSub.ready

    const hmacKey = readHmacKey()
    const push = await api.pushConfigurationMqtt(st.configId, undefined, undefined, hmacKey)
    expect(push.status).toBe('sent')

    const msg = await updateSub.result
    const parsed = JSON.parse(msg)
    expect(parsed).toHaveProperty('hmac')
    expect(parsed).toHaveProperty('json')
  })

  test('push rejects when no key available', async ({ api }) => {
    const st = await loadAndSeedSTConfig(22, api, 'dk3')
    await api.saveConfigurationVersion(st.configId, st.namedConfig.mappings, 'v1')

    await api.connectMqtt(BROKER_URL)

    const err = await api.pushConfigurationMqtt(st.configId, undefined, DEVICE_NO_KEY)
      .then(() => null)
      .catch((e: Error) => e)
    expect(err).not.toBeNull()
    expect(err!.message).toContain('HMAC signing key is required')
  })

  test('on-the-fly key overrides per-device key', async ({ api, mqtt }) => {
    const st = await loadAndSeedSTConfig(22, api, 'dk4')
    await api.saveConfigurationVersion(st.configId, st.namedConfig.mappings, 'v1')

    await api.connectMqtt(BROKER_URL)

    // First push with per-device key to capture its HMAC
    const sub1 = mqtt.subscribeBg('config/update', 15_000)
    await sub1.ready
    await api.pushConfigurationMqtt(st.configId, undefined, DEVICE_WITH_KEY)
    const msg1 = JSON.parse(await sub1.result)
    const hmacFromDeviceKey = msg1.hmac

    // Second push with wrong on-the-fly key — HMAC should differ
    const sub2 = mqtt.subscribeBg('config/update', 15_000)
    await sub2.ready
    const push = await api.pushConfigurationMqtt(
      st.configId,
      undefined,
      DEVICE_WITH_KEY,
      'ff'.repeat(32),  // wrong key overrides correct per-device key
    )
    expect(push.status).toBe('sent')

    const msg2 = JSON.parse(await sub2.result)
    expect(msg2).toHaveProperty('hmac')
    // The HMAC must be different — proving the on-the-fly key was used
    expect(msg2.hmac).not.toBe(hmacFromDeviceKey)
  })
})
