// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 1 Full UI Test: ST022 Config OTA
 * @tags @ota
 *
 * Creates a passthrough config via UI, pushes it, verifies passthrough,
 * then updates the pipeline (adds unit_convert), re-pushes, verifies transform.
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

test.describe('ST022: Config OTA via Full UI @ota', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('push config, update pipeline, re-push, verify OTA update', async ({ page, api, mqtt }) => {
    // 1. Create passthrough pipeline via UI
    const newPipeline = new NewPipelinePO(page)
    await newPipeline.navigateTo()
    await newPipeline.fillAndCreate('e2e_st022', 'dedicated')

    const editor = new PipelineEditorPO(page)
    await editor.openIngressPanel()
    await editor.selectIngressType('mqtt_sub')
    await editor.fillIngressField('Broker', DEVICE_BROKER)
    await editor.fillIngressField('Topic', 'gw/e2e_st022/in')

    await editor.addEgress()
    await editor.selectEgressType('mqtt_pub')
    await editor.fillEgressField('Broker', DEVICE_BROKER)
    await editor.fillEgressField('Topic', 'gw/e2e_st022/out')
    await editor.save()

    // 2. Create configuration + save version
    const newConfig = new NewConfigurationPO(page)
    await newConfig.navigateTo()
    await newConfig.nameInput.fill('E2E-ST022')
    await newConfig.addPipeline('e2e_st022')
    await newConfig.createButton.click()
    await page.waitForURL('**/configurations/*')

    const configDetail = new ConfigurationDetailPO(page)
    await configDetail.saveVersion('v1 passthrough')

    // 3. Push initial config
    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration('E2E-ST022')
    await deploy.connectMqtt(BROKER_URL)
    await deploy.selectEdgeDevice('e2e_test_device')
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // 4. Verify passthrough (retry until device applies config)
    let raw = await mqtt.publishUntilResponse({
      pubTopic: 'gw/e2e_st022/in',
      pubPayload: '{"celsius":0}',
      subTopic: 'gw/e2e_st022/out',
      timeoutMs: 30_000,
      intervalMs: 2_000,
    })
    let payload = JSON.parse(raw)
    expect(payload).toHaveProperty('celsius', 0)

    // 5. Update pipeline: add unit_convert stage via API (faster than UI for OTA test)
    await api.updatePipeline('e2e_st022', {
      id: 'e2e_st022',
      exec: 'dedicated',
      ingress: { type: 'mqtt_sub', config: { broker: DEVICE_BROKER, topic: 'gw/e2e_st022/in', qos: 0 } },
      stages: [{
        type: 'transform',
        name: 'unit_convert',
        config: { field: 'celsius', label: 'fahrenheit', m: 1.8, b: 32 },
      }],
      egress: [{ type: 'mqtt_pub', config: { broker: DEVICE_BROKER, topic: 'gw/e2e_st022/out', qos: 0 } }],
    })

    // 6. Save new version
    await configDetail.navigateTo(
      (await api.listConfigurations()).find((c) => c.name === 'E2E-ST022')!.id,
    )
    await configDetail.saveVersion('v2 with unit_convert')

    // 7. Re-push via Deploy — subscribe for ACK BEFORE pushing
    await deploy.navigateTo()
    await deploy.selectConfiguration('E2E-ST022')

    // Reconnect MQTT if needed after page navigation
    if (!(await deploy.isConnected())) {
      await deploy.connectMqtt(BROKER_URL)
    }
    await deploy.selectEdgeDevice('e2e_test_device')

    const ackSub = mqtt.subscribeBg('config/ack', 30_000)
    await ackSub.ready

    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // 8. Wait for device ACK
    const ack = await ackSub.result
    const ackPayload = JSON.parse(ack)
    expect(ackPayload.status).toBe('ok')

    // 9. Verify unit_convert is active (retry until device applies OTA)
    raw = await mqtt.publishUntilResponse({
      pubTopic: 'gw/e2e_st022/in',
      pubPayload: '{"celsius":0}',
      subTopic: 'gw/e2e_st022/out',
      timeoutMs: 30_000,
      intervalMs: 2_000,
    })
    payload = JSON.parse(raw)
    expect(payload).toHaveProperty('fahrenheit', 32)
  })
})
