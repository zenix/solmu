// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

import type { Page, Locator } from '@playwright/test'

/**
 * Pipeline list, create, and editor page objects.
 */
export class PipelinesListPO {
  constructor(private page: Page) {}

  async navigateTo() {
    await this.page.goto('/pipelines')
    await this.page.waitForLoadState('networkidle')
  }

  get newPipelineButton(): Locator {
    return this.page.getByRole('button', { name: 'New Pipeline' })
  }

  async clickNewPipeline() {
    await this.newPipelineButton.click()
    await this.page.waitForURL('**/pipelines/new')
  }

  /** Get pipeline row by ID. */
  pipelineRow(pipelineId: string): Locator {
    return this.page.locator('tr', { hasText: pipelineId })
  }

  async deletePipeline(pipelineId: string) {
    const row = this.pipelineRow(pipelineId)
    await row.locator('button').filter({ hasText: /delete/i }).or(
      row.locator('button[class*="destructive"]')
    ).first().click()
    // Confirm deletion dialog
    await this.page.getByRole('button', { name: 'Delete' }).click()
  }
}

export class NewPipelinePO {
  constructor(private page: Page) {}

  async navigateTo() {
    await this.page.goto('/pipelines/new')
    await this.page.waitForLoadState('networkidle')
  }

  get pipelineIdInput(): Locator {
    return this.page.locator('#pipeline-id')
  }

  get execModeSelect(): Locator {
    return this.page.locator('#exec-mode')
  }

  get createButton(): Locator {
    return this.page.getByRole('button', { name: 'Create Pipeline' })
  }

  async fillAndCreate(id: string, execMode: 'dedicated' | 'shared' = 'dedicated') {
    await this.pipelineIdInput.fill(id)
    // Click the exec mode trigger to open dropdown
    await this.page.locator('#exec-mode').click()
    const optionText = execMode === 'dedicated'
      ? 'Dedicated'
      : 'Shared'
    await this.page.getByRole('option', { name: new RegExp(optionText, 'i') }).click()
    await this.createButton.click()
    // Wait for navigation to pipeline editor
    await this.page.waitForURL(`**/pipelines/${encodeURIComponent(id)}`)
  }
}

export class PipelineEditorPO {
  constructor(private page: Page) {}

  async navigateTo(pipelineId: string) {
    await this.page.goto(`/pipelines/${encodeURIComponent(pipelineId)}`)
    await this.page.waitForLoadState('networkidle')
  }

  get saveButton(): Locator {
    return this.page.getByRole('button', { name: 'Save Changes' })
  }

  async save() {
    await this.saveButton.click()
    // Wait for save toast
    await this.page.waitForTimeout(500)
  }

  // ── Ingress ─────────────────────────────────────────────────────────

  /** Click the ingress block to open the side panel, or the "+ Set ingress" button. */
  async openIngressPanel() {
    const setIngress = this.page.getByRole('button', { name: /Set ingress/i })
    if (await setIngress.isVisible()) {
      await setIngress.click()
    } else {
      // Click on the ingress block
      await this.page.locator('text=Ingress').first().click()
    }
  }

  /** Select ingress type from the side panel dropdown. */
  async selectIngressType(type: string) {
    const panel = this.page.locator('[class*="h-72"], [class*="side-panel"]').last()
    await panel.getByRole('combobox').first().click()
    await this.page.getByRole('option', { name: new RegExp(type.replace('_', ' '), 'i') }).click()
  }

  /** Fill an ingress config field in the side panel. Use exact label text (e.g., "Broker"). */
  async fillIngressField(label: string, value: string) {
    const panel = this.page.locator('[class*="h-72"], [class*="overflow-y-auto"]').last()
    await panel.getByLabel(label, { exact: false }).first().fill(value)
  }

  // ── Stages ──────────────────────────────────────────────────────────

  /** Click "+" button to add a stage (opens the AddStageMenu modal). */
  async openAddStageMenu(index: number = -1) {
    const buttons = this.page.getByRole('button', { name: 'Add stage' })
    if (index < 0) {
      await buttons.last().click()
    } else {
      await buttons.nth(index).click()
    }
  }

  /** Select a stage from the AddStageMenu modal. Use display name (e.g., "Range Check"). */
  async selectStage(tab: 'Filters' | 'Transforms', displayName: string) {
    // Click the tab
    await this.page.getByRole('button', { name: tab }).click()
    // Click the stage card by its display name
    await this.page.getByText(displayName, { exact: true }).click()
  }

  /** Fill a stage config field in the side panel. Use exact label text (e.g., "Field"). */
  async fillStageField(label: string, value: string) {
    const panel = this.page.locator('[class*="h-72"], [class*="overflow-y-auto"]').last()
    await panel.getByLabel(label, { exact: false }).first().fill(value)
  }

  // ── Egress ──────────────────────────────────────────────────────────

  /** Click "Add Egress" button. */
  async addEgress() {
    await this.page.getByRole('button', { name: /Add Egress/i }).click()
  }

  /** Select egress type in the side panel. */
  async selectEgressType(type: string) {
    const panel = this.page.locator('[class*="h-72"], [class*="overflow-y-auto"]').last()
    await panel.getByRole('combobox').first().click()
    await this.page.getByRole('option', { name: new RegExp(type.replace('_', ' '), 'i') }).click()
  }

  /** Fill an egress config field in the side panel. Use exact label text (e.g., "Broker"). */
  async fillEgressField(label: string, value: string) {
    const panel = this.page.locator('[class*="h-72"], [class*="overflow-y-auto"]').last()
    await panel.getByLabel(label, { exact: false }).first().fill(value)
  }
}
