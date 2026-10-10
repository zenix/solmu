// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

import type { Page } from '@playwright/test'

/**
 * Sidebar navigation page object.
 * Nav items: Dashboard, Configurations, Pipelines, Sensors,
 * Auth Profiles, Gateways, Deploy, Models, Crypto Tools, Settings
 *
 * VPN Profiles moved into Settings page (tab=vpn).
 */
export class SidebarPO {
  constructor(private page: Page) {}

  private navLink(label: string) {
    return this.page.locator('aside nav').getByRole('link', { name: label, exact: true })
  }

  async navigateTo(label: string) {
    await this.navLink(label).click()
  }

  async goToDashboard() { await this.navigateTo('Dashboard') }
  async goToConfigurations() { await this.navigateTo('Configurations') }
  async goToPipelines() { await this.navigateTo('Pipelines') }
  async goToModels() { await this.navigateTo('Models') }
  async goToSensors() { await this.navigateTo('Sensors') }
  async goToDevices() { await this.navigateTo('Sensors') }
  async goToAuthProfiles() { await this.navigateTo('Auth Profiles') }
  async goToAuthentication() { await this.navigateTo('Auth Profiles') }
  async goToGateways() { await this.navigateTo('Gateways') }
  async goToEdgeDevices() { await this.navigateTo('Gateways') }
  async goToDeploy() { await this.navigateTo('Deploy') }
  async goToCryptoTools() { await this.navigateTo('Crypto Tools') }
  async goToTools() { await this.navigateTo('Crypto Tools') }
  async goToSettings() { await this.navigateTo('Settings') }

  /** Navigate to VPN settings (Settings page, VPN tab) */
  async goToVpnProfiles() {
    await this.navigateTo('Settings')
    await this.page.waitForURL('**/settings**')
    // Click the VPN tab
    await this.page.getByRole('tab', { name: 'VPN Profiles' }).click()
  }
}
