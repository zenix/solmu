// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API Tests: Topic prefix resolution chain
 *
 * Tests the priority chain:
 * explicit prefix > per-device prefix > MQTT default > "config" fallback
 */

import { test, expect } from '../../fixtures/test-base'
import { loadAndSeedSTConfig } from '../../helpers/config-mapper'
import { cleanupE2eEntities } from '../../helpers/cleanup'
import { readHmacKey } from '../../fixtures/st-config-loader'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`

test.describe('Tier 2: Topic prefix resolution', () => {
  const hmacKey = readHmacKey()

  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('explicit prefix overrides per-device prefix', async ({ api, mqtt }) => {
    // Create device with prefix "device_prefix"
    try {
      await api.addEdgeDevice({
        id: 'e2e_prefix_device',
        hmac_key_hex: hmacKey,
        topic_prefix: 'device_prefix',
      })
    } catch {
      await api.updateEdgeDevice('e2e_prefix_device', {
        hmac_key_hex: hmacKey,
        topic_prefix: 'device_prefix',
      })
    }

    const st = await loadAndSeedSTConfig(22, api, 'tp1')
    await api.saveConfigurationVersion(st.configId, st.namedConfig.mappings, 'v1')
    await api.connectMqtt(BROKER_URL)

    // Subscribe on the EXPLICIT prefix topic to verify backend publishes there
    const updateSub = mqtt.subscribeBg('explicit_prefix/update', 15_000)
    await updateSub.ready

    // Push with explicit prefix — should override device's "device_prefix"
    const push = await api.pushConfigurationMqtt(
      st.configId,
      'explicit_prefix',
      'e2e_prefix_device',
    )
    expect(push.status).toBe('sent')

    // Verify the config was published on the explicit prefix topic
    const msg = await updateSub.result
    expect(msg).toBeDefined()
    const parsed = JSON.parse(msg)
    expect(parsed).toHaveProperty('json')
  })

  test('per-device prefix used when no explicit prefix', async ({ api, mqtt }) => {
    try {
      await api.addEdgeDevice({
        id: 'e2e_prefix_device2',
        hmac_key_hex: hmacKey,
        topic_prefix: 'myprefix',
      })
    } catch {
      await api.updateEdgeDevice('e2e_prefix_device2', {
        hmac_key_hex: hmacKey,
        topic_prefix: 'myprefix',
      })
    }

    const st = await loadAndSeedSTConfig(22, api, 'tp2')
    await api.saveConfigurationVersion(st.configId, st.namedConfig.mappings, 'v1')
    await api.connectMqtt(BROKER_URL)

    // Subscribe on the per-device prefix topic to verify backend publishes there
    const updateSub = mqtt.subscribeBg('myprefix/update', 15_000)
    await updateSub.ready

    // Push without explicit prefix — should use device's "myprefix" prefix
    const push = await api.pushConfigurationMqtt(
      st.configId,
      undefined,
      'e2e_prefix_device2',
    )
    expect(push.status).toBe('sent')

    // Verify the config was published on the per-device prefix topic
    const msg = await updateSub.result
    expect(msg).toBeDefined()
    const parsed = JSON.parse(msg)
    expect(parsed).toHaveProperty('json')
  })

  test('default MQTT prefix used as fallback', async ({ api, mqtt }) => {
    // Device without topic_prefix
    try {
      await api.addEdgeDevice({
        id: 'e2e_prefix_noprefix',
        hmac_key_hex: hmacKey,
      })
    } catch {
      await api.updateEdgeDevice('e2e_prefix_noprefix', {
        hmac_key_hex: hmacKey,
        topic_prefix: '',
      })
    }

    const st = await loadAndSeedSTConfig(22, api, 'tp3')
    await api.saveConfigurationVersion(st.configId, st.namedConfig.mappings, 'v1')
    await api.connectMqtt(BROKER_URL)

    // The default should fall through to MQTT service default or "config"
    // Subscribe on wildcard to catch whichever prefix is used
    const updateSub = mqtt.subscribeBg('+/update', 15_000)
    await updateSub.ready

    const push = await api.pushConfigurationMqtt(
      st.configId,
      undefined,
      'e2e_prefix_noprefix',
    )
    expect(push.status).toBe('sent')

    // Verify the config was published (on some prefix)
    const msg = await updateSub.result
    expect(msg).toBeDefined()
    const parsed = JSON.parse(msg)
    expect(parsed).toHaveProperty('json')
  })
})
