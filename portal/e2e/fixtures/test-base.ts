// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Extended Playwright test fixture with api + mqtt helpers.
 * Import { test, expect } from this file instead of @playwright/test.
 */

import { test as base, expect } from '@playwright/test'
import { ApiClient } from './api-client'
import { MqttHelper } from './mqtt-helper'

export type TestFixtures = {
  /** REST API client for seeding / querying backend state. */
  api: ApiClient
  /** MQTT helper for subscribing, publishing, and verifying messages. */
  mqtt: MqttHelper
}

export const test = base.extend<TestFixtures>({
  // Capture browser console logs and attach them on failure
  page: async ({ page }, use, testInfo) => {
    const logs: string[] = []
    page.on('console', (msg) => {
      logs.push(`[${msg.type()}] ${msg.text()}`)
    })
    page.on('pageerror', (err) => {
      logs.push(`[pageerror] ${err.message}`)
    })

    await use(page)

    if (testInfo.status !== testInfo.expectedStatus && logs.length > 0) {
      await testInfo.attach('browser-console-logs', {
        body: logs.join('\n'),
        contentType: 'text/plain',
      })
    }
  },

  api: async ({}, use) => {
    const api = new ApiClient()
    await use(api)
  },

  mqtt: async ({}, use) => {
    const helper = new MqttHelper()
    await helper.connect()
    await use(helper)
    await helper.disconnect()
  },
})

export { expect }
