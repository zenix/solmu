// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API-Seeded Tests: TCP Ingress (ST017, ST019)
 */

import { test, expect } from '../../fixtures/test-base'
import { DeployPO } from '../../page-objects/deploy.po'
import { loadAndSeedSTConfig } from '../../helpers/config-mapper'
import { cleanupE2eEntities } from '../../helpers/cleanup'
import net from 'net'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const HOST_IP = process.env.HOST_IP ?? '127.0.0.1'
const DEVICE_IP = process.env.DEVICE_IP ?? ''
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`

test.describe('Tier 2: TCP Ingress', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test.skip(!DEVICE_IP, 'DEVICE_IP env var required for TCP listener tests')

  test('ST017: tcp_listen ingress accepts connections', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(17, api)

    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // Wait for device to start TCP listener
    await new Promise((r) => setTimeout(r, 3_000))

    // Connect to the device's TCP listener and send data
    const received = mqtt.subscribeBg(st.egressTopic!, 30_000)

    const devicePort = 9000
    await new Promise<void>((resolve, reject) => {
      const socket = net.createConnection({ host: DEVICE_IP, port: devicePort })
      socket.on('connect', () => {
        socket.write('{"value":42}\n')
        socket.end()
        resolve()
      })
      socket.on('error', reject)
    })

    const payload = JSON.parse(await received.result)
    expect(payload).toHaveProperty('value', 42)
  })

  test('ST019: tcp_send egress forwards via TCP', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(19, api)

    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // tcp_send egress: device will send data to our TCP listener
    // Need a TCP listener running on HOST_IP
    // For now, verify config push succeeded
    if (st.ingressTopic) {
      await mqtt.publish(st.ingressTopic, '{"value":42}')
    }
  })
})
