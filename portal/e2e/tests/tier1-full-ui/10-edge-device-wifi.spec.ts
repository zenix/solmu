// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 1 Full UI Test: WiFi Provisioning on Edge Device Detail Page
 *
 * Tests the WiFi provisioning tool UI on the per-device detail page.
 * Does NOT require a physical device — only the config-ui backend.
 */

import { createHmac } from 'crypto'
import { test, expect } from '../../fixtures/test-base'
import { EdgeDeviceDetailPO } from '../../page-objects/edge-device-detail.po'
import { cleanupE2eEntities } from '../../helpers/cleanup'

const TEST_NONCE = 'a'.repeat(64)
const TEST_SSID = 'E2E_WiFiTest'
const TEST_PASSWORD = 'test_password_123'
const DEVICE_ID = 'e2e_wifi_ui_device'
const TEST_KEY = 'ab'.repeat(32)

test.describe('Edge Device WiFi Provisioning UI', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test.beforeAll(async () => {
    const api = new (await import('../../fixtures/api-client')).ApiClient()
    try {
      await api.addEdgeDevice({
        id: DEVICE_ID,
        label: 'WiFi UI Test',
        wifi_prov_hmac_key_hex: TEST_KEY,
      })
    } catch {
      await api.updateEdgeDevice(DEVICE_ID, { wifi_prov_hmac_key_hex: TEST_KEY })
    }
  })

  test('edge device detail page loads', async ({ page }) => {
    const detail = new EdgeDeviceDetailPO(page, DEVICE_ID)
    await detail.navigateTo()

    await expect(page.getByText(DEVICE_ID)).toBeVisible()
  })

  test('wifi provisioning section is visible', async ({ page }) => {
    const detail = new EdgeDeviceDetailPO(page, DEVICE_ID)
    await detail.navigateTo()

    await expect(page.getByText('WiFi Provisioning').first()).toBeVisible()
    await expect(detail.wifiProvNonceInput).toBeVisible()
    await expect(detail.wifiProvSsidInput).toBeVisible()
    await expect(detail.wifiProvPasswordInput).toBeVisible()
  })

  test('compute HMAC button disabled without required fields', async ({ page }) => {
    const detail = new EdgeDeviceDetailPO(page, DEVICE_ID)
    await detail.navigateTo()

    await expect(detail.computeHmacButton).toBeDisabled()
  })

  test('compute HMAC produces correct result', async ({ page }) => {
    const detail = new EdgeDeviceDetailPO(page, DEVICE_ID)
    await detail.navigateTo()

    const hmac = await detail.computeWifiHmac(TEST_NONCE, TEST_SSID, TEST_PASSWORD)

    expect(hmac).toHaveLength(64)
    expect(hmac).toMatch(/^[0-9a-f]{64}$/)

    // Verify against local computation
    const keyBytes = Buffer.from(TEST_KEY, 'hex')
    const data = Buffer.concat([
      Buffer.from(TEST_NONCE, 'hex'),
      Buffer.from(TEST_SSID),
      Buffer.from(TEST_PASSWORD),
    ])
    const expected = createHmac('sha256', keyBytes).update(data).digest('hex')
    expect(hmac).toBe(expected)
  })

  test('different inputs produce different HMACs', async ({ page }) => {
    const detail = new EdgeDeviceDetailPO(page, DEVICE_ID)
    await detail.navigateTo()

    const hmac1 = await detail.computeWifiHmac(TEST_NONCE, 'NetworkA', TEST_PASSWORD)
    const hmac2 = await detail.computeWifiHmac(TEST_NONCE, 'NetworkB', TEST_PASSWORD)

    expect(hmac1).not.toBe(hmac2)
  })
})
