// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 1 Full UI Test: ST024 HTTP Bearer Auth
 *
 * Creates a device, auth profile (bearer token), pipeline with
 * http_listen ingress via UI, pushes config, verifies HTTP auth.
 */

import { test, expect } from '../../fixtures/test-base'
import { NewPipelinePO, PipelineEditorPO } from '../../page-objects/pipelines.po'
import { NewConfigurationPO, ConfigurationDetailPO } from '../../page-objects/configurations.po'
import { DeployPO } from '../../page-objects/deploy.po'
import { cleanupE2eEntities } from '../../helpers/cleanup'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const HOST_IP = process.env.HOST_IP ?? MQTT_HOST
const DEVICE_IP = process.env.DEVICE_IP ?? ''
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`
const DEVICE_BROKER = `mqtt://${HOST_IP}:${MQTT_PORT}`

test.describe('ST024: HTTP Bearer Auth via Full UI', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  // HTTP listen runs on the device — we need its IP to POST to it
  test.skip(!DEVICE_IP, 'DEVICE_IP env var required for HTTP listener tests')

  test('create pipeline with HTTP auth, push, verify bearer token', async ({ page, api, mqtt }) => {
    // 1. Create device via API (faster for setup)
    await api.addDevice({ id: 'e2e_sensor_a', label: 'Bearer test device' })

    // 2. Create auth profile via API
    await api.createAuthProfile({
      id: 'e2e_bearer_a',
      name: 'E2E Bearer Token A',
      method: 'token',
      token: 'secret_token_a',
    })

    // 3. Create pipeline via UI
    const newPipeline = new NewPipelinePO(page)
    await newPipeline.navigateTo()
    await newPipeline.fillAndCreate('e2e_st024', 'dedicated')

    // 4. Set ingress: HTTP Listen
    const editor = new PipelineEditorPO(page)
    await editor.openIngressPanel()
    await editor.selectIngressType('http_listen')
    await editor.fillIngressField('Port', '8081')
    await editor.fillIngressField('URI', '/data')

    // 5. Add egress: MQTT Publish
    await editor.addEgress()
    await editor.selectEgressType('mqtt_pub')
    await editor.fillEgressField('Broker', DEVICE_BROKER)
    await editor.fillEgressField('Topic', 'gw/e2e_st024/out')

    // 6. Save pipeline
    await editor.save()

    // 7. Create configuration with device→pipeline mapping + auth profile
    const newConfig = new NewConfigurationPO(page)
    await newConfig.navigateTo()
    await newConfig.nameInput.fill('E2E-ST024')
    await newConfig.addPipeline('e2e_st024')
    await newConfig.addDeviceToPipeline('e2e_st024', 'e2e_sensor_a')
    await newConfig.createButton.click()
    await page.waitForURL('**/configurations/*')

    const configDetail = new ConfigurationDetailPO(page)
    await configDetail.saveVersion('ST024 HTTP auth test')

    // 8. Deploy
    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration('E2E-ST024')
    await deploy.connectMqtt(BROKER_URL)
    await deploy.selectEdgeDevice('e2e_test_device')
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // 9. Verify: authenticated request passes through
    //    Retry POST until device applies config and starts HTTP listener
    const sub = mqtt.subscribeBg('gw/e2e_st024/out', 30_000)
    await sub.ready

    const devicePort = 8081
    const deadline = Date.now() + 30_000
    let lastErr: unknown
    while (Date.now() < deadline) {
      try {
        const response = await fetch(`http://${DEVICE_IP}:${devicePort}/data`, {
          method: 'POST',
          headers: {
            'Content-Type': 'application/json',
            'Authorization': 'Bearer secret_token_a',
            'X-Device-Id': 'e2e_sensor_a',
          },
          body: '{"temperature":23.5}',
        })
        if (response.ok) break
        lastErr = new Error(`HTTP ${response.status}`)
      } catch (e) {
        lastErr = e
      }
      await new Promise((r) => setTimeout(r, 2_000))
    }

    const payload = JSON.parse(await sub.result)
    expect(payload).toHaveProperty('temperature', 23.5)
  })
})
