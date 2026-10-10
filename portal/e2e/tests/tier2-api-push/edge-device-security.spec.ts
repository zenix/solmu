// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API Tests: Edge Device Security Fields
 *
 * Tests CRUD operations on per-device security fields:
 * hmac_key_hex, topic_prefix, wifi_prov_hmac_key_hex.
 */

import { test, expect } from '../../fixtures/test-base'
import { cleanupE2eEntities } from '../../helpers/cleanup'

const DEVICE_ID = 'e2e_security_test'

test.describe('Tier 2: Edge Device Security CRUD', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('create edge device with HMAC key', async ({ api }) => {
    const device = await api.addEdgeDevice({
      id: DEVICE_ID,
      label: 'Security Test',
      hmac_key_hex: 'aa'.repeat(32),
    })
    expect(device.id).toBe(DEVICE_ID)
    expect(device.hmac_key_configured).toBe(true)
  })

  test('HMAC key is write-only (not returned in GET)', async ({ api }) => {
    const devices = await api.getEdgeDevices()
    const device = devices.find((d) => d.id === DEVICE_ID)
    expect(device).toBeDefined()
    expect(device!.hmac_key_configured).toBe(true)
    // Key value must NOT be in the response
    expect((device as any).hmac_key_hex).toBeUndefined()
  })

  test('update HMAC key on existing device', async ({ api }) => {
    const updated = await api.updateEdgeDevice(DEVICE_ID, {
      hmac_key_hex: 'bb'.repeat(32),
    })
    expect(updated.hmac_key_configured).toBe(true)
  })

  test('clear HMAC key with empty string', async ({ api }) => {
    const updated = await api.updateEdgeDevice(DEVICE_ID, {
      hmac_key_hex: '',
    })
    expect(updated.hmac_key_configured).toBe(false)
  })

  test('set and read topic_prefix', async ({ api }) => {
    const updated = await api.updateEdgeDevice(DEVICE_ID, {
      topic_prefix: 'custom/prefix',
    })
    expect(updated.topic_prefix).toBe('custom/prefix')
  })

  test('clear topic_prefix with empty string', async ({ api }) => {
    const updated = await api.updateEdgeDevice(DEVICE_ID, {
      topic_prefix: '',
    })
    expect(updated.topic_prefix).toBeNull()
  })

  test('set wifi_prov_hmac_key_hex', async ({ api }) => {
    const updated = await api.updateEdgeDevice(DEVICE_ID, {
      wifi_prov_hmac_key_hex: 'cc'.repeat(32),
    })
    expect(updated.wifi_prov_hmac_key_configured).toBe(true)
    expect((updated as any).wifi_prov_hmac_key_hex).toBeUndefined()
  })

  test('clear wifi_prov_hmac_key_hex', async ({ api }) => {
    const updated = await api.updateEdgeDevice(DEVICE_ID, {
      wifi_prov_hmac_key_hex: '',
    })
    expect(updated.wifi_prov_hmac_key_configured).toBe(false)
  })

  test('create device with all security fields', async ({ api }) => {
    const device = await api.addEdgeDevice({
      id: 'e2e_security_full',
      label: 'Full Security',
      hmac_key_hex: 'dd'.repeat(32),
      topic_prefix: 'devices/full',
      wifi_prov_hmac_key_hex: 'ee'.repeat(32),
    })
    expect(device.hmac_key_configured).toBe(true)
    expect(device.topic_prefix).toBe('devices/full')
    expect(device.wifi_prov_hmac_key_configured).toBe(true)
  })
})
