// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API-Seeded Tests: MQTT Ingress (ST001, ST015, ST021)
 */

import { test, expect } from '../../fixtures/test-base'
import { DeployPO } from '../../page-objects/deploy.po'
import { loadAndSeedSTConfig } from '../../helpers/config-mapper'
import { cleanupE2eEntities } from '../../helpers/cleanup'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`

test.describe('Tier 2: MQTT Ingress', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('ST001: basic MQTT passthrough', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(1, api)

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
  })

  test('ST015: multi-pipeline MQTT routing', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(15, api)

    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // Retry until device applies config
    if (st.ingressTopic && st.egressTopic) {
      const raw = await mqtt.publishUntilResponse({
        pubTopic: st.ingressTopic,
        pubPayload: '{"value":1}',
        subTopic: st.egressTopic,
        timeoutMs: 30_000,
        intervalMs: 2_000,
      })
      const payload = JSON.parse(raw)
      expect(payload).toHaveProperty('value')
    }
  })

  test('ST021: mqtt_listen ingress mode', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(21, api)

    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    if (st.ingressTopic && st.egressTopic) {
      // Retry until device applies config
      const raw = await mqtt.publishUntilResponse({
        pubTopic: st.ingressTopic,
        pubPayload: '{"value":42}',
        subTopic: st.egressTopic,
        timeoutMs: 30_000,
        intervalMs: 2_000,
      })
      const payload = JSON.parse(raw)
      expect(payload).toHaveProperty('value', 42)
    }
  })

  // ST035 is tested in egress.spec.ts
})
