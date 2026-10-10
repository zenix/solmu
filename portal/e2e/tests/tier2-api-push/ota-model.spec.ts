// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API-Seeded Tests: Model OTA (ST023, ST063)
 * @tags @ota
 */

import { test, expect } from '../../fixtures/test-base'
import { DeployPO } from '../../page-objects/deploy.po'
import { loadAndSeedSTConfig } from '../../helpers/config-mapper'
import { cleanupE2eEntities } from '../../helpers/cleanup'
import fs from 'fs'
import path from 'path'
import os from 'os'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`

test.describe('Tier 2: Model OTA @ota', () => {
  // Backend publishes chunks to `config/model_chunk` but firmware subscribes
  // to hardcoded `model/chunk`.  Backend listens on `config/model_ack` but
  // firmware publishes to `model/ack`.  Until the topic mismatch is resolved
  // in backend or firmware, model OTA cannot work end-to-end.
  test.skip(true, 'Model OTA topic mismatch: backend uses config/model_chunk, firmware expects model/chunk')

  const tmpDirs: string[] = []

  test.afterAll(async () => {
    await cleanupE2eEntities()
    for (const dir of tmpDirs) {
      fs.rmSync(dir, { recursive: true, force: true })
    }
  })

  function createTempModel(name: string): string {
    const testModelsDir = path.resolve(__dirname, '../../../../firmware/tests/system/models')
    if (fs.existsSync(testModelsDir)) {
      const models = fs.readdirSync(testModelsDir).filter((f) => f.endsWith('.tflite'))
      if (models.length > 0) {
        return path.join(testModelsDir, models[0])
      }
    }
    const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'e2e-model-'))
    tmpDirs.push(tmpDir)
    const modelPath = path.join(tmpDir, `${name}.tflite`)
    fs.writeFileSync(modelPath, Buffer.alloc(256, 0xff))
    return modelPath
  }

  test('ST023: model OTA push and verify ACK', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(23, api)

    // Push config first
    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // Upload model via API
    const modelPath = createTempModel('e2e_test_model')
    const model = await api.uploadModel(modelPath, 'e2e_st023_model')

    // Subscribe for model ACK BEFORE pushing
    const ackSub = mqtt.subscribeBg('config/model_ack', 120_000)
    await ackSub.ready

    // Push model via API using per-device HMAC key
    const pushResult = await api.pushModel(model.id, {
      edgeDeviceId: 'e2e_test_device',
      version: 1,
    })
    expect(pushResult).toHaveProperty('session_id')

    // Wait for model ACK
    const ack = await ackSub.result
    const ackPayload = JSON.parse(ack)
    expect(ackPayload.status).toBe('ok')
  })

  test('ST063: model OTA rejection (tampered HMAC)', async ({ page, api, mqtt }) => {
    const st = await loadAndSeedSTConfig(23, api, 'st063') // reuse ST023 config shape with unique key

    // Push config
    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // Upload model
    const modelPath = createTempModel('e2e_test_reject')
    const model = await api.uploadModel(modelPath, 'e2e_st063_reject')

    // Subscribe for NACK BEFORE pushing
    const nackSub = mqtt.subscribeBg('config/model_ack', 60_000, (raw) => {
      try {
        const p = JSON.parse(raw)
        return p.status === 'hmac_failed' || p.status === 'error' || p.status === 'nack'
      } catch { return false }
    })
    await nackSub.ready

    // Push with wrong HMAC
    const pushResult = await api.pushModel(model.id, {
      hmacKeyHex: 'b'.repeat(64),
      version: 1,
    })
    expect(pushResult).toHaveProperty('session_id')

    // Expect NACK
    const nack = await nackSub.result
    const nackPayload = JSON.parse(nack)
    expect(['hmac_failed', 'error', 'nack']).toContain(nackPayload.status)
  })
})
