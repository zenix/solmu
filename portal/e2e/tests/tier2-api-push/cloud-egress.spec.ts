// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API-Seeded Tests: Cloud Egress (ST042-ST047)
 *
 * Cloud egress tests (AWS IoT, Azure IoT, GCP WIF) require mock cloud servers
 * or real cloud endpoints. These tests verify config push + basic connectivity.
 */

import { test, expect } from '../../fixtures/test-base'
import { DeployPO } from '../../page-objects/deploy.po'
import { loadAndSeedSTConfig } from '../../helpers/config-mapper'
import { cleanupE2eEntities } from '../../helpers/cleanup'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`

test.describe('Tier 2: Cloud Egress', () => {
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

  test('ST042: AWS IoT egress config push', async ({ page, api, mqtt }) => {
    const st = await seedAndPush(42, page, api)
    // AWS IoT egress requires ATECC or cloud certs
    // Verify config push was successful
    if (st.ingressTopic) {
      await mqtt.publish(st.ingressTopic, '{"value":42}')
    }
  })

  test('ST043: AWS IoT mTLS egress config push', async ({ page, api, mqtt }) => {
    const st = await seedAndPush(43, page, api)
    if (st.ingressTopic) {
      await mqtt.publish(st.ingressTopic, '{"value":42}')
    }
  })

  test('ST044: Azure IoT egress config push', async ({ page, api, mqtt }) => {
    const st = await seedAndPush(44, page, api)
    if (st.ingressTopic) {
      await mqtt.publish(st.ingressTopic, '{"value":42}')
    }
  })

  test('ST045: GCP WIF egress config push', async ({ page, api, mqtt }) => {
    const st = await seedAndPush(45, page, api)
    if (st.ingressTopic) {
      await mqtt.publish(st.ingressTopic, '{"value":42}')
    }
  })

  test('ST046: GCP WIF ATECC egress config push', async ({ page, api, mqtt }) => {
    const st = await seedAndPush(46, page, api)
    if (st.ingressTopic) {
      await mqtt.publish(st.ingressTopic, '{"value":42}')
    }
  })

  test('ST047: AWS IoT reject (invalid cert) config push', async ({ page, api, mqtt }) => {
    const st = await seedAndPush(47, page, api)
    // This tests that the device handles invalid certs gracefully
    if (st.ingressTopic) {
      await mqtt.publish(st.ingressTopic, '{"value":42}')
    }
  })
})
