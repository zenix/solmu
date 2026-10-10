// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

import type { Page, Locator } from '@playwright/test'
import path from 'path'

/**
 * TFLite Models list + upload page objects.
 */
export class ModelsListPO {
  constructor(private page: Page) {}

  async navigateTo() {
    await this.page.goto('/models')
    await this.page.waitForLoadState('networkidle')
  }

  get uploadButton(): Locator {
    return this.page.getByRole('link', { name: 'Upload Model' })
  }

  async clickUploadModel() {
    await this.uploadButton.click()
    await this.page.waitForURL('**/models/new')
  }

  modelRow(filename: string): Locator {
    return this.page.locator('tr', { hasText: filename })
  }
}

export class UploadModelPO {
  constructor(private page: Page) {}

  async navigateTo() {
    await this.page.goto('/models/new')
    await this.page.waitForLoadState('networkidle')
  }

  get nameInput(): Locator {
    return this.page.locator('#model-name')
  }

  get partitionLabelInput(): Locator {
    return this.page.locator('#model-label')
  }

  get fileInput(): Locator {
    return this.page.locator('input[type="file"]')
  }

  get uploadButton(): Locator {
    return this.page.getByRole('button', { name: /Upload|Submit/i })
  }

  /** Upload a model file with display name via the UI. */
  async uploadModel(filePath: string, displayName: string) {
    await this.nameInput.fill(displayName)
    await this.fileInput.setInputFiles(filePath)
    await this.uploadButton.click()
    // Wait for redirect to model detail or list
    await this.page.waitForURL('**/models/**')
  }
}
