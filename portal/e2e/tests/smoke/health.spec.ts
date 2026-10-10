// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Smoke tests — quick health checks (~30s).
 * Verifies: backend reachable, frontend loads, MQTT connects.
 */

import { test, expect } from '../../fixtures/test-base'

const BACKEND_URL = process.env.BACKEND_URL ?? 'http://localhost:8000'

test.describe('Smoke: Health Checks', () => {
  test('backend API is reachable', async ({ api }) => {
    const settings = await api.getSettings()
    expect(settings).toBeDefined()
    expect(settings).toHaveProperty('default_mqtt_broker')
  })

  test('backend health endpoint responds', async () => {
    const res = await fetch(`${BACKEND_URL}/health`)
    expect(res.ok).toBe(true)
  })

  test('frontend loads successfully', async ({ page }) => {
    await page.goto('/')
    await page.waitForLoadState('networkidle')

    // Dashboard should have the SOLMU title
    await expect(page.locator('aside').getByText('SOLMU', { exact: true })).toBeVisible()
  })

  test('sidebar navigation renders all items', async ({ page }) => {
    await page.goto('/')
    await page.waitForLoadState('networkidle')

    const nav = page.locator('aside nav')
    await expect(nav.locator('a', { hasText: 'Dashboard' })).toBeVisible()
    await expect(nav.locator('a', { hasText: 'Configurations' })).toBeVisible()
    await expect(nav.locator('a', { hasText: 'Pipelines' })).toBeVisible()
    await expect(nav.getByRole('link', { name: 'Sensors', exact: true })).toBeVisible()
    await expect(nav.getByRole('link', { name: 'Gateways', exact: true })).toBeVisible()
    await expect(nav.locator('a', { hasText: 'Deploy' })).toBeVisible()
    await expect(nav.getByRole('link', { name: 'Crypto Tools', exact: true })).toBeVisible()
    await expect(nav.locator('a', { hasText: 'Settings' })).toBeVisible()
  })

  test('MQTT broker is reachable', async ({ mqtt }) => {
    expect(mqtt.isConnected).toBe(true)
  })

  test('API can list pipelines (empty or not)', async ({ api }) => {
    const pipelines = await api.getPipelines()
    expect(Array.isArray(pipelines)).toBe(true)
  })

  test('API can list devices (empty or not)', async ({ api }) => {
    const devices = await api.getDevices()
    expect(Array.isArray(devices)).toBe(true)
  })

  test('API can list configurations (empty or not)', async ({ api }) => {
    const configs = await api.listConfigurations()
    expect(Array.isArray(configs)).toBe(true)
  })
})
