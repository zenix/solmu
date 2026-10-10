// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 1 Full UI Test: WiFi Provisioning HMAC Computation
 *
 * Tests the backend wifi-provision/hmac endpoint using per-device keys
 * on EdgeDevice records (not global settings).
 *
 * Does NOT require a physical device — only the config-ui backend.
 */

import { createHmac } from 'crypto'
import { test, expect } from '../../fixtures/test-base'
import { EdgeDeviceDetailPO } from '../../page-objects/edge-device-detail.po'
import { hasWifiProvKey, readWifiProvKey } from '../../fixtures/st-config-loader'
import { cleanupE2eEntities } from '../../helpers/cleanup'

const TEST_NONCE = 'a'.repeat(64) // 32 bytes of 0xAA
const TEST_SSID = 'E2E_TestNetwork'
const TEST_PASSWORD = 'e2e_secret_pass!'
const WIFI_DEVICE_ID = 'e2e_wifi_prov_device'

test.describe('WiFi Provisioning HMAC', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  // ── API Tests ──────────────────────────────────────────────────────────

  test.describe('API: POST /api/wifi-provision/hmac', () => {
    test('returns 404 when edge device does not exist', async ({ api }) => {
      const err = await api.computeWifiProvHmac('nonexistent_device', TEST_NONCE, TEST_SSID, TEST_PASSWORD)
        .then(() => null)
        .catch((e: Error) => e)
      expect(err).not.toBeNull()
      expect(err!.message).toContain('not found')
    })

    test('returns 422 when wifi_prov_hmac_key_hex is not configured on device', async ({ api }) => {
      // Create device without wifi prov key
      try { await api.addEdgeDevice({ id: WIFI_DEVICE_ID, label: 'WiFi Prov Test' }) } catch { /* exists */ }
      await api.updateEdgeDevice(WIFI_DEVICE_ID, { wifi_prov_hmac_key_hex: '' })

      const err = await api.computeWifiProvHmac(WIFI_DEVICE_ID, TEST_NONCE, TEST_SSID, TEST_PASSWORD)
        .then(() => null)
        .catch((e: Error) => e)
      expect(err).not.toBeNull()
      expect(err!.message).toContain('WiFi provisioning HMAC key not configured')
    })

    test('returns 400 for invalid nonce (wrong length)', async ({ api }) => {
      const testKey = 'b'.repeat(64)
      await api.updateEdgeDevice(WIFI_DEVICE_ID, { wifi_prov_hmac_key_hex: testKey })

      const err = await api.computeWifiProvHmac(WIFI_DEVICE_ID, 'abcd', TEST_SSID, TEST_PASSWORD)
        .then(() => null)
        .catch((e: Error) => e)
      expect(err).not.toBeNull()
      expect(err!.message).toContain('32 bytes')
    })

    test('returns 400 for invalid nonce (not hex)', async ({ api }) => {
      const testKey = 'b'.repeat(64)
      await api.updateEdgeDevice(WIFI_DEVICE_ID, { wifi_prov_hmac_key_hex: testKey })

      const err = await api.computeWifiProvHmac(WIFI_DEVICE_ID, 'zzzz' + 'a'.repeat(60), TEST_SSID, TEST_PASSWORD)
        .then(() => null)
        .catch((e: Error) => e)
      expect(err).not.toBeNull()
      expect(err!.message).toContain('hex')
    })

    test('computes correct HMAC-SHA256 with test key', async ({ api }) => {
      const testKey = 'c'.repeat(64) // 32 bytes of 0xCC
      await api.updateEdgeDevice(WIFI_DEVICE_ID, { wifi_prov_hmac_key_hex: testKey })

      const result = await api.computeWifiProvHmac(WIFI_DEVICE_ID, TEST_NONCE, TEST_SSID, TEST_PASSWORD)
      expect(result.hmac).toBeDefined()
      expect(result.hmac).toHaveLength(64)
      expect(result.hmac).toMatch(/^[0-9a-f]{64}$/)

      // Verify against local computation
      const keyBytes = Buffer.from(testKey, 'hex')
      const nonceBytes = Buffer.from(TEST_NONCE, 'hex')
      const data = Buffer.concat([
        nonceBytes,
        Buffer.from(TEST_SSID),
        Buffer.from(TEST_PASSWORD),
      ])
      const expected = createHmac('sha256', keyBytes).update(data).digest('hex')
      expect(result.hmac).toBe(expected)
    })

    test('different nonces produce different HMACs', async ({ api }) => {
      const testKey = 'd'.repeat(64)
      await api.updateEdgeDevice(WIFI_DEVICE_ID, { wifi_prov_hmac_key_hex: testKey })

      const nonce1 = '1'.repeat(64)
      const nonce2 = '2'.repeat(64)

      const result1 = await api.computeWifiProvHmac(WIFI_DEVICE_ID, nonce1, TEST_SSID, TEST_PASSWORD)
      const result2 = await api.computeWifiProvHmac(WIFI_DEVICE_ID, nonce2, TEST_SSID, TEST_PASSWORD)

      expect(result1.hmac).not.toBe(result2.hmac)
    })

    test('different SSIDs produce different HMACs', async ({ api }) => {
      const testKey = 'e'.repeat(64)
      await api.updateEdgeDevice(WIFI_DEVICE_ID, { wifi_prov_hmac_key_hex: testKey })

      const result1 = await api.computeWifiProvHmac(WIFI_DEVICE_ID, TEST_NONCE, 'NetworkA', TEST_PASSWORD)
      const result2 = await api.computeWifiProvHmac(WIFI_DEVICE_ID, TEST_NONCE, 'NetworkB', TEST_PASSWORD)

      expect(result1.hmac).not.toBe(result2.hmac)
    })

    test('different passwords produce different HMACs', async ({ api }) => {
      const testKey = 'f'.repeat(64)
      await api.updateEdgeDevice(WIFI_DEVICE_ID, { wifi_prov_hmac_key_hex: testKey })

      const result1 = await api.computeWifiProvHmac(WIFI_DEVICE_ID, TEST_NONCE, TEST_SSID, 'pass1')
      const result2 = await api.computeWifiProvHmac(WIFI_DEVICE_ID, TEST_NONCE, TEST_SSID, 'pass2')

      expect(result1.hmac).not.toBe(result2.hmac)
    })

    test('empty password produces valid HMAC (open network)', async ({ api }) => {
      const testKey = 'a1'.repeat(32)
      await api.updateEdgeDevice(WIFI_DEVICE_ID, { wifi_prov_hmac_key_hex: testKey })

      const result = await api.computeWifiProvHmac(WIFI_DEVICE_ID, TEST_NONCE, TEST_SSID, '')
      expect(result.hmac).toHaveLength(64)
      expect(result.hmac).toMatch(/^[0-9a-f]{64}$/)

      // Verify: data = nonce || ssid || "" (empty password)
      const keyBytes = Buffer.from(testKey, 'hex')
      const data = Buffer.concat([
        Buffer.from(TEST_NONCE, 'hex'),
        Buffer.from(TEST_SSID),
      ])
      const expected = createHmac('sha256', keyBytes).update(data).digest('hex')
      expect(result.hmac).toBe(expected)
    })

    test('matches device-side HMAC with real provisioning key', async ({ api }) => {
      test.skip(!hasWifiProvKey(), 'No .wifi_prov_key file — skipping device key test')

      const wifiProvKey = readWifiProvKey()
      await api.updateEdgeDevice(WIFI_DEVICE_ID, { wifi_prov_hmac_key_hex: wifiProvKey })

      const result = await api.computeWifiProvHmac(WIFI_DEVICE_ID, TEST_NONCE, TEST_SSID, TEST_PASSWORD)

      // Verify independently
      const keyBytes = Buffer.from(wifiProvKey, 'hex')
      const data = Buffer.concat([
        Buffer.from(TEST_NONCE, 'hex'),
        Buffer.from(TEST_SSID),
        Buffer.from(TEST_PASSWORD),
      ])
      const expected = createHmac('sha256', keyBytes).update(data).digest('hex')
      expect(result.hmac).toBe(expected)
    })
  })

  // ── UI Tests ───────────────────────────────────────────────────────────

  test.describe('UI: Edge Device detail page WiFi Provisioning', () => {
    test.beforeAll(async () => {
      const api = new (await import('../../fixtures/api-client')).ApiClient()
      const testKey = 'ab'.repeat(32)
      try {
        await api.addEdgeDevice({
          id: WIFI_DEVICE_ID,
          label: 'WiFi Prov Test',
          wifi_prov_hmac_key_hex: testKey,
        })
      } catch {
        await api.updateEdgeDevice(WIFI_DEVICE_ID, { wifi_prov_hmac_key_hex: testKey })
      }
    })

    test('wifi provisioning tool section is visible on edge device detail page', async ({ page }) => {
      const detail = new EdgeDeviceDetailPO(page, WIFI_DEVICE_ID)
      await detail.navigateTo()

      await expect(page.getByText('WiFi Provisioning').first()).toBeVisible()
      await expect(detail.wifiProvNonceInput).toBeVisible()
      await expect(detail.wifiProvSsidInput).toBeVisible()
      await expect(detail.wifiProvPasswordInput).toBeVisible()
      await expect(detail.computeHmacButton).toBeVisible()
    })

    test('compute HMAC button is disabled without nonce and SSID', async ({ page }) => {
      const detail = new EdgeDeviceDetailPO(page, WIFI_DEVICE_ID)
      await detail.navigateTo()

      await expect(detail.computeHmacButton).toBeDisabled()
    })

    test('compute HMAC via UI form produces correct result', async ({ page, api }) => {
      const testKey = 'ab'.repeat(32)
      await api.updateEdgeDevice(WIFI_DEVICE_ID, { wifi_prov_hmac_key_hex: testKey })

      const detail = new EdgeDeviceDetailPO(page, WIFI_DEVICE_ID)
      await detail.navigateTo()

      const hmac = await detail.computeWifiHmac(TEST_NONCE, TEST_SSID, TEST_PASSWORD)

      expect(hmac).toHaveLength(64)
      expect(hmac).toMatch(/^[0-9a-f]{64}$/)

      // Verify against local computation
      const keyBytes = Buffer.from(testKey, 'hex')
      const data = Buffer.concat([
        Buffer.from(TEST_NONCE, 'hex'),
        Buffer.from(TEST_SSID),
        Buffer.from(TEST_PASSWORD),
      ])
      const expected = createHmac('sha256', keyBytes).update(data).digest('hex')
      expect(hmac).toBe(expected)
    })
  })
})
