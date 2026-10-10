// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API-Seeded Tests: Credential Encryption (ST049-ST050, ST058)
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

test.describe('Tier 2: Credential Encryption', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test.skip(!DEVICE_IP, 'DEVICE_IP env var required — credential encryption tests require ATECC hardware')

  async function seedAndPush(stNumber: number, page: any, api: any, mqtt?: any) {
    let st: Awaited<ReturnType<typeof loadAndSeedSTConfig>>
    try {
      st = await loadAndSeedSTConfig(stNumber, api)
    } catch (err: any) {
      const errMsg = `[tier2-ST${String(stNumber).padStart(3, '0')}] loadAndSeedSTConfig FAILED:\n${err?.stack ?? err?.message ?? String(err)}`
      console.error(errMsg)
      try {
        const errFile = path.join(__dirname, `../../test-results/st${String(stNumber).padStart(3, '0')}-tier2-seed-error.txt`)
        fs.mkdirSync(path.dirname(errFile), { recursive: true })
        fs.writeFileSync(errFile, errMsg)
      } catch { /* ignore write error */ }
      throw err
    }
    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)

    // Subscribe to ack BEFORE pushing to avoid race condition
    let ackHandle: ReturnType<typeof mqtt.subscribeBg> | undefined
    if (mqtt) {
      ackHandle = mqtt.subscribeBg('config/ack', 30_000)
      await ackHandle.ready
    }

    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')
    return { st, ackHandle }
  }

  test('ST049: encrypted credential via MQTT OTA', async ({ page, api, mqtt }) => {
    const { st, ackHandle } = await seedAndPush(49, page, api, mqtt)

    const ack = await ackHandle!.result
    const ackPayload = JSON.parse(ack)
    expect(ackPayload.status).toBe('ok')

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

  test('ST050: encrypted credential via serial', async ({ page, api, mqtt }) => {
    // Serial push test — skip if serial not available
    test.skip(true, 'Serial tests require USB connection — run manually')

    const { st } = await seedAndPush(50, page, api)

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

  test('ST058: encrypted credential with auth', async ({ page, api, mqtt }) => {
    const { st, ackHandle } = await seedAndPush(58, page, api, mqtt)

    const ack = await ackHandle!.result
    const ackPayload = JSON.parse(ack)
    expect(ackPayload.status).toBe('ok')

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
