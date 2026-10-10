// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API-Seeded Tests: BLE Scan (ST064)
 *
 * Requires a Ruuvi tag or other BLE beacon in range.
 * Skipped by default if BLE_AVAILABLE env var is not set.
 */

import { test, expect } from '../../fixtures/test-base'
import { DeployPO } from '../../page-objects/deploy.po'
import { loadAndSeedSTConfig } from '../../helpers/config-mapper'
import { cleanupE2eEntities } from '../../helpers/cleanup'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`

const BLE_AVAILABLE = process.env.BLE_AVAILABLE === 'true'

test.describe('Tier 2: BLE Scan', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('ST064: BLE scan ingress (Ruuvi tag)', async ({ page, api, mqtt }) => {
    test.skip(!BLE_AVAILABLE, 'No BLE beacon available — set BLE_AVAILABLE=true to enable')

    const st = await loadAndSeedSTConfig(64, api)

    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // Wait for BLE scan data to appear on egress
    if (st.egressTopic) {
      const received = mqtt.subscribeBg(st.egressTopic, 60_000)
      const payload = JSON.parse(await received.result)
      // Ruuvi data should have temperature, humidity, pressure
      expect(payload).toHaveProperty('temperature')
    }
  })
})
