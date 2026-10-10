// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 1 Full UI Test: VPN Profile
 *
 * Creates a VPN profile via UI, creates a configuration with the VPN profile
 * attached via dropdown, pushes to device, and verifies acceptance.
 */

import { test, expect } from '../../fixtures/test-base'
import { VpnProfileListPO, VpnProfileFormPO } from '../../page-objects/vpn-profiles.po'
import { NewConfigurationPO, ConfigurationDetailPO } from '../../page-objects/configurations.po'
import { DeployPO } from '../../page-objects/deploy.po'
import { cleanupE2eEntities } from '../../helpers/cleanup'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const HOST_IP = process.env.HOST_IP ?? MQTT_HOST
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`
const DEVICE_BROKER = `mqtt://${HOST_IP}:${MQTT_PORT}`

const VPN_ID = 'e2e_vpn_ui'
const VPN_NAME = 'E2E UI VPN'

test.describe('Tier 1: VPN Profile via Full UI', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('create VPN profile, attach to config, push to device', async ({ page, api, mqtt }) => {
    // --- Pre-seed pipeline + device via API (UI test focuses on VPN workflow) ---
    await api.addDevice({ id: 'e2e_vpn_ui_dev' })
    await api.addPipeline({
      id: 'e2e_vpn_ui_pipe',
      ingress: {
        type: 'mqtt_sub',
        config: { broker: DEVICE_BROKER, topic: 'e2e/vpn-ui/in', qos: 0 },
      },
      egress: [{
        type: 'mqtt_pub',
        config: { broker: DEVICE_BROKER, topic: 'e2e/vpn-ui/out', qos: 0 },
      }],
    })

    // --- 1. Navigate to VPN list, verify empty ---
    const vpnList = new VpnProfileListPO(page)
    await vpnList.navigateTo()

    // --- 2. Create VPN profile via UI ---
    await vpnList.clickNewProfile()

    const vpnForm = new VpnProfileFormPO(page)
    await vpnForm.fillRequiredFields({
      id: VPN_ID,
      name: VPN_NAME,
      privateKey: 'AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8=',
      address: '10.99.0.20',
      peerPublicKey: 'ICEiIyQlJicoKSorLC0uLzAxMjM0NTY3ODk6Ozw9Pj8=',
      peerEndpoint: '192.0.2.1:51820',
      peerAllowedIps: '10.99.0.0/24',
    })
    await vpnForm.fillOptionalFields({
      description: 'Created via UI test',
      netmask: '255.255.255.0',
      dns: '1.1.1.1',
      peerKeepalive: '25',
    })
    await vpnForm.clickSubmit()

    // Should return to VPN list view within Settings
    // Wait for the table row to appear (inline navigation, no URL change)
    const row = vpnList.profileRow(VPN_ID)
    await expect(row).toBeVisible({ timeout: 10_000 })

    // --- 3. Create configuration with VPN profile via UI ---
    const newConfig = new NewConfigurationPO(page)
    await newConfig.navigateTo()
    await newConfig.fillName('E2E-VPN-UI-Config')
    await newConfig.fillDescription('Config with VPN profile from UI test')

    // Select VPN profile from dropdown
    await newConfig.selectVpnProfile(VPN_NAME)

    // Add pipeline
    await newConfig.addPipeline('e2e_vpn_ui_pipe')
    await newConfig.addDeviceToPipeline('e2e_vpn_ui_pipe', 'e2e_vpn_ui_dev')

    await newConfig.clickCreate()
    await page.waitForURL('**/configurations/**')

    // --- 4. Save version ---
    const configDetail = new ConfigurationDetailPO(page)
    await configDetail.clickSaveVersion()

    // --- 5. Push to device ---
    const ackSub = mqtt.subscribeBg('config/ack', 30_000)
    await ackSub.ready

    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration('E2E-VPN-UI-Config')
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // --- 6. Verify ACK ---
    const ack = await ackSub.result
    const ackPayload = JSON.parse(ack)
    expect(ackPayload.status).toBe('ok')

    // --- 7. Verify pipeline passthrough ---
    const raw = await mqtt.publishUntilResponse({
      pubTopic: 'e2e/vpn-ui/in',
      pubPayload: '{"vpn_ui_test":true}',
      subTopic: 'e2e/vpn-ui/out',
      timeoutMs: 30_000,
      intervalMs: 2_000,
    })
    const payload = JSON.parse(raw)
    expect(payload).toHaveProperty('vpn_ui_test', true)
  })
})
