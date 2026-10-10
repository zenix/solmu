// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

import type { Page, Locator } from '@playwright/test'

/**
 * VPN profiles page objects.
 * VPN profiles are now managed under Settings > VPN Profiles tab.
 */
export class VpnProfileListPO {
  constructor(private page: Page) {}

  async navigateTo() {
    await this.page.goto('/settings?tab=vpn')
    await this.page.waitForLoadState('networkidle')
  }

  get newProfileButton(): Locator {
    return this.page.getByRole('button', { name: 'New Profile' })
  }

  async clickNewProfile() {
    await this.newProfileButton.click()
    // Form now renders inline (no navigation)
    await this.page.getByLabel('Profile ID').waitFor()
  }

  profileRow(profileId: string): Locator {
    return this.page.locator('tr', { hasText: profileId })
  }

  deleteButton(profileId: string): Locator {
    return this.profileRow(profileId).getByRole('button', { name: /Delete/i })
  }

  editButton(profileId: string): Locator {
    return this.profileRow(profileId).getByRole('button', { name: /Edit/i })
  }
}

export class VpnProfileFormPO {
  constructor(private page: Page) {}

  async navigateToNew() {
    await this.page.goto('/settings?tab=vpn')
    await this.page.waitForLoadState('networkidle')
    await this.page.getByRole('button', { name: 'New Profile' }).click()
    await this.page.getByLabel('Profile ID').waitFor()
  }

  async navigateToEdit(profileId: string) {
    await this.page.goto('/settings?tab=vpn')
    await this.page.waitForLoadState('networkidle')
    // Click edit on the row matching the profile ID
    const row = this.page.locator('tr', { hasText: profileId })
    await row.getByRole('button', { name: /Edit/i }).click()
    await this.page.getByLabel('Profile ID').waitFor()
  }

  get idInput(): Locator { return this.page.locator('#vpn-id') }
  get nameInput(): Locator { return this.page.locator('#vpn-name') }
  get descriptionInput(): Locator { return this.page.locator('#vpn-desc') }
  get privateKeyInput(): Locator { return this.page.locator('#vpn-privkey') }
  get addressInput(): Locator { return this.page.locator('#vpn-address') }
  get netmaskInput(): Locator { return this.page.locator('#vpn-netmask') }
  get dnsInput(): Locator { return this.page.locator('#vpn-dns') }
  get listenPortInput(): Locator { return this.page.locator('#vpn-listen-port') }
  get peerPublicKeyInput(): Locator { return this.page.locator('#vpn-peer-pubkey') }
  get peerPresharedKeyInput(): Locator { return this.page.locator('#vpn-peer-psk') }
  get peerEndpointInput(): Locator { return this.page.locator('#vpn-peer-endpoint') }
  get peerAllowedIpsInput(): Locator { return this.page.locator('#vpn-peer-allowed-ips') }
  get peerKeepaliveInput(): Locator { return this.page.locator('#vpn-peer-keepalive') }
  get reconnectInput(): Locator { return this.page.locator('#vpn-reconnect') }
  get timeoutInput(): Locator { return this.page.locator('#vpn-timeout') }

  get submitButton(): Locator {
    return this.page.getByRole('button', { name: /Create Profile|Save Changes/i })
  }

  async fillRequiredFields(data: {
    id?: string
    name: string
    privateKey: string
    address: string
    peerPublicKey: string
    peerEndpoint: string
    peerAllowedIps: string
  }) {
    if (data.id) {
      await this.idInput.fill(data.id)
    }
    await this.nameInput.fill(data.name)
    await this.privateKeyInput.fill(data.privateKey)
    await this.addressInput.fill(data.address)
    await this.peerPublicKeyInput.fill(data.peerPublicKey)
    await this.peerEndpointInput.fill(data.peerEndpoint)
    await this.peerAllowedIpsInput.fill(data.peerAllowedIps)
  }

  async fillOptionalFields(data: {
    description?: string
    netmask?: string
    dns?: string
    peerPresharedKey?: string
    peerKeepalive?: string
    reconnect?: string
    timeout?: string
  }) {
    if (data.description) await this.descriptionInput.fill(data.description)
    if (data.netmask) await this.netmaskInput.fill(data.netmask)
    if (data.dns) await this.dnsInput.fill(data.dns)
    if (data.peerPresharedKey) await this.peerPresharedKeyInput.fill(data.peerPresharedKey)
    if (data.peerKeepalive) await this.peerKeepaliveInput.fill(data.peerKeepalive)
    if (data.reconnect) await this.reconnectInput.fill(data.reconnect)
    if (data.timeout) await this.timeoutInput.fill(data.timeout)
  }

  async clickSubmit() {
    await this.submitButton.click()
  }
}
