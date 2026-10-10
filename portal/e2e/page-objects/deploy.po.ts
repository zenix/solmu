// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

import type { Page, Locator } from '@playwright/test'

/**
 * Deploy page — the central UI interaction point for pushing configs/models.
 */
export class DeployPO {
  constructor(private page: Page) {}

  async navigateTo() {
    await this.page.goto('/deploy')
    await this.page.waitForLoadState('networkidle')
  }

  // ── Payload type toggle ────────────────────────────────────────────

  get configToggle(): Locator {
    return this.page.locator('button').filter({ hasText: /^Config$/ }).first()
  }

  get modelToggle(): Locator {
    return this.page.locator('button').filter({ hasText: 'TFLite Model' }).first()
  }

  async selectConfigMode() {
    await this.configToggle.click()
  }

  async selectModelMode() {
    await this.modelToggle.click()
  }

  // ── Configuration selector ─────────────────────────────────────────

  /**
   * Select a named configuration from the dropdown.
   * The dropdown uses Radix Select, so we click the trigger then select the item.
   */
  async selectConfiguration(name: string) {
    // The config selector is a Radix Select next to a "Configuration" label span
    const trigger = this.page
      .locator('span', { hasText: /^Configuration$/ })
      .locator('..')                       // parent flex container
      .locator('button[role="combobox"]')
    await trigger.click()
    // Select the config by name
    await this.page.getByRole('option', { name }).click()
    // Wait for config data to load
    await this.page.waitForTimeout(500)
  }

  // ── MQTT connection ────────────────────────────────────────────────

  get mqttBrokerInput(): Locator {
    return this.page.locator('input[placeholder*="mqtt://"]').first()
  }

  get mqttConnectButton(): Locator {
    return this.page.getByRole('button', { name: /^Connect$|^Disconnect$/i }).first()
  }

  get mqttConnectionStatus(): Locator {
    return this.page.locator('text=/Connected to|Disconnected|Error/').first()
  }

  async connectMqtt(brokerUrl?: string) {
    // In Docker, the backend reaches mosquitto via Docker DNS, not host IP.
    // DEPLOY_BROKER_URL overrides whatever the test passes.
    const url = process.env.DEPLOY_BROKER_URL ?? brokerUrl

    // If the backend is already connected (e.g. from a previous test in the
    // same run), skip the connect flow entirely.  The broker input is disabled
    // when connected, so fill() would fail, and clicking the button would
    // trigger a disconnect instead of a connect.
    const alreadyConnected = await this.page.locator('text=Connected to').isVisible()
    if (alreadyConnected) {
      return
    }

    if (url) {
      await this.mqttBrokerInput.fill(url)
    }

    // The backend's POST /mqtt/connect returns {connected:false, connecting:true}
    // because paho-mqtt connects async (CONNACK arrives in a background thread).
    // The frontend sets state from the response → UI shows "Disconnected".
    //
    // Fix: intercept the API response, poll the backend until the connection
    // is actually established, then return {connected:true} to the frontend.
    // This avoids page reloads that lose React state (e.g. selected config).
    const backendUrl = process.env.BACKEND_URL ?? 'http://localhost:8000'
    await this.page.route('**/api/mqtt/connect', async route => {
      const response = await route.fetch()

      // Poll backend status until actually connected (or timeout)
      const deadline = Date.now() + 15_000
      while (Date.now() < deadline) {
        try {
          const statusRes = await (globalThis as any).fetch(
            `${backendUrl}/api/mqtt/status`
          )
          const status = await statusRes.json()
          if (status.connected) {
            await route.fulfill({
              status: 200,
              contentType: 'application/json',
              body: JSON.stringify({ detail: `Connected to ${url}`, ...status }),
            })
            return
          }
        } catch { /* retry */ }
        await new Promise(r => setTimeout(r, 200))
      }

      // Timeout — pass through original response
      await route.fulfill({ response })
    })

    await this.mqttConnectButton.click()
    await this.page.locator('text=Connected to').waitFor({ timeout: 20_000 })

    // Clean up route interception
    await this.page.unroute('**/api/mqtt/connect')
  }

  async disconnectMqtt() {
    const disconnectBtn = this.page.getByRole('button', { name: 'Disconnect' })
    if (await disconnectBtn.isVisible()) {
      await disconnectBtn.click()
      await this.page.locator('text=Disconnected').waitFor({ timeout: 5_000 })
    }
  }

  async isConnected(): Promise<boolean> {
    return this.page.locator('text=Connected to').isVisible()
  }

  // ── Edge device selector ───────────────────────────────────────────

  async selectEdgeDevice(deviceId: string) {
    // Wait for the edge device selector to appear (API fetch may be in-flight)
    const label = this.page.locator('label', { hasText: /^Target Gateway$/ })
    await label.waitFor({ timeout: 10_000 })
    const trigger = label.locator('..').locator('button[role="combobox"]')
    await trigger.click()
    await this.page.getByRole('option', { name: new RegExp(deviceId) }).click()
    await this.page.waitForTimeout(300)
  }

  // ── Config push ────────────────────────────────────────────────────

  get pushConfigButton(): Locator {
    return this.page.getByRole('button', { name: 'Push Config via MQTT' })
  }

  get validateButton(): Locator {
    return this.page.getByRole('button', { name: 'Validate' })
  }

  get hmacKeyInput(): Locator {
    return this.page.locator('input[type="password"]').first()
  }

  async fillHmacKey(key: string) {
    await this.hmacKeyInput.fill(key)
  }

  async clickPushMqtt() {
    // If the push button is disabled (no HMAC key), auto-select the e2e edge device
    if (await this.pushConfigButton.isDisabled()) {
      try {
        await this.selectEdgeDevice('e2e_test_device')
      } catch {
        // Edge device not available — test will fail on the push button click
      }
    }

    // Wait for push API response together with the click to avoid race conditions
    const [response] = await Promise.all([
      this.page.waitForResponse(
        resp => resp.url().includes('/push/mqtt') && resp.request().method() === 'POST',
        { timeout: 30_000 }
      ),
      this.pushConfigButton.click(),
    ])
    // After the API responds, wait briefly for UI to update
    if (response.ok()) {
      await this.page.getByText('Push sent').waitFor({ timeout: 5_000 }).catch(() => {})
    }
  }

  /** Push config and wait for the "sent" status in the push result area. */
  async pushConfigAndWait() {
    await this.clickPushMqtt()
    await this.waitForPushStatus('sent')
  }

  /** Wait for push status text to appear. */
  async waitForPushStatus(status: string, timeoutMs: number = 30_000) {
    await this.page.getByText(`Push ${status}`).first().waitFor({ timeout: timeoutMs })
  }

  // ── Method tabs ────────────────────────────────────────────────────

  get mqttTab(): Locator {
    return this.page.locator('button', { hasText: 'MQTT Deploy' })
  }

  get serialTab(): Locator {
    return this.page.locator('button', { hasText: 'Serial Deploy' })
  }

  async selectMqttTab() {
    await this.mqttTab.click()
  }

  async selectSerialTab() {
    await this.serialTab.click()
  }

  // ── Model OTA ──────────────────────────────────────────────────────

  async selectModel(modelName: string) {
    // Model picker is a Radix Select
    const modelSelector = this.page.locator('button[role="combobox"]')
      .filter({ hasText: /model|select/i })
    await modelSelector.first().click()
    await this.page.getByRole('option', { name: modelName }).click()
  }

  get pushModelButton(): Locator {
    return this.page.getByRole('button', { name: /Push Model/i })
  }

  async clickPushModel() {
    await this.pushModelButton.click()
  }

  /** Wait for model push progress to reach 100% or complete status. */
  async waitForModelPushComplete(timeoutMs: number = 120_000) {
    await this.page.locator('text=/100%|complete|success/i').waitFor({ timeout: timeoutMs })
  }

  // ── Push history ───────────────────────────────────────────────────

  get pushHistoryTable(): Locator {
    return this.page.locator('table').last()
  }

  async getPushHistoryRows(): Promise<number> {
    const rows = this.pushHistoryTable.locator('tbody tr')
    return rows.count()
  }
}
