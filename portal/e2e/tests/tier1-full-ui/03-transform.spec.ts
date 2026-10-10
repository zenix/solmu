// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 1 Full UI Test: ST009 Unit Convert Transform
 *
 * Creates a pipeline with unit_convert transform via UI,
 * pushes config, verifies Celsius→Fahrenheit conversion.
 *
 * Note: json_map requires dynamic mapping form interaction that is hard to
 * drive via the PO, so this test uses unit_convert instead (linear transform).
 */

import { test, expect } from '../../fixtures/test-base'
import { NewPipelinePO, PipelineEditorPO } from '../../page-objects/pipelines.po'
import { NewConfigurationPO, ConfigurationDetailPO } from '../../page-objects/configurations.po'
import { DeployPO } from '../../page-objects/deploy.po'
import { cleanupE2eEntities } from '../../helpers/cleanup'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const HOST_IP = process.env.HOST_IP ?? MQTT_HOST
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`
const DEVICE_BROKER = `mqtt://${HOST_IP}:${MQTT_PORT}`

test.describe('ST009: Unit Convert Transform via Full UI', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('create pipeline with unit_convert, push, verify C→F conversion', async ({ page, api, mqtt }) => {
    // 1. Create pipeline
    const newPipeline = new NewPipelinePO(page)
    await newPipeline.navigateTo()
    await newPipeline.fillAndCreate('e2e_st009', 'dedicated')

    // 2. Set ingress
    const editor = new PipelineEditorPO(page)
    await editor.openIngressPanel()
    await editor.selectIngressType('mqtt_sub')
    await editor.fillIngressField('Broker', DEVICE_BROKER)
    await editor.fillIngressField('Topic', 'gw/e2e_st009/in')

    // 3. Add unit_convert transform
    await editor.openAddStageMenu()
    await editor.selectStage('Transforms', 'Unit Convert')
    await editor.fillStageField('Field', 'celsius')
    await editor.fillStageField('Multiplier', '1.8')
    await editor.fillStageField('Offset', '32')
    await editor.fillStageField('Output', 'fahrenheit')

    // 4. Add egress
    await editor.addEgress()
    await editor.selectEgressType('mqtt_pub')
    await editor.fillEgressField('Broker', DEVICE_BROKER)
    await editor.fillEgressField('Topic', 'gw/e2e_st009/out')

    // 5. Save pipeline
    await editor.save()

    // 6. Create and save configuration
    const newConfig = new NewConfigurationPO(page)
    await newConfig.navigateTo()
    await newConfig.nameInput.fill('E2E-ST009')
    await newConfig.addPipeline('e2e_st009')
    await newConfig.createButton.click()
    await page.waitForURL('**/configurations/*')

    const configDetail = new ConfigurationDetailPO(page)
    await configDetail.saveVersion('ST009 transform test')

    // 7. Deploy
    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration('E2E-ST009')
    await deploy.connectMqtt(BROKER_URL)
    await deploy.selectEdgeDevice('e2e_test_device')
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // 8. Verify: 0°C → 32°F (retry until device applies config)
    const raw = await mqtt.publishUntilResponse({
      pubTopic: 'gw/e2e_st009/in',
      pubPayload: '{"celsius":0}',
      subTopic: 'gw/e2e_st009/out',
      timeoutMs: 30_000,
      intervalMs: 2_000,
    })
    const payload = JSON.parse(raw)
    expect(payload).toHaveProperty('fahrenheit', 32)
  })
})
