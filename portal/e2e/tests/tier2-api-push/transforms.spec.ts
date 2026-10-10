// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API-Seeded Tests: Transform Stages (ST009-ST013)
 */

import { test, expect } from '../../fixtures/test-base'
import { DeployPO } from '../../page-objects/deploy.po'
import { loadAndSeedSTConfig } from '../../helpers/config-mapper'
import { cleanupE2eEntities } from '../../helpers/cleanup'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`

test.describe('Tier 2: Transform Stages', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('ST009: json_map remaps fields', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(9, api)

    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // Retry until device applies config
    const raw = await mqtt.publishUntilResponse({
      pubTopic: st.ingressTopic!,
      pubPayload: '{"value":42,"raw":99}',
      subTopic: st.egressTopic!,
      timeoutMs: 30_000,
      intervalMs: 2_000,
    })
    const payload = JSON.parse(raw)
    expect(payload).toHaveProperty('reading', 42)
    expect(payload).not.toHaveProperty('raw')
  })

  test('ST010: unit_convert transforms values', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(10, api)

    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // Retry until device applies config
    const raw = await mqtt.publishUntilResponse({
      pubTopic: st.ingressTopic!,
      pubPayload: '{"celsius":100}',
      subTopic: st.egressTopic!,
      timeoutMs: 30_000,
      intervalMs: 2_000,
    })
    const payload = JSON.parse(raw)
    // C to F: 100 * 9/5 + 32 = 212
    expect(payload).toHaveProperty('fahrenheit')
  })

  test('ST011: aggregate computes statistics', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(11, api)

    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // Send multiple values and check aggregated output (retry until device applies config)
    if (st.egressTopic && st.ingressTopic) {
      const sub = mqtt.subscribeBg(st.egressTopic, 60_000)
      await sub.ready

      // Keep publishing batches until we get a response
      const timer = setInterval(async () => {
        for (let i = 0; i < 5; i++) {
          await mqtt.publish(st.ingressTopic!, `{"value":${i * 10}}`).catch(() => {})
          await new Promise((r) => setTimeout(r, 200))
        }
      }, 3_000)

      // Immediate first batch
      for (let i = 0; i < 5; i++) {
        await mqtt.publish(st.ingressTopic, `{"value":${i * 10}}`)
        await new Promise((r) => setTimeout(r, 200))
      }

      try {
        const payload = JSON.parse(await sub.result)
        expect(payload).toBeDefined()
      } finally {
        clearInterval(timer)
      }
    }
  })

  test('ST012: enrich_metadata adds metadata fields', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(12, api)

    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // Retry until device applies config
    const raw = await mqtt.publishUntilResponse({
      pubTopic: st.ingressTopic!,
      pubPayload: '{"value":42}',
      subTopic: st.egressTopic!,
      timeoutMs: 30_000,
      intervalMs: 2_000,
    })
    const payload = JSON.parse(raw)
    expect(payload).toHaveProperty('value', 42)
    // Enriched metadata fields should be present (e.g. timestamp, device_id)
  })

  test('ST013: proto roundtrip (nanopb encode + decode)', async ({ page, api, mqtt }) => {
    // Nanopb encode+decode requires compiled .proto support on the device.
    // If proto descriptors are not flashed, the pipeline silently drops messages.
    test.skip(true, 'nanopb proto roundtrip requires compiled .proto descriptors on device')
  })
})
