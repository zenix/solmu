// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

import type { Page, Locator } from '@playwright/test'

/**
 * Configurations list, create, and detail page objects.
 */
export class ConfigurationsListPO {
  constructor(private page: Page) {}

  async navigateTo() {
    await this.page.goto('/configurations')
    await this.page.waitForLoadState('networkidle')
  }

  get newConfigButton(): Locator {
    return this.page.getByRole('button', { name: 'New Configuration' })
  }

  async clickNewConfiguration() {
    await this.newConfigButton.click()
    await this.page.waitForURL('**/configurations/new')
  }

  configRow(name: string): Locator {
    return this.page.locator('tr', { hasText: name })
  }
}

export class NewConfigurationPO {
  constructor(private page: Page) {}

  async navigateTo() {
    await this.page.goto('/configurations/new')
    await this.page.waitForLoadState('networkidle')
  }

  get nameInput(): Locator {
    return this.page.locator('#cfg-name')
  }

  get descriptionInput(): Locator {
    return this.page.locator('#cfg-desc')
  }

  get createButton(): Locator {
    return this.page.getByRole('button', { name: 'Create Configuration' })
  }

  /**
   * Add a pipeline to the mappings via the dropdown.
   * The dropdown is a native <select> with "option" elements.
   */
  async addPipeline(pipelineId: string) {
    const dropdown = this.page.locator('select').filter({ hasText: '+ Add Pipeline' })
    await dropdown.selectOption(pipelineId)
  }

  /**
   * Add a device to a pipeline mapping.
   */
  async addDeviceToPipeline(pipelineId: string, deviceId: string) {
    const pipelineCard = this.page.locator('[class*="rounded-lg border"]', { hasText: pipelineId })
    const deviceDropdown = pipelineCard.locator('select').filter({ hasText: '+ Add Sensor' })
    await deviceDropdown.selectOption(deviceId)
  }

  /**
   * Set auth profile for a device in a pipeline.
   */
  async setAuthProfile(pipelineId: string, deviceId: string, profileName: string) {
    const pipelineCard = this.page.locator('[class*="rounded-lg border"]', { hasText: pipelineId })
    const deviceRow = pipelineCard.locator('div', { hasText: deviceId })
    const authSelect = deviceRow.locator('select').last()
    // Select the option whose label contains the profile name
    const options = await authSelect.locator('option').all()
    for (const opt of options) {
      const text = await opt.textContent() ?? ''
      if (text.toLowerCase().includes(profileName.toLowerCase())) {
        await authSelect.selectOption({ label: text.trim() })
        return
      }
    }
    throw new Error(`Auth profile "${profileName}" not found in select options`)

  }

  async fillName(name: string) {
    await this.nameInput.fill(name)
  }

  async fillDescription(description: string) {
    await this.descriptionInput.fill(description)
  }

  async selectVpnProfile(profileName: string) {
    const trigger = this.page.getByRole('combobox').filter({ hasText: /None|VPN/ })
    await trigger.click()
    await this.page.getByRole('option', { name: new RegExp(profileName, 'i') }).click()
  }

  async clickCreate() {
    await this.createButton.click()
    await this.page.waitForURL('**/configurations/*')
  }

  async fillAndCreate(name: string, description?: string) {
    await this.nameInput.fill(name)
    if (description) {
      await this.descriptionInput.fill(description)
    }
    await this.clickCreate()
  }
}

export class ConfigurationDetailPO {
  constructor(private page: Page) {}

  async navigateTo(id: number) {
    await this.page.goto(`/configurations/${id}`)
    await this.page.waitForLoadState('networkidle')
  }

  get saveMetadataButton(): Locator {
    return this.page.getByRole('button', { name: 'Save Metadata' })
  }

  get saveVersionButton(): Locator {
    return this.page.getByRole('button', { name: 'Save Version' })
  }

  get versionLabelInput(): Locator {
    return this.page.locator('#ver-label')
  }

  get versionDescInput(): Locator {
    return this.page.locator('#ver-desc')
  }

  get exportButton(): Locator {
    return this.page.getByRole('button', { name: 'Export JSON' })
  }

  get validateButton(): Locator {
    return this.page.getByRole('button', { name: 'Validate' })
  }

  get addPipelineButton(): Locator {
    return this.page.getByRole('button', { name: 'Add Pipeline' })
  }

  /** Save a new version with optional label. */
  async saveVersion(label?: string) {
    if (label) {
      await this.versionLabelInput.fill(label)
    }
    await this.clickSaveVersion()
  }

  async clickSaveVersion() {
    await this.saveVersionButton.click()
    await this.page.waitForTimeout(1_000)
  }

  /** Add a pipeline via the "Add Pipeline" dropdown button. */
  async addPipeline(pipelineId: string) {
    await this.addPipelineButton.click()
    // Click the pipeline in the dropdown
    await this.page.locator(`button:has-text("${pipelineId}")`).click()
  }

  /** Get current version number from the page. */
  async getCurrentVersion(): Promise<number | null> {
    const versionText = await this.page.locator('text=/v\\d+/').first().textContent()
    const match = versionText?.match(/v(\d+)/)
    return match ? parseInt(match[1], 10) : null
  }
}
