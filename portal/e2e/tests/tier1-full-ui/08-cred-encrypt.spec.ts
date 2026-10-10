// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 1 Full UI Test: ST049 Encrypted Credential
 *
 * Creates a pipeline with encrypted PSK credential via UI,
 * pushes config, verifies authentication works with encrypted cred.
 */

import { test, expect } from '../../fixtures/test-base'
import { DeployPO } from '../../page-objects/deploy.po'
import { loadAndSeedSTConfig } from '../../helpers/config-mapper'
import { cleanupE2eEntities } from '../../helpers/cleanup'
import fs from 'fs'
import path from 'path'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`
const DEVICE_IP = process.env.DEVICE_IP ?? ''

test.describe('ST049: Credential Encryption via Full UI', () => {
  // Credential encryption requires the physical device with ATECC608B
  test.skip(!DEVICE_IP, 'DEVICE_IP not set — skipping hardware-dependent cred-encrypt test')
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('seed config with encrypted credential, push, verify auth', async ({ page, api, mqtt }) => {
    // 1. Seed ST049 config via API (includes encrypted credential)
    let st: Awaited<ReturnType<typeof loadAndSeedSTConfig>>
    try {
      st = await loadAndSeedSTConfig(49, api)
    } catch (err: any) {
      const errMsg = `[tier1-ST049] loadAndSeedSTConfig FAILED:\n${err?.stack ?? err?.message ?? String(err)}`
      console.error(errMsg)
      try {
        const errFile = path.join(__dirname, '../../test-results/st049-tier1-seed-error.txt')
        fs.mkdirSync(path.dirname(errFile), { recursive: true })
        fs.writeFileSync(errFile, errMsg)
      } catch { /* ignore write error */ }
      throw err
    }

    // 2. Push via Deploy page
    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.selectEdgeDevice('e2e_test_device')

    // Subscribe to ack BEFORE pushing to avoid race condition
    const ackSub = mqtt.subscribeBg('config/ack', 30_000)
    await ackSub.ready

    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // 3. Verify: wait for config ACK
    const ack = await ackSub.result
    const ackPayload = JSON.parse(ack)
    expect(ackPayload.status).toBe('ok')

    // 4. Verify pipeline data flows (ingress topic depends on ST049 config)
    if (st.ingressTopic && st.egressTopic) {
      const sub = mqtt.subscribeBg(st.egressTopic, 30_000)
      await sub.ready
      await mqtt.publish(st.ingressTopic, '{"value":42}')
      const payload = JSON.parse(await sub.result)
      expect(payload).toHaveProperty('value')
    }
  })
})
