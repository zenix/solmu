// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

import type { Page, Locator } from '@playwright/test'

/**
 * Authentication profiles list + create page objects.
 */
export class AuthProfilesListPO {
  constructor(private page: Page) {}

  async navigateTo() {
    await this.page.goto('/authentication')
    await this.page.waitForLoadState('networkidle')
  }

  get newProfileButton(): Locator {
    return this.page.getByRole('button', { name: 'New Profile' })
  }

  async clickNewProfile() {
    await this.newProfileButton.click()
    await this.page.waitForURL('**/authentication/new')
  }

  profileRow(profileId: string): Locator {
    return this.page.locator('tr', { hasText: profileId })
  }
}

export class NewAuthProfilePO {
  constructor(private page: Page) {}

  async navigateTo() {
    await this.page.goto('/authentication/new')
    await this.page.waitForLoadState('networkidle')
  }

  get profileIdInput(): Locator {
    return this.page.locator('#ap-id')
  }

  get nameInput(): Locator {
    return this.page.locator('#ap-name')
  }

  get createButton(): Locator {
    return this.page.getByRole('button', { name: /Create Profile|Create/i })
  }

  /** Select auth method from the dropdown. */
  async selectMethod(method: string) {
    // The auth method selector is a Radix Select — find the combobox near the label
    const trigger = this.page.getByLabel(/method/i).or(
      this.page.locator('label', { hasText: /method/i }).locator('..').locator('button[role="combobox"]')
    ).first()
    await trigger.click()
    await this.page.getByRole('option', { name: new RegExp(method, 'i') }).click()
  }

  async fillTokenField(token: string) {
    await this.page.locator('#ap-token').fill(token)
  }

  async fillPskField(pskHex: string) {
    await this.page.locator('#ap-psk-hex, #ap-psk').first().fill(pskHex)
  }

  async fillUserPassFields(username: string, password: string) {
    await this.page.locator('#ap-user').fill(username)
    await this.page.locator('#ap-pass').fill(password)
  }
}
