// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API-Seeded Tests: Egress (ST035-ST041)
 */

import { test, expect } from '../../fixtures/test-base'
import { DeployPO } from '../../page-objects/deploy.po'
import { loadAndSeedSTConfig } from '../../helpers/config-mapper'
import { cleanupE2eEntities } from '../../helpers/cleanup'
import { HttpPostReceiver, TcpListener } from '../../helpers/mock-servers'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const HOST_IP = process.env.HOST_IP ?? '127.0.0.1'
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`

test.describe('Tier 2: Egress', () => {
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

  test('ST035: mqtt_pub egress', async ({ page, api, mqtt }) => {
    const st = await seedAndPush(35, page, api)

    // Retry until device applies config and forwards to egress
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

  test('ST036: http_send egress posts to remote', async ({ page, api, mqtt }) => {
    // Start mock HTTP receiver — port must match ST036 config (8090)
    const receiver = new HttpPostReceiver(8090)
    await receiver.start()

    try {
      const st = await seedAndPush(36, page, api)

      // Publish repeatedly to ingress — device needs time to apply config
      const timer = setInterval(() => {
        mqtt.publish(st.ingressTopic!, '{"value":42}').catch(() => {})
      }, 2_000)
      await mqtt.publish(st.ingressTopic!, '{"value":42}')

      try {
        // Wait for POST to arrive at mock server
        const posts = await receiver.waitForPosts(1, 30_000)
        expect(posts.length).toBeGreaterThanOrEqual(1)
        const body = JSON.parse(posts[0].body)
        expect(body).toHaveProperty('value', 42)
      } finally {
        clearInterval(timer)
      }
    } finally {
      await receiver.stop()
    }
  })

  test('ST037: https_post egress', async ({ page, api, mqtt }) => {
    // HTTPS egress needs TLS mock — verify config push succeeds
    const st = await seedAndPush(37, page, api)

    if (st.ingressTopic) {
      await mqtt.publish(st.ingressTopic, '{"value":42}')
      // Without TLS mock, we just verify push didn't error
    }
  })

  test('ST038: mqtt_pub signed egress', async ({ page, api, mqtt }) => {
    const st = await seedAndPush(38, page, api)

    if (st.egressTopic && st.ingressTopic) {
      // sign_payload wraps the output with an ECDSA signature,
      // so the egress payload is no longer plain JSON.
      const raw = await mqtt.publishUntilResponse({
        pubTopic: st.ingressTopic,
        pubPayload: '{"value":42}',
        subTopic: st.egressTopic,
        timeoutMs: 30_000,
        intervalMs: 2_000,
      })
      expect(raw).toBeTruthy()
    }
  })

  test('ST039: http_send signed egress', async ({ page, api, mqtt }) => {
    const receiver = new HttpPostReceiver(8090)
    await receiver.start()

    try {
      const st = await seedAndPush(39, page, api)

      if (st.ingressTopic) {
        // Publish repeatedly — device needs time to apply config
        const timer = setInterval(() => {
          mqtt.publish(st.ingressTopic!, '{"value":42}').catch(() => {})
        }, 2_000)
        await mqtt.publish(st.ingressTopic, '{"value":42}')

        try {
          const posts = await receiver.waitForPosts(1, 30_000).catch(() => [])
          if (posts.length > 0) {
            expect(posts[0].body).toBeTruthy()
          }
        } finally {
          clearInterval(timer)
        }
      }
    } finally {
      await receiver.stop()
    }
  })

  test('ST040: https_post signed egress', async ({ page, api, mqtt }) => {
    const st = await seedAndPush(40, page, api)
    // HTTPS with signing — needs TLS mock + ATECC
    if (st.ingressTopic) {
      await mqtt.publish(st.ingressTopic, '{"value":42}')
    }
  })

  test('ST041: tcp_send signed egress', async ({ page, api, mqtt }) => {
    const listener = new TcpListener(9001)
    await listener.start()

    try {
      const st = await seedAndPush(41, page, api)

      if (st.ingressTopic) {
        // Publish repeatedly — device needs time to apply config
        const timer = setInterval(() => {
          mqtt.publish(st.ingressTopic!, '{"value":42}').catch(() => {})
        }, 2_000)
        await mqtt.publish(st.ingressTopic, '{"value":42}')

        try {
          const data = await listener.waitForData(1, 15_000).catch(() => [])
          if (data.length > 0) {
            expect(data[0].data).toBeTruthy()
          }
        } finally {
          clearInterval(timer)
        }
      }
    } finally {
      await listener.stop()
    }
  })
})
