// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API-Seeded Tests: Config OTA (ST022, ST062)
 * @tags @ota
 */

import { test, expect } from '../../fixtures/test-base'
import { DeployPO } from '../../page-objects/deploy.po'
import { loadAndSeedSTConfig } from '../../helpers/config-mapper'
import { cleanupE2eEntities } from '../../helpers/cleanup'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const HOST_IP = process.env.HOST_IP ?? MQTT_HOST
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`
const DEVICE_BROKER = `mqtt://${HOST_IP}:${MQTT_PORT}`

test.describe('Tier 2: Config OTA @ota', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('ST022: config OTA push and verify', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(22, api)

    // Subscribe for ACK BEFORE pushing
    const ackSub = mqtt.subscribeBg('config/ack', 30_000)
    await ackSub.ready

    // Push initial config
    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // Wait for ACK
    const ack = await ackSub.result
    const ackPayload = JSON.parse(ack)
    expect(ackPayload.status).toBe('ok')

    // Verify passthrough
    const raw = await mqtt.publishUntilResponse({
      pubTopic: st.ingressTopic!,
      pubPayload: '{"value":42}',
      subTopic: st.egressTopic!,
      timeoutMs: 30_000,
      intervalMs: 2_000,
    })
    const payload = JSON.parse(raw)
    expect(payload).toHaveProperty('value', 42)

    // Update pipeline: add unit_convert stage
    await api.updatePipeline(`e2e_${st.originalConfig.pipelines[0].id}`, {
      id: `e2e_${st.originalConfig.pipelines[0].id}`,
      exec: 'dedicated',
      ingress: {
        type: 'mqtt_sub',
        config: { broker: DEVICE_BROKER, topic: st.ingressTopic!, qos: 0 },
      },
      stages: [{
        type: 'transform',
        name: 'unit_convert',
        config: { field: 'celsius', label: 'fahrenheit', m: 1.8, b: 32 },
      }],
      egress: [{ type: 'mqtt_pub', config: { broker: DEVICE_BROKER, topic: st.egressTopic!, qos: 0 } }],
    })

    // Save new version and re-push
    await api.saveConfigurationVersion(st.configId, st.namedConfig.mappings, 'v2 with transform')

    // Subscribe for ACK BEFORE re-pushing
    const ackSub2 = mqtt.subscribeBg('config/ack', 30_000)
    await ackSub2.ready

    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    if (!(await deploy.isConnected())) {
      await deploy.connectMqtt(BROKER_URL)
    }
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // Verify OTA update ACK
    const ack2 = await ackSub2.result
    const ackPayload2 = JSON.parse(ack2)
    expect(ackPayload2.status).toBe('ok')

    // Verify transform active: celsius → fahrenheit
    const raw2 = await mqtt.publishUntilResponse({
      pubTopic: st.ingressTopic!,
      pubPayload: '{"celsius":0}',
      subTopic: st.egressTopic!,
      timeoutMs: 30_000,
      intervalMs: 2_000,
    })
    const payload2 = JSON.parse(raw2)
    expect(payload2).toHaveProperty('fahrenheit', 32)
  })

  test('ST062: config OTA rejection (invalid HMAC)', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(22, api, 'st062') // reuse ST022 config shape with unique key

    // Subscribe for initial ACK BEFORE pushing
    const ackSub = mqtt.subscribeBg('config/ack', 30_000)
    await ackSub.ready

    // Push valid config first using per-device key (e2e_test_device)
    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // Wait for initial ACK
    const ack = await ackSub.result
    expect(JSON.parse(ack).status).toBe('ok')

    // Subscribe for NACK BEFORE re-pushing with wrong on-the-fly key
    const nackSub = mqtt.subscribeBg('config/ack', 30_000, (raw) => {
      try {
        const p = JSON.parse(raw)
        return p.status === 'hmac_failed' || p.status === 'error'
      } catch { return false }
    })
    await nackSub.ready

    // Re-push with wrong HMAC key (on-the-fly override)
    await api.saveConfigurationVersion(st.configId, st.namedConfig.mappings, 'v2 bad hmac')
    const pushResult = await api.pushConfigurationMqtt(
      st.configId,
      undefined,
      undefined,
      'a'.repeat(64),
    )
    expect(pushResult.status).toBe('sent')

    // Expect NACK with hmac_failed
    const nack = await nackSub.result
    const nackPayload = JSON.parse(nack)
    expect(['hmac_failed', 'error']).toContain(nackPayload.status)
  })
})
