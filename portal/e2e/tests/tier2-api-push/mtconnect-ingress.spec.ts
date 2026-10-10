// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API-Seeded Tests: MTConnect Ingress (ST073, ST074)
 *
 * Seeds pipeline + device + configuration via API, deploys to device via MQTT,
 * runs a mock MTConnect agent, and verifies data items arrive on the egress topic.
 */

import { test, expect } from '../../fixtures/test-base'
import { DeployPO } from '../../page-objects/deploy.po'
import { MtconnectMockAgent } from '../../helpers/mock-servers'
import { loadAndSeedSTConfig } from '../../helpers/config-mapper'
import { cleanupE2eEntities } from '../../helpers/cleanup'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const HOST_IP = process.env.HOST_IP ?? '127.0.0.1'
const DEVICE_IP = process.env.DEVICE_IP ?? ''
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`

// The mock agent port must match what the ST config rewrites to (HOST_IP:8080)
const MOCK_AGENT_PORT = 8080

test.describe('Tier 2: MTConnect Ingress', () => {
  let mockAgent: MtconnectMockAgent

  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test.skip(!DEVICE_IP, 'DEVICE_IP env var required for MTConnect ingress tests')

  test('ST073: mtconnect current mode polls and forwards data items', async ({ page, api, mqtt }) => {
    mockAgent = new MtconnectMockAgent(MOCK_AGENT_PORT, {
      deviceName: 'MockDevice',
      dataItems: [
        { name: 'SpindleSpeed', id: 'ss1', value: '12000', category: 'Samples', component: 'Rotary' },
      ],
    })
    await mockAgent.start()

    try {
      const st = await loadAndSeedSTConfig(73, api)

      const deploy = new DeployPO(page)
      await deploy.navigateTo()
      await deploy.selectConfiguration(st.configName)
      await deploy.connectMqtt(BROKER_URL)
      await deploy.clickPushMqtt()
      await deploy.waitForPushStatus('sent')

      // Subscribe to egress topic and wait for a data item message
      const egressTopic = st.egressTopic ?? 'gw/st073/out'
      const sub = mqtt.subscribeBg(egressTopic, 30_000, (payload) => {
        try {
          const parsed = JSON.parse(payload)
          return parsed.n === 'SpindleSpeed'
        } catch {
          return false
        }
      })
      await sub.ready

      const payload = JSON.parse(await sub.result)
      expect(payload).toHaveProperty('n', 'SpindleSpeed')
      expect(payload).toHaveProperty('v', '12000')
      expect(payload).toHaveProperty('cat', 'Samples')
      expect(mockAgent.getRequestCount()).toBeGreaterThan(0)
    } finally {
      await mockAgent.stop()
    }
  })

  test('ST074: mtconnect sample mode with sequence tracking', async ({ page, api, mqtt }) => {
    mockAgent = new MtconnectMockAgent(MOCK_AGENT_PORT, {
      deviceName: 'MockDevice',
    })
    await mockAgent.start()

    try {
      const st = await loadAndSeedSTConfig(74, api)

      const deploy = new DeployPO(page)
      await deploy.navigateTo()
      await deploy.selectConfiguration(st.configName)
      await deploy.connectMqtt(BROKER_URL)
      await deploy.clickPushMqtt()
      await deploy.waitForPushStatus('sent')

      // Collect messages over multiple poll cycles
      const egressTopic = st.egressTopic ?? 'gw/st074/out'
      const messages = await mqtt.collectMessages(egressTopic, 15_000)

      expect(messages.length).toBeGreaterThan(0)

      // Verify at least one message has expected MTConnect structure
      const parsed = JSON.parse(messages[0])
      expect(parsed).toHaveProperty('n')
      expect(parsed).toHaveProperty('v')
      expect(parsed).toHaveProperty('ts')

      // Verify multiple polls happened (sample mode tracks sequence)
      expect(mockAgent.getRequestCount()).toBeGreaterThanOrEqual(2)
    } finally {
      await mockAgent.stop()
    }
  })
})
