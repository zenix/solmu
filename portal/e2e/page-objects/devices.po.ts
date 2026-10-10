// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

import type { Page, Locator } from '@playwright/test'

/**
 * Sensors (formerly Devices) list + create page objects.
 */
export class DevicesListPO {
  constructor(private page: Page) {}

  async navigateTo() {
    await this.page.goto('/devices')
    await this.page.waitForLoadState('networkidle')
  }

  get addDeviceButton(): Locator {
    return this.page.getByRole('button', { name: 'Add Sensor' })
  }

  async clickAddDevice() {
    await this.addDeviceButton.click()
    await this.page.waitForURL('**/devices/new')
  }

  deviceRow(deviceId: string): Locator {
    return this.page.locator('tr', { hasText: deviceId })
  }
}

export class NewDevicePO {
  constructor(private page: Page) {}

  async navigateTo() {
    await this.page.goto('/devices/new')
    await this.page.waitForLoadState('networkidle')
  }

  get deviceIdInput(): Locator {
    return this.page.locator('#device-id')
  }

  get labelInput(): Locator {
    return this.page.locator('#device-label')
  }

  get createButton(): Locator {
    return this.page.getByRole('button', { name: /Add Sensor|Create Sensor/i })
  }

  async fillAndCreate(id: string, label?: string) {
    await this.deviceIdInput.fill(id)
    if (label) {
      await this.labelInput.fill(label)
    }
    await this.createButton.click()
    await this.page.waitForURL(`**/devices/${encodeURIComponent(id)}`)
  }
}
