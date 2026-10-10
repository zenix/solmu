// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 1 Full UI Test: ST014 Multi-Stage Pipeline
 *
 * Creates a pipeline with 2 chained stages via UI:
 *   1. range_check filter [0, 200]
 *   2. unit_convert transform (celsius * 1.8 + 32 → fahrenheit)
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

test.describe('ST014: Multi-Stage Pipeline via Full UI', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('create 2-stage pipeline, push, verify chained processing', async ({ page, api, mqtt }) => {
    // 1. Create pipeline
    const newPipeline = new NewPipelinePO(page)
    await newPipeline.navigateTo()
    await newPipeline.fillAndCreate('e2e_st014', 'dedicated')

    // 2. Set ingress
    const editor = new PipelineEditorPO(page)
    await editor.openIngressPanel()
    await editor.selectIngressType('mqtt_sub')
    await editor.fillIngressField('Broker', DEVICE_BROKER)
    await editor.fillIngressField('Topic', 'gw/e2e_st014/in')

    // 3. Add stage 1: range_check filter
    await editor.openAddStageMenu()
    await editor.selectStage('Filters', 'Range Check')
    await editor.fillStageField('Field', 'celsius')
    await editor.fillStageField('Minimum', '0')
    await editor.fillStageField('Maximum', '200')

    // 4. Add stage 2: unit_convert transform (appended after stage 1)
    await editor.openAddStageMenu()
    await editor.selectStage('Transforms', 'Unit Convert')
    await editor.fillStageField('Field', 'celsius')
    await editor.fillStageField('Multiplier', '1.8')
    await editor.fillStageField('Offset', '32')
    await editor.fillStageField('Output', 'fahrenheit')

    // 5. Add egress
    await editor.addEgress()
    await editor.selectEgressType('mqtt_pub')
    await editor.fillEgressField('Broker', DEVICE_BROKER)
    await editor.fillEgressField('Topic', 'gw/e2e_st014/out')

    // 6. Save
    await editor.save()

    // 7. Create configuration
    const newConfig = new NewConfigurationPO(page)
    await newConfig.navigateTo()
    await newConfig.nameInput.fill('E2E-ST014')
    await newConfig.addPipeline('e2e_st014')
    await newConfig.createButton.click()
    await page.waitForURL('**/configurations/*')

    const configDetail = new ConfigurationDetailPO(page)
    await configDetail.saveVersion('ST014 multi-stage test')

    // 8. Deploy
    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration('E2E-ST014')
    await deploy.connectMqtt(BROKER_URL)
    await deploy.selectEdgeDevice('e2e_test_device')
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // 9. Verify: celsius=100 passes filter, unit_convert → fahrenheit=212 (retry until device applies config)
    const raw = await mqtt.publishUntilResponse({
      pubTopic: 'gw/e2e_st014/in',
      pubPayload: '{"celsius":100}',
      subTopic: 'gw/e2e_st014/out',
      timeoutMs: 30_000,
      intervalMs: 2_000,
    })
    const payload = JSON.parse(raw)
    expect(payload).toHaveProperty('fahrenheit', 212)

    // 10. Verify: out-of-range filtered
    await mqtt.assertNoMessage('gw/e2e_st014/out', 6_000, async () => {
      await mqtt.publish('gw/e2e_st014/in', '{"celsius":999}')
    })
  })
})
