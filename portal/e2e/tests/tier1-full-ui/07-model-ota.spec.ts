// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 1 Full UI Test: ST023 Model OTA
 * @tags @ota
 *
 * Seeds a tinyml config, pushes it, uploads a model via /models UI,
 * pushes model via Deploy page, verifies model ACK.
 */

import { test, expect } from '../../fixtures/test-base'
import { DeployPO } from '../../page-objects/deploy.po'
import { UploadModelPO } from '../../page-objects/models.po'
import { loadAndSeedSTConfig } from '../../helpers/config-mapper'
import { cleanupE2eEntities } from '../../helpers/cleanup'
import path from 'path'
import fs from 'fs'
import os from 'os'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`

test.describe('ST023: Model OTA via Full UI @ota', () => {
  // Backend publishes chunks to `config/model_chunk` but firmware subscribes
  // to hardcoded `model/chunk`.  Backend listens on `config/model_ack` but
  // firmware publishes to `model/ack`.  Until the topic mismatch is resolved
  // in backend or firmware, model OTA cannot work end-to-end.
  test.skip(true, 'Model OTA topic mismatch: backend uses config/model_chunk, firmware expects model/chunk')

  let tmpDir: string | null = null

  test.afterAll(async () => {
    await cleanupE2eEntities()
    // Clean up temp model files
    if (tmpDir) {
      fs.rmSync(tmpDir, { recursive: true, force: true })
    }
  })

  test('seed config, upload model via UI, push model, verify ACK', async ({ page, api, mqtt }) => {
    // 1. Seed tinyml config via API
    const st = await loadAndSeedSTConfig(23, api)

    // 2. Push config via Deploy page
    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration(st.configName)
    await deploy.connectMqtt(BROKER_URL)
    await deploy.selectEdgeDevice('e2e_test_device')
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // 3. Upload model via UI
    const testModelsDir = path.resolve(__dirname, '../../../firmware/tests/system/models')
    let modelPath: string

    if (fs.existsSync(testModelsDir)) {
      const models = fs.readdirSync(testModelsDir).filter((f) => f.endsWith('.tflite'))
      if (models.length > 0) {
        modelPath = path.join(testModelsDir, models[0])
      } else {
        tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'e2e-model-'))
        modelPath = path.join(tmpDir, 'e2e_test_model.tflite')
        fs.writeFileSync(modelPath, Buffer.alloc(256, 0xff))
      }
    } else {
      tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'e2e-model-'))
      modelPath = path.join(tmpDir, 'e2e_test_model.tflite')
      fs.writeFileSync(modelPath, Buffer.alloc(256, 0xff))
    }

    const uploadPage = new UploadModelPO(page)
    await uploadPage.navigateTo()
    await uploadPage.uploadModel(modelPath, 'e2e_st023_model')

    // 4. Push model via Deploy page (model OTA)
    await deploy.navigateTo()
    await deploy.selectModelMode()

    // Reconnect MQTT if needed after page navigation
    if (!(await deploy.isConnected())) {
      await deploy.connectMqtt(BROKER_URL)
    }

    await deploy.selectModel('e2e_st023_model')

    // Subscribe for ACK BEFORE pushing — device publishes to <prefix>/model_ack
    const ackSub = mqtt.subscribeBg('config/model_ack', 120_000)
    await ackSub.ready

    await deploy.clickPushModel()

    // 5. Wait for model ACK
    const ack = await ackSub.result
    const ackPayload = JSON.parse(ack)
    expect(ackPayload.status).toBe('ok')
  })
})
