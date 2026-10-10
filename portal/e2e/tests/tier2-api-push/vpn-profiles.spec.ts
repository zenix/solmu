// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API Tests: VPN Profile CRUD + Config Assembly
 *
 * Tests VPN profile lifecycle and integration with named configurations:
 * - Create/list/update/delete VPN profiles
 * - Private key encryption round-trip
 * - Referential integrity (409 on delete when referenced)
 * - Config assembly with/without VPN profile
 */

import { test, expect } from '../../fixtures/test-base'
import { cleanupE2eEntities } from '../../helpers/cleanup'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const HOST_IP = process.env.HOST_IP ?? MQTT_HOST
const DEVICE_BROKER = `mqtt://${HOST_IP}:${MQTT_PORT}`

const VPN_PROFILE_ID = 'e2e_vpn_test'
const VPN_PROFILE = {
  id: VPN_PROFILE_ID,
  name: 'E2E VPN Test',
  description: 'Test VPN profile',
  enabled: true,
  private_key: 'AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8=',
  address: '10.99.0.2',
  netmask: '255.255.255.0',
  dns: '1.1.1.1',
  peer_public_key: 'ICEiIyQlJicoKSorLC0uLzAxMjM0NTY3ODk6Ozw9Pj8=',
  peer_preshared_key: 'QEFCQ0RFRkdISUpLTE1OT1BRUlNUVVZXWFlaW1xdXl8=',
  peer_endpoint: '192.0.2.1:51820',
  peer_allowed_ips: '10.99.0.0/24',
  peer_persistent_keepalive: 25,
  reconnect_interval_sec: 5,
  connect_timeout_sec: 5,
}

test.describe('Tier 2: VPN Profile CRUD', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('create VPN profile with all fields', async ({ api }) => {
    const profile = await api.createVpnProfile(VPN_PROFILE)
    expect(profile.id).toBe(VPN_PROFILE_ID)
    expect(profile.name).toBe('E2E VPN Test')
    expect(profile.address).toBe('10.99.0.2')
    expect(profile.peer_endpoint).toBe('192.0.2.1:51820')
    expect(profile.enabled).toBe(true)
  })

  test('duplicate create returns 409', async ({ api }) => {
    // ApiClient handles 409 idempotently
    const profile = await api.createVpnProfile(VPN_PROFILE)
    expect(profile.id).toBe(VPN_PROFILE_ID)
  })

  test('list VPN profiles includes created profile', async ({ api }) => {
    const profiles = await api.getVpnProfiles()
    const found = profiles.find((p) => p.id === VPN_PROFILE_ID)
    expect(found).toBeDefined()
    expect(found!.name).toBe('E2E VPN Test')
    expect(found!.peer_endpoint).toBe('192.0.2.1:51820')
  })

  test('private key is decrypted in response (round-trip)', async ({ api }) => {
    const profiles = await api.getVpnProfiles()
    const found = profiles.find((p) => p.id === VPN_PROFILE_ID)
    expect(found).toBeDefined()
    // The private key should be returned decrypted (server encrypts at rest, decrypts for API)
    expect(found!.private_key).toBe(VPN_PROFILE.private_key)
  })

  test('update VPN profile fields', async ({ api }) => {
    const updated = await api.updateVpnProfile(VPN_PROFILE_ID, {
      name: 'E2E VPN Updated',
      address: '10.99.0.3',
      dns: '8.8.8.8',
      peer_persistent_keepalive: 30,
    })
    expect(updated.name).toBe('E2E VPN Updated')
    expect(updated.address).toBe('10.99.0.3')
    expect(updated.dns).toBe('8.8.8.8')
    expect(updated.peer_persistent_keepalive).toBe(30)
    // Unchanged fields should remain
    expect(updated.peer_endpoint).toBe('192.0.2.1:51820')
  })

  test('update non-existent profile returns 404', async ({ api }) => {
    await expect(
      api.updateVpnProfile('e2e_nonexistent', { name: 'Nope' })
    ).rejects.toThrow(/404/)
  })

  test('delete non-existent profile returns 404', async ({ api }) => {
    await expect(api.deleteVpnProfile('e2e_nonexistent')).rejects.toThrow(/404/)
  })

  test('delete VPN profile referenced by configuration returns 409', async ({ api }) => {
    // Create supporting entities
    const device = await api.addDevice({ id: 'e2e_vpn_dev' })
    const pipeline = await api.addPipeline({
      id: 'e2e_vpn_pipe',
      ingress: { type: 'mqtt_sub', config: { broker: DEVICE_BROKER, topic: 'e2e/vpn/in', qos: 0 } },
      egress: [{ type: 'mqtt_pub', config: { broker: DEVICE_BROKER, topic: 'e2e/vpn/out', qos: 0 } }],
    })

    // Create config referencing the VPN profile
    const config = await api.createConfiguration({
      name: 'E2E-VPN-Ref-Test',
      mappings: [{ pipeline_id: 'e2e_vpn_pipe', devices: [{ device_id: 'e2e_vpn_dev', auth_profile_id: null }] }],
      vpn_profile_id: VPN_PROFILE_ID,
    })

    // Attempt to delete the referenced VPN profile
    await expect(api.deleteVpnProfile(VPN_PROFILE_ID)).rejects.toThrow(/409/)

    // Clean up: remove VPN ref from config, then delete
    await api.updateConfiguration(config.id, { vpn_profile_id: '' })
  })

  test('delete VPN profile succeeds when unreferenced', async ({ api }) => {
    // Create a separate profile just for deletion
    const tempProfile = await api.createVpnProfile({
      id: 'e2e_vpn_temp',
      name: 'Temp VPN',
      enabled: true,
      private_key: 'YGFiY2RlZmdoaWprbG1ub3BxcnN0dXZ3eHl6e3x9fn8=',
      address: '10.99.0.99',
      peer_public_key: 'gIGCg4SFhoeIiYqLjI2Oj5CRkpOUlZaXmJmam5ydnp8=',
      peer_endpoint: '192.0.2.99:51820',
      peer_allowed_ips: '10.99.0.0/24',
    })
    await api.deleteVpnProfile('e2e_vpn_temp')

    const profiles = await api.getVpnProfiles()
    expect(profiles.find((p) => p.id === 'e2e_vpn_temp')).toBeUndefined()
  })
})

test.describe('Tier 2: VPN Config Assembly', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('config with VPN profile includes wireguard section', async ({ api }) => {
    // Create VPN profile
    await api.createVpnProfile({
      id: 'e2e_vpn_asm',
      name: 'Assembly Test VPN',
      enabled: true,
      private_key: 'oKGio6SlpqeoqaqrrK2ur7CxsrO0tba3uLm6u7y9vr8=',
      address: '10.99.0.5',
      netmask: '255.255.255.0',
      dns: '1.1.1.1',
      peer_public_key: 'wMHCw8TFxsfIycrLzM3Oz9DR0tPU1dbX2Nna29zd3t8=',
      peer_endpoint: '192.0.2.5:51820',
      peer_allowed_ips: '10.99.0.0/24',
      peer_persistent_keepalive: 25,
      reconnect_interval_sec: 5,
      connect_timeout_sec: 5,
    })

    // Create pipeline + device
    await api.addDevice({ id: 'e2e_vpn_asm_dev' })
    await api.addPipeline({
      id: 'e2e_vasm_pipe',
      ingress: { type: 'mqtt_sub', config: { broker: DEVICE_BROKER, topic: 'e2e/asm/in', qos: 0 } },
      egress: [{ type: 'mqtt_pub', config: { broker: DEVICE_BROKER, topic: 'e2e/asm/out', qos: 0 } }],
    })

    // Create config with VPN profile
    const nc = await api.createConfiguration({
      name: 'E2E-VPN-Assembly',
      mappings: [{ pipeline_id: 'e2e_vasm_pipe', devices: [{ device_id: 'e2e_vpn_asm_dev', auth_profile_id: null }] }],
      vpn_profile_id: 'e2e_vpn_asm',
    })

    // Save version to trigger assembly
    const record = await api.saveConfigurationVersion(nc.id, nc.mappings, 'vpn assembly test')

    // Verify wireguard section in assembled config
    const configJson = record.config_json as any
    expect(configJson.wireguard).toBeDefined()
    expect(configJson.wireguard.enabled).toBe(true)
    expect(configJson.wireguard.address).toBe('10.99.0.5')
    expect(configJson.wireguard.netmask).toBe('255.255.255.0')
    expect(configJson.wireguard.dns).toBe('1.1.1.1')
    expect(configJson.wireguard.peer).toBeDefined()
    expect(configJson.wireguard.peer.endpoint).toBe('192.0.2.5:51820')
    expect(configJson.wireguard.peer.public_key).toBe('wMHCw8TFxsfIycrLzM3Oz9DR0tPU1dbX2Nna29zd3t8=')
    expect(configJson.wireguard.peer.allowed_ips).toBe('10.99.0.0/24')
    expect(configJson.wireguard.peer.persistent_keepalive).toBe(25)
    expect(configJson.wireguard.reconnect_interval_sec).toBe(5)
    expect(configJson.wireguard.connect_timeout_sec).toBe(5)
    // Private key should be decrypted in assembled config
    expect(configJson.wireguard.private_key).toBe('oKGio6SlpqeoqaqrrK2ur7CxsrO0tba3uLm6u7y9vr8=')
  })

  test('config without VPN profile has no wireguard section', async ({ api }) => {
    await api.addDevice({ id: 'e2e_vpn_novpn_dev' })
    await api.addPipeline({
      id: 'e2e_vnov_pipe',
      ingress: { type: 'mqtt_sub', config: { broker: DEVICE_BROKER, topic: 'e2e/novpn/in', qos: 0 } },
      egress: [{ type: 'mqtt_pub', config: { broker: DEVICE_BROKER, topic: 'e2e/novpn/out', qos: 0 } }],
    })

    const nc = await api.createConfiguration({
      name: 'E2E-VPN-NoVPN',
      mappings: [{ pipeline_id: 'e2e_vnov_pipe', devices: [{ device_id: 'e2e_vpn_novpn_dev', auth_profile_id: null }] }],
    })

    const record = await api.saveConfigurationVersion(nc.id, nc.mappings, 'no vpn test')
    const configJson = record.config_json as any
    expect(configJson.wireguard).toBeUndefined()
  })

  test('update configuration to add/remove VPN profile changes assembly', async ({ api }) => {
    // Create VPN profile
    await api.createVpnProfile({
      id: 'e2e_vpn_toggle',
      name: 'Toggle VPN',
      enabled: true,
      private_key: '4OHi4+Tl5ufo6err7O3u7/Dx8vP09fb3+Pn6+/z9/v8=',
      address: '10.99.0.10',
      peer_public_key: 'gIGCg4SFhoeIiYqLjI2Oj5CRkpOUlZaXmJmam5ydnp8=',
      peer_endpoint: '192.0.2.10:51820',
      peer_allowed_ips: '10.99.0.0/24',
    })

    await api.addDevice({ id: 'e2e_vpn_toggle_dev' })
    await api.addPipeline({
      id: 'e2e_vtog_pipe',
      ingress: { type: 'mqtt_sub', config: { broker: DEVICE_BROKER, topic: 'e2e/toggle/in', qos: 0 } },
      egress: [{ type: 'mqtt_pub', config: { broker: DEVICE_BROKER, topic: 'e2e/toggle/out', qos: 0 } }],
    })

    // Create config without VPN
    const nc = await api.createConfiguration({
      name: 'E2E-VPN-Toggle',
      mappings: [{ pipeline_id: 'e2e_vtog_pipe', devices: [{ device_id: 'e2e_vpn_toggle_dev', auth_profile_id: null }] }],
    })

    let record = await api.saveConfigurationVersion(nc.id, nc.mappings, 'no vpn')
    expect((record.config_json as any).wireguard).toBeUndefined()

    // Add VPN profile
    await api.updateConfiguration(nc.id, { vpn_profile_id: 'e2e_vpn_toggle' })
    record = await api.saveConfigurationVersion(nc.id, nc.mappings, 'with vpn')
    expect((record.config_json as any).wireguard).toBeDefined()
    expect((record.config_json as any).wireguard.address).toBe('10.99.0.10')

    // Remove VPN profile
    await api.updateConfiguration(nc.id, { vpn_profile_id: '' })
    record = await api.saveConfigurationVersion(nc.id, nc.mappings, 'vpn removed')
    expect((record.config_json as any).wireguard).toBeUndefined()
  })
})
