// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 1 Full UI Test: ST001 MQTT Passthrough
 *
 * Creates a pipeline + configuration entirely via UI clicks,
 * pushes to device via Deploy page, verifies message passthrough.
 */

import { test, expect } from '../../fixtures/test-base'
import { NewPipelinePO, PipelineEditorPO } from '../../page-objects/pipelines.po'
import { NewConfigurationPO, ConfigurationDetailPO } from '../../page-objects/configurations.po'
import { DeployPO } from '../../page-objects/deploy.po'
import { cleanupE2eEntities } from '../../helpers/cleanup'
import fs from 'fs'
import path from 'path'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const HOST_IP = process.env.HOST_IP ?? MQTT_HOST
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`
const DEVICE_BROKER = `mqtt://${HOST_IP}:${MQTT_PORT}`

const RESULTS_DIR = path.resolve(__dirname, '../../test-results')
const LOG_FILE = path.join(RESULTS_DIR, 'e2e-debug.log')

function ensureResultsDir() {
  if (!fs.existsSync(RESULTS_DIR)) {
    fs.mkdirSync(RESULTS_DIR, { recursive: true })
  }
}

function log(msg: string) {
  ensureResultsDir()
  const line = `[${new Date().toISOString()}] ${msg}\n`
  fs.appendFileSync(LOG_FILE, line)
}

function screenshotPath(name: string) {
  ensureResultsDir()
  return path.join(RESULTS_DIR, name)
}

test.describe('ST001: MQTT Passthrough via Full UI', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('create pipeline, config, push, and verify passthrough', async ({ page, api, mqtt }) => {
    log('=== ST001 test starting ===')
    log(`BROKER_URL=${BROKER_URL}`)
    log(`DEVICE_BROKER=${DEVICE_BROKER}`)
    log(`HOST_IP=${HOST_IP} (env=${process.env.HOST_IP ?? 'unset'})`)
    log(`Page URL: ${page.url()}`)

    // 1. Create pipeline via UI
    log('Step 1: Navigating to /pipelines/new')
    const newPipeline = new NewPipelinePO(page)
    await newPipeline.navigateTo()
    log(`After navigateTo: ${page.url()}`)

    // Take screenshot of the new pipeline page
    await page.screenshot({ path: screenshotPath('e2e-debug-01-new-pipeline.png') })
    log('Screenshot: e2e-debug-01-new-pipeline.png')

    // Check what's on the page
    const pipelineIdInput = page.locator('#pipeline-id')
    log(`#pipeline-id visible: ${await pipelineIdInput.isVisible().catch(e => `error: ${e.message}`)}`)

    log('Filling pipeline form and creating...')
    await newPipeline.fillAndCreate('e2e_st001', 'dedicated')
    log(`After fillAndCreate: ${page.url()}`)

    // 2. Configure ingress: MQTT Subscribe
    log('Step 2: Opening ingress panel')
    await page.screenshot({ path: screenshotPath('e2e-debug-02-editor.png') })
    log('Screenshot: e2e-debug-02-editor.png')

    // Debug: list all buttons on the page
    const allButtons = await page.locator('button').allTextContents()
    log(`All buttons on editor page: ${JSON.stringify(allButtons.filter(b => b.trim()))}`)

    const editor = new PipelineEditorPO(page)
    const setIngressBtn = page.getByRole('button', { name: /Set ingress/i })
    log(`"Set ingress" button visible: ${await setIngressBtn.isVisible().catch(e => `error: ${e.message}`)}`)

    await editor.openIngressPanel()
    log('Ingress panel opened')

    await page.screenshot({ path: screenshotPath('e2e-debug-03-ingress-panel.png') })
    log('Screenshot: e2e-debug-03-ingress-panel.png')

    // Debug: list comboboxes in side panel
    const comboboxes = await page.locator('button[role="combobox"]').allTextContents()
    log(`Comboboxes on page: ${JSON.stringify(comboboxes)}`)

    log('Selecting ingress type: mqtt_sub')
    await editor.selectIngressType('mqtt_sub')
    log('Ingress type selected')

    await page.screenshot({ path: screenshotPath('e2e-debug-04-ingress-type-selected.png') })
    log('Screenshot: e2e-debug-04-ingress-type-selected.png')

    // Debug: list all labels in the panel
    const panelArea = page.locator('[class*="h-72"], [class*="overflow-y-auto"]').last()
    const labels = await panelArea.locator('label').allTextContents()
    log(`Labels in panel: ${JSON.stringify(labels)}`)

    log('Filling Broker field...')
    await editor.fillIngressField('Broker', DEVICE_BROKER)
    log('Broker filled')

    log('Filling Topic field...')
    await editor.fillIngressField('Topic', 'gw/e2e_st001/in')
    log('Topic filled')

    // 3. Add egress: MQTT Publish
    log('Step 3: Adding egress')
    const addEgressBtn = page.getByRole('button', { name: /Add Egress/i })
    log(`"Add Egress" button visible: ${await addEgressBtn.isVisible().catch(e => `error: ${e.message}`)}`)

    await editor.addEgress()
    log('Egress added')

    await page.screenshot({ path: screenshotPath('e2e-debug-05-egress.png') })
    log('Screenshot: e2e-debug-05-egress.png')

    log('Selecting egress type: mqtt_pub')
    await editor.selectEgressType('mqtt_pub')
    log('Egress type selected')

    log('Filling egress Broker...')
    await editor.fillEgressField('Broker', DEVICE_BROKER)
    log('Filling egress Topic...')
    await editor.fillEgressField('Topic', 'gw/e2e_st001/out')
    log('Egress fields filled')

    // 4. Save pipeline
    log('Step 4: Saving pipeline')
    await editor.save()
    log('Pipeline saved')

    // 5. Create configuration via UI
    log('Step 5: Creating configuration')
    const newConfig = new NewConfigurationPO(page)
    await newConfig.navigateTo()
    log(`At configuration page: ${page.url()}`)

    await page.screenshot({ path: screenshotPath('e2e-debug-06-new-config.png') })

    await newConfig.nameInput.fill('E2E-ST001')
    log('Config name filled')

    log('Adding pipeline e2e_st001 to config...')
    await newConfig.addPipeline('e2e_st001')
    log('Pipeline added')

    await newConfig.createButton.click()
    await page.waitForURL('**/configurations/*')
    log(`After create config: ${page.url()}`)

    // 6. Save version
    log('Step 6: Saving version')
    const configDetail = new ConfigurationDetailPO(page)
    await configDetail.saveVersion('ST001 full UI test')
    log('Version saved')

    // 7. Navigate to Deploy, connect MQTT first (before selecting config,
    //    since connectMqtt may need to reload the page in some scenarios)
    log('Step 7: Deploying')
    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    log(`At deploy page: ${page.url()}`)

    await page.screenshot({ path: screenshotPath('e2e-debug-07-deploy.png') })

    log(`Connecting MQTT (DEPLOY_BROKER_URL=${process.env.DEPLOY_BROKER_URL ?? 'not set'})...`)
    await deploy.connectMqtt(BROKER_URL)
    log('MQTT connected')

    log('Selecting configuration E2E-ST001...')
    await deploy.selectConfiguration('E2E-ST001')
    log('Config selected')

    await deploy.selectEdgeDevice('e2e_test_device')

    await page.screenshot({ path: screenshotPath('e2e-debug-08-connected.png') })

    log('Pushing config...')
    await deploy.clickPushMqtt()
    log('Config pushed (push API responded)')

    // 8. Verify: publish repeatedly until device applies config and responds
    log('Step 8: Verifying MQTT passthrough')
    const raw = await mqtt.publishUntilResponse({
      pubTopic: 'gw/e2e_st001/in',
      pubPayload: '{"value":42}',
      subTopic: 'gw/e2e_st001/out',
      timeoutMs: 30_000,
      intervalMs: 2_000,
    })
    const payload = JSON.parse(raw)
    log(`Received: ${JSON.stringify(payload)}`)
    expect(payload).toHaveProperty('value', 42)

    log('=== ST001 test PASSED ===')
  })
})
