// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API-Seeded Tests: VPN Config Deploy to Device
 * @tags @ota @vpn
 *
 * Requires a connected ESP32 device. Creates a configuration with a VPN profile
 * pointing to an unreachable peer, pushes it, and verifies the device accepts
 * the config and initializes the VPN component.
 */

import { test, expect } from '../../fixtures/test-base'
import { DeployPO } from '../../page-objects/deploy.po'
import { cleanupE2eEntities } from '../../helpers/cleanup'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const HOST_IP = process.env.HOST_IP ?? MQTT_HOST
const BROKER_URL = `mqtt://${MQTT_HOST}:${MQTT_PORT}`
const DEVICE_BROKER = `mqtt://${HOST_IP}:${MQTT_PORT}`

test.describe('Tier 2: VPN Config Deploy @ota @vpn', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('deploy config with VPN profile to device', async ({ page, api, mqtt }) => {
    // Create VPN profile with unreachable peer (test-only)
    await api.createVpnProfile({
      id: 'e2e_vpn_deploy',
      name: 'Deploy Test VPN',
      enabled: true,
      private_key: 'YGFiY2RlZmdoaWprbG1ub3BxcnN0dXZ3eHl6e3x9fn8=',
      address: '10.99.0.50',
      netmask: '255.255.255.0',
      dns: '1.1.1.1',
      peer_public_key: 'gIGCg4SFhoeIiYqLjI2Oj5CRkpOUlZaXmJmam5ydnp8=',
      peer_endpoint: '192.0.2.1:51820',
      peer_allowed_ips: '10.99.0.0/24',
      peer_persistent_keepalive: 25,
      reconnect_interval_sec: 5,
      connect_timeout_sec: 5,
    })

    // Create pipeline + device for the config
    await api.addDevice({ id: 'e2e_vpn_deploy_dev' })
    await api.addPipeline({
      id: 'e2e_vdep_pipe',
      ingress: {
        type: 'mqtt_sub',
        config: { broker: DEVICE_BROKER, topic: 'e2e/vpn-deploy/in', qos: 0 },
      },
      egress: [{
        type: 'mqtt_pub',
        config: { broker: DEVICE_BROKER, topic: 'e2e/vpn-deploy/out', qos: 0 },
      }],
    })

    // Create config with VPN profile
    const nc = await api.createConfiguration({
      name: 'E2E-VPN-Deploy',
      mappings: [{
        pipeline_id: 'e2e_vdep_pipe',
        devices: [{ device_id: 'e2e_vpn_deploy_dev', auth_profile_id: null }],
      }],
      vpn_profile_id: 'e2e_vpn_deploy',
    })

    // Save version
    const record = await api.saveConfigurationVersion(nc.id, nc.mappings, 'vpn deploy test')

    // Verify assembled config has wireguard section
    const configJson = record.config_json as any
    expect(configJson.wireguard).toBeDefined()
    expect(configJson.wireguard.peer.endpoint).toBe('192.0.2.1:51820')

    // Subscribe for config/ack BEFORE pushing
    const ackSub = mqtt.subscribeBg('config/ack', 30_000)
    await ackSub.ready

    // Push via Deploy page
    const deploy = new DeployPO(page)
    await deploy.navigateTo()
    await deploy.selectConfiguration('E2E-VPN-Deploy')
    await deploy.connectMqtt(BROKER_URL)
    await deploy.clickPushMqtt()
    await deploy.waitForPushStatus('sent')

    // Wait for ACK
    const ack = await ackSub.result
    const ackPayload = JSON.parse(ack)
    expect(ackPayload.status).toBe('ok')

    // Verify pipeline still works (data passthrough)
    const raw = await mqtt.publishUntilResponse({
      pubTopic: 'e2e/vpn-deploy/in',
      pubPayload: '{"vpn_test":true}',
      subTopic: 'e2e/vpn-deploy/out',
      timeoutMs: 30_000,
      intervalMs: 2_000,
    })
    const payload = JSON.parse(raw)
    expect(payload).toHaveProperty('vpn_test', true)
  })
})
