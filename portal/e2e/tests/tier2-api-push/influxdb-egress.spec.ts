// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API-Seeded Tests: InfluxDB Egress (ST082)
 *
 * Requires:
 *   - Firmware built with influxdb_send module and flashed to device
 *   - InfluxDB started via docker-compose (run-e2e.sh handles this)
 *
 * Starts a real InfluxDB 2.x container, pushes the ST082 config
 * to the device, publishes MQTT messages, and verifies data arrives in
 * InfluxDB via Flux query.
 */

import { test, expect } from '../../fixtures/test-base'
import { DeployPO } from '../../page-objects/deploy.po'
import { loadAndSeedSTConfig } from '../../helpers/config-mapper'
import { cleanupE2eEntities } from '../../helpers/cleanup'
import { InfluxDbContainer } from '../../helpers/mock-servers'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`

// Match org/bucket from ST082 config (url contains org=iotgw-test&bucket=iotgw)
const influxdb = new InfluxDbContainer({ org: 'iotgw-test', bucket: 'iotgw' })

test.describe('Tier 2: InfluxDB Egress', () => {
  test.beforeAll(async () => {
    // Export token so config-mapper can replace __INFLUXDB_TOKEN__
    process.env.E2E_INFLUXDB_TOKEN = influxdb.token
    await influxdb.start()

    // Verify InfluxDB write+query works (self-test)
    const writeRes = await fetch(influxdb.writeUrl, {
      method: 'POST',
      headers: {
        Authorization: `Token ${influxdb.token}`,
        'Content-Type': 'text/plain',
      },
      body: 'selftest,src=e2e val=1\n',
    })
    if (writeRes.status !== 204) {
      throw new Error(`InfluxDB self-test write failed: ${writeRes.status}`)
    }
  })

  test.afterAll(async () => {
    await influxdb.stop()
    await cleanupE2eEntities()
  })

  test('ST082: influxdb_send egress writes to InfluxDB', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(82, api)

    // Push config to device
    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // Publish MQTT messages to ingress topic — device will forward to InfluxDB
    // ST082 uses batch_count=1 so each message flushes immediately
    const timer = setInterval(() => {
      mqtt.publish(st.ingressTopic!, '{"temperature":23.5,"humidity":61,"location":"lab"}').catch(() => {})
    }, 2_000)
    await mqtt.publish(st.ingressTopic!, '{"temperature":23.5,"humidity":61,"location":"lab"}')

    try {
      // Wait for data to appear in InfluxDB (device needs time to apply config + HTTP POST)
      let count = 0
      const start = Date.now()
      while (count === 0 && Date.now() - start < 45_000) {
        await new Promise((r) => setTimeout(r, 3_000))
        count = await influxdb.queryCount('sensor')
      }

      if (count === 0) {
        // Provide actionable error message
        throw new Error(
          'No data arrived in InfluxDB after 45s. ' +
          'Ensure the device firmware includes the influxdb_send module ' +
          '(rebuild with idf.py build && flash, then ./run-e2e.sh provision).'
        )
      }

      // Verify specific field values
      const tempValue = await influxdb.queryLatestField('sensor', 'temperature')
      expect(tempValue).not.toBeNull()
      expect(parseFloat(tempValue!)).toBeCloseTo(23.5, 1)
    } finally {
      clearInterval(timer)
    }
  })
})
