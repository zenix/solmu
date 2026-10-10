// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API-Seeded Tests: Filter Stages (ST002-ST008)
 *
 * Each test seeds a ST config via API, pushes via Deploy page,
 * then verifies the filter behavior over MQTT.
 */

import { test, expect } from '../../fixtures/test-base'
import { DeployPO } from '../../page-objects/deploy.po'
import { loadAndSeedSTConfig } from '../../helpers/config-mapper'
import { cleanupE2eEntities } from '../../helpers/cleanup'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`

test.describe('Tier 2: Filter Stages', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('ST002: range_check filter passes in-range values', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(2, api)

    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // In-range passes (retry until device applies config)
    const raw = await mqtt.publishUntilResponse({
      pubTopic: st.ingressTopic!,
      pubPayload: '{"value":50}',
      subTopic: st.egressTopic!,
      timeoutMs: 30_000,
      intervalMs: 2_000,
    })
    const payload = JSON.parse(raw)
    expect(payload).toHaveProperty('value', 50)

    // Out-of-range filtered
    await mqtt.assertNoMessage(st.egressTopic!, 6_000, async () => {
      await mqtt.publish(st.ingressTopic!, '{"value":9999}')
    })
  })

  test('ST004: deduplicate filter suppresses duplicates', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(4, api)

    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // First message passes (retry until device applies config)
    const raw = await mqtt.publishUntilResponse({
      pubTopic: st.ingressTopic!,
      pubPayload: '{"value":42}',
      subTopic: st.egressTopic!,
      timeoutMs: 30_000,
      intervalMs: 2_000,
    })
    const payload = JSON.parse(raw)
    expect(payload).toHaveProperty('value', 42)

    // Duplicate suppressed
    await mqtt.assertNoMessage(st.egressTopic!, 6_000, async () => {
      await mqtt.publish(st.ingressTopic!, '{"value":42}')
    })

    // Different value passes
    const received2 = mqtt.subscribeBg(st.egressTopic!, 30_000)
    await received2.ready
    await mqtt.publish(st.ingressTopic!, '{"value":43}')
    const payload2 = JSON.parse(await received2.result)
    expect(payload2).toHaveProperty('value', 43)
  })

  test('ST005: rate_limit filter enforces rate', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(5, api)

    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // First message passes (retry until device applies config)
    const raw = await mqtt.publishUntilResponse({
      pubTopic: st.ingressTopic!,
      pubPayload: '{"value":1}',
      subTopic: st.egressTopic!,
      timeoutMs: 30_000,
      intervalMs: 2_000,
    })
    const payload = JSON.parse(raw)
    expect(payload).toHaveProperty('value', 1)

    // Exhaust remaining tokens (max_tokens=3, 1 consumed by publishUntilResponse)
    await mqtt.publish(st.ingressTopic!, '{"value":10}')
    await mqtt.publish(st.ingressTopic!, '{"value":11}')
    // Brief pause for device to process token-consuming messages
    await new Promise((r) => setTimeout(r, 1_500))

    // Bucket now empty (refill_ms=600000) — next message should be rate-limited
    await mqtt.assertNoMessage(st.egressTopic!, 5_000, async () => {
      await mqtt.publish(st.ingressTopic!, '{"value":2}')
    })
  })

  test('ST006: topic_match filter selects by topic', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(6, api)

    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // Matching topic passes (retry until device applies config)
    if (st.egressTopic) {
      const raw = await mqtt.publishUntilResponse({
        pubTopic: st.ingressTopic!,
        pubPayload: '{"value":1}',
        subTopic: st.egressTopic,
        timeoutMs: 30_000,
        intervalMs: 2_000,
      })
      const payload = JSON.parse(raw)
      expect(payload).toHaveProperty('value')
    }
  })

  test('ST007: change_detect filter passes only changed values', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(7, api)

    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // First value passes (retry until device applies config)
    const raw = await mqtt.publishUntilResponse({
      pubTopic: st.ingressTopic!,
      pubPayload: '{"value":10}',
      subTopic: st.egressTopic!,
      timeoutMs: 30_000,
      intervalMs: 2_000,
    })
    const payload = JSON.parse(raw)
    expect(payload).toHaveProperty('value', 10)

    // Same value suppressed
    await mqtt.assertNoMessage(st.egressTopic!, 6_000, async () => {
      await mqtt.publish(st.ingressTopic!, '{"value":10}')
    })

    // Changed value passes
    const received2 = mqtt.subscribeBg(st.egressTopic!, 30_000)
    await received2.ready
    await mqtt.publish(st.ingressTopic!, '{"value":20}')
    const payload2 = JSON.parse(await received2.result)
    expect(payload2).toHaveProperty('value', 20)
  })

  test('ST008: device_filter selects by device ID', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(8, api)

    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    if (st.egressTopic && st.ingressTopic && st.devices.length > 0) {
      // Firmware extracts device_id from the last MQTT topic segment.
      // Publish with the allowed device ID so the filter passes it through.
      const allowedDeviceId = st.devices[0].id
      const pubTopic = st.ingressTopic.replace(/\/pass$/, `/${allowedDeviceId}`)

      const raw = await mqtt.publishUntilResponse({
        pubTopic,
        pubPayload: '{"value":1}',
        subTopic: st.egressTopic,
        timeoutMs: 30_000,
        intervalMs: 2_000,
      })
      const payload = JSON.parse(raw)
      expect(payload).toHaveProperty('value')
    }
  })
})
