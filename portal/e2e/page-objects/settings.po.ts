// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

import type { Page, Locator } from '@playwright/test'

/**
 * Settings page object.
 * Fields: MQTT broker URL, topic prefix, OTA broker, serial port/baud, HMAC key.
 */
export class SettingsPO {
  constructor(private page: Page) {}

  async navigateTo() {
    await this.page.goto('/settings')
    await this.page.waitForLoadState('networkidle')
  }

  get mqttBrokerInput(): Locator {
    return this.page.locator('#mqtt-broker')
  }

  get topicPrefixInput(): Locator {
    return this.page.locator('#mqtt-topic-prefix')
  }

  get otaBrokerInput(): Locator {
    return this.page.locator('#ota-broker')
  }

  get saveButton(): Locator {
    return this.page.getByRole('button', { name: 'Save Settings' })
  }

  async setMqttBroker(url: string) {
    await this.mqttBrokerInput.fill(url)
  }

  async setOtaBroker(url: string) {
    await this.otaBrokerInput.fill(url)
  }

  async save() {
    await Promise.all([
      this.page.waitForResponse((r) => r.url().includes('/api/settings') && r.request().method() === 'PUT'),
      this.saveButton.click(),
    ])
  }

  async configureForE2e(brokerUrl: string) {
    await this.navigateTo()
    await this.setMqttBroker(brokerUrl)
    await this.setOtaBroker(brokerUrl)
    await this.save()
  }
}
