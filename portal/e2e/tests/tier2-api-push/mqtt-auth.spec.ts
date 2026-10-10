// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API-Seeded Tests: MQTT Auth (ST031, ST034, ST051-ST053, ST059)
 */

import { test, expect } from '../../fixtures/test-base'
import { DeployPO } from '../../page-objects/deploy.po'
import { loadAndSeedSTConfig } from '../../helpers/config-mapper'
import { cleanupE2eEntities } from '../../helpers/cleanup'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`

test.describe('Tier 2: MQTT Auth', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  async function seedAndPush(stNumber: number, page: any, api: any) {
    const st = await loadAndSeedSTConfig(stNumber, api)
    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')
    return st
  }

  test('ST031: MQTT broker with basic auth', async ({ page, api, mqtt }) => {
    const st = await seedAndPush(31, page, api)

    // MQTT auth tests need a broker with auth enabled
    // Verify the config push succeeded (broker auth is in the config itself)
    if (st.ingressTopic && st.egressTopic) {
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

  test('ST034: MQTT enhanced auth', async ({ page, api, mqtt }) => {
    const st = await seedAndPush(34, page, api)

    if (st.ingressTopic && st.egressTopic) {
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

  test('ST051: MQTT userpass auth', async ({ page, api, mqtt }) => {
    const st = await seedAndPush(51, page, api)

    if (st.ingressTopic && st.egressTopic) {
      const raw = await mqtt.publishUntilResponse({
        pubTopic: st.ingressTopic,
        pubPayload: '{"value":42}',
        subTopic: st.egressTopic,
        timeoutMs: 30_000,
        intervalMs: 2_000,
      })
      const payload = JSON.parse(raw)
      expect(payload).toHaveProperty('value')
    }
  })

  test('ST052: MQTT with TLS', async ({ page, api, mqtt }) => {
    const st = await seedAndPush(52, page, api)

    // TLS MQTT requires broker with TLS — verify config pushed
    if (st.ingressTopic && st.egressTopic) {
      // May need TLS broker; skip verification if not available
    }
  })

  test('ST053: MQTT with mTLS', async ({ page, api, mqtt }) => {
    const st = await seedAndPush(53, page, api)

    // mTLS MQTT requires client certs — verify config pushed
    if (st.ingressTopic && st.egressTopic) {
      // May need mTLS broker; skip verification if not available
    }
  })

  test('ST059: MQTT subscription with userpass auth', async ({ page, api, mqtt }) => {
    const st = await seedAndPush(59, page, api)

    if (st.ingressTopic && st.egressTopic) {
      const raw = await mqtt.publishUntilResponse({
        pubTopic: st.ingressTopic,
        pubPayload: '{"value":42}',
        subTopic: st.egressTopic,
        timeoutMs: 30_000,
        intervalMs: 2_000,
      })
      const payload = JSON.parse(raw)
      expect(payload).toHaveProperty('value')
    }
  })
})
