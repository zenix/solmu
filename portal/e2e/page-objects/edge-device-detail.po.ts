// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

import type { Page, Locator } from '@playwright/test'

/**
 * Edge Device detail page object.
 * Provides access to per-device security fields and WiFi provisioning tool.
 */
export class EdgeDeviceDetailPO {
  constructor(private page: Page, private deviceId: string) {}

  async navigateTo() {
    await this.page.goto(`/edge-devices/${encodeURIComponent(this.deviceId)}`)
    await this.page.waitForLoadState('networkidle')
  }

  // ── Security Fields ────────────────────────────────────────────────────

  get hmacKeyInput(): Locator {
    return this.page.locator('#hmac-key')
  }

  get topicPrefixInput(): Locator {
    return this.page.locator('#topic-prefix')
  }

  get wifiProvKeyInput(): Locator {
    return this.page.locator('#wifi-prov-key')
  }

  get saveButton(): Locator {
    return this.page.getByRole('button', { name: 'Save' })
  }

  async save() {
    await Promise.all([
      this.page.waitForResponse((r) =>
        r.url().includes('/api/edge-devices/') && r.request().method() === 'PUT',
      ),
      this.saveButton.click(),
    ])
  }

  // ── WiFi Provisioning ──────────────────────────────────────────────────

  get wifiProvNonceInput(): Locator {
    return this.page.locator('#wifi-prov-nonce')
  }

  get wifiProvSsidInput(): Locator {
    return this.page.locator('#wifi-prov-ssid')
  }

  get wifiProvPasswordInput(): Locator {
    return this.page.locator('#wifi-prov-password')
  }

  get computeHmacButton(): Locator {
    return this.page.getByRole('button', { name: 'Compute HMAC' })
  }

  async computeWifiHmac(nonce: string, ssid: string, password: string): Promise<string> {
    await this.wifiProvNonceInput.fill(nonce)
    await this.wifiProvSsidInput.fill(ssid)
    await this.wifiProvPasswordInput.fill(password)
    await this.computeHmacButton.click()

    const hmacInput = this.page.locator('input[readonly]')
    await hmacInput.waitFor({ state: 'visible', timeout: 10_000 })
    const value = await hmacInput.inputValue()
    return value
  }
}
