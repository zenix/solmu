// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 1 Full UI Test: ST002 Range Check Filter
 *
 * Creates a pipeline with range_check filter stage via UI,
 * pushes config, verifies filtering behavior.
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

test.describe('ST002: Range Check Filter via Full UI', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('create pipeline with filter, push, verify range filtering', async ({ page, api, mqtt }) => {
    // 1. Create pipeline
    const newPipeline = new NewPipelinePO(page)
    await newPipeline.navigateTo()
    await newPipeline.fillAndCreate('e2e_st002', 'dedicated')

    // 2. Set ingress
    const editor = new PipelineEditorPO(page)
    await editor.openIngressPanel()
    await editor.selectIngressType('mqtt_sub')
    await editor.fillIngressField('Broker', DEVICE_BROKER)
    await editor.fillIngressField('Topic', 'gw/e2e_st002/in')

    // 3. Add range_check filter stage
    await editor.openAddStageMenu()
    await editor.selectStage('Filters', 'Range Check')
    await editor.fillStageField('Field', 'value')
    await editor.fillStageField('Minimum', '0')
    await editor.fillStageField('Maximum', '100')

    // 4. Add egress
    await editor.addEgress()
    await editor.selectEgressType('mqtt_pub')
    await editor.fillEgressField('Broker', DEVICE_BROKER)
    await editor.fillEgressField('Topic', 'gw/e2e_st002/out')

    // 5. Save pipeline
    await editor.save()

    // 6. Create and save configuration
    const newConfig = new NewConfigurationPO(page)
    await newConfig.navigateTo()
    await newConfig.nameInput.fill('E2E-ST002')
    await newConfig.addPipeline('e2e_st002')
    await newConfig.createButton.click()
    await page.waitForURL('**/configurations/*')

    const configDetail = new ConfigurationDetailPO(page)
    await configDetail.saveVersion('ST002 filter test')

    // 7. Deploy
    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration('E2E-ST002')
    await deploy.connectMqtt(BROKER_URL)
    await deploy.selectEdgeDevice('e2e_test_device')
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // 8. Verify: in-range value passes (retry until device applies config)
    const raw = await mqtt.publishUntilResponse({
      pubTopic: 'gw/e2e_st002/in',
      pubPayload: '{"value":50}',
      subTopic: 'gw/e2e_st002/out',
      timeoutMs: 30_000,
      intervalMs: 2_000,
    })
    const payload = JSON.parse(raw)
    expect(payload).toHaveProperty('value', 50)

    // 9. Verify: out-of-range value is filtered
    await mqtt.assertNoMessage('gw/e2e_st002/out', 6_000, async () => {
      await mqtt.publish('gw/e2e_st002/in', '{"value":9999}')
    })
  })
})
