// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Smoke tests — Tools (Crypto Tools) page.
 * Verifies: page loads, tabs work, client-side HMAC/SHA-256 calculations are correct.
 * No device or backend state needed — everything is computed in-browser.
 */

import { test, expect } from '../../fixtures/test-base'

// Known test vector: HMAC-SHA256("key", "message")
// Key (hex): 6b6579  ("key" in ASCII)
const TEST_KEY_HEX = '6b6579'
const TEST_MESSAGE = 'The quick brown fox jumps over the lazy dog'
// HMAC-SHA256(hex "6b6579", "The quick brown fox jumps over the lazy dog")
const EXPECTED_HMAC =
  'f7bc83f430538424b13298e6aa6fb143ef4d59a14946175997479dbc2d1a3cd8'

// SHA-256("abc")
const SHA256_ABC = 'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad'

/** Scoped locator for the currently active Radix tab panel. */
function activePanel(page: import('@playwright/test').Page) {
  return page.locator('[role="tabpanel"][data-state="active"]')
}

test.describe('Smoke: Crypto Tools', () => {
  test('tools page loads with all tabs', async ({ page }) => {
    await page.goto('/tools')
    await page.waitForLoadState('networkidle')

    await expect(page.locator('h1', { hasText: 'Crypto Tools' })).toBeVisible()

    // All five tabs should be visible
    const tabList = page.getByRole('tablist')
    await expect(tabList.getByRole('tab', { name: 'Config OTA' })).toBeVisible()
    await expect(tabList.getByRole('tab', { name: 'Model OTA' })).toBeVisible()
    await expect(tabList.getByRole('tab', { name: 'WiFi Prov' })).toBeVisible()
    await expect(tabList.getByRole('tab', { name: 'Generic HMAC' })).toBeVisible()
    await expect(tabList.getByRole('tab', { name: 'SHA-256' })).toBeVisible()
  })

  test('sidebar has Crypto Tools link and navigates to /tools', async ({ page }) => {
    await page.goto('/')
    await page.waitForLoadState('networkidle')

    const toolsLink = page.locator('aside nav').getByRole('link', { name: 'Crypto Tools', exact: true })
    await expect(toolsLink).toBeVisible()
    await toolsLink.click()
    await expect(page).toHaveURL(/\/tools/)
    await expect(page.locator('h1', { hasText: 'Crypto Tools' })).toBeVisible()
  })

  test('Generic HMAC tab computes correct HMAC-SHA256', async ({ page }) => {
    await page.goto('/tools')
    await page.waitForLoadState('networkidle')

    await page.getByRole('tab', { name: 'Generic HMAC' }).click()
    const panel = activePanel(page)

    await panel.getByLabel('HMAC Key (hex)').fill(TEST_KEY_HEX)
    await panel.getByPlaceholder('Enter text...').fill(TEST_MESSAGE)
    await panel.getByRole('button', { name: 'Calculate' }).click()

    await expect(panel.getByPlaceholder('Result will appear here')).toHaveValue(EXPECTED_HMAC)
  })

  test('Generic HMAC tab computes correct HMAC-SHA256 with hex input', async ({ page }) => {
    await page.goto('/tools')
    await page.waitForLoadState('networkidle')

    await page.getByRole('tab', { name: 'Generic HMAC' }).click()
    const panel = activePanel(page)

    // RFC 2104 test vector
    const keyHex = '0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b'
    const dataHex = '4869205468657265'
    const expectedHmac = 'b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7'

    await panel.getByLabel('HMAC Key (hex)').fill(keyHex)

    // Switch to Hex input mode
    await panel.getByRole('button', { name: 'Hex', exact: true }).click()
    await panel.getByPlaceholder('Enter hex-encoded data...').fill(dataHex)

    await panel.getByRole('button', { name: 'Calculate' }).click()

    await expect(panel.getByPlaceholder('Result will appear here')).toHaveValue(expectedHmac)
  })

  test('SHA-256 tab computes correct hash', async ({ page }) => {
    await page.goto('/tools')
    await page.waitForLoadState('networkidle')

    await page.getByRole('tab', { name: 'SHA-256' }).click()
    const panel = activePanel(page)

    await panel.getByPlaceholder('Enter text...').fill('abc')
    await panel.getByRole('button', { name: 'Calculate' }).click()

    await expect(panel.getByPlaceholder('Result will appear here')).toHaveValue(SHA256_ABC)
  })

  test('Config OTA tab compacts JSON and computes HMAC', async ({ page }) => {
    await page.goto('/tools')
    await page.waitForLoadState('networkidle')

    // Config OTA is the default tab
    const panel = activePanel(page)

    await panel.getByLabel(/HMAC Key.*Slot 1/).fill(TEST_KEY_HEX)

    const jsonArea = panel.getByPlaceholder(/pipelines/)
    await jsonArea.fill('{\n  "devices": [],\n  "pipelines": []\n}')

    await panel.getByRole('button', { name: 'Compact JSON' }).click()
    await expect(jsonArea).toHaveValue('{"devices":[],"pipelines":[]}')

    await panel.getByRole('button', { name: 'Calculate' }).click()

    const resultInput = panel.getByPlaceholder('Result will appear here')
    await expect(resultInput).not.toHaveValue('')
    const value = await resultInput.inputValue()
    expect(value).toMatch(/^[0-9a-f]{64}$/)
  })

  test('WiFi Provisioning tab validates nonce length', async ({ page }) => {
    await page.goto('/tools')
    await page.waitForLoadState('networkidle')

    await page.getByRole('tab', { name: 'WiFi Prov' }).click()
    const panel = activePanel(page)

    await panel.getByLabel(/HMAC Key.*Slot 15/).fill('aabbccdd')
    await panel.getByLabel(/Challenge Nonce/).fill('aabb')

    await expect(panel.getByText('Must be exactly 64 hex characters')).toBeVisible()
  })

  test('Clear button resets all fields', async ({ page }) => {
    await page.goto('/tools')
    await page.waitForLoadState('networkidle')

    await page.getByRole('tab', { name: 'Generic HMAC' }).click()
    const panel = activePanel(page)

    await panel.getByLabel('HMAC Key (hex)').fill(TEST_KEY_HEX)
    await panel.getByPlaceholder('Enter text...').fill('test')
    await panel.getByRole('button', { name: 'Calculate' }).click()

    const resultInput = panel.getByPlaceholder('Result will appear here')
    await expect(resultInput).not.toHaveValue('')

    await panel.getByRole('button', { name: 'Clear' }).click()

    await expect(panel.getByLabel('HMAC Key (hex)')).toHaveValue('')
    await expect(panel.getByPlaceholder('Enter text...')).toHaveValue('')
    await expect(resultInput).toHaveValue('')
  })
})
