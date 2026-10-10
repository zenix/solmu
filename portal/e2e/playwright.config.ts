// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

import { defineConfig } from '@playwright/test'
import path from 'path'

const FRONTEND_URL = process.env.FRONTEND_URL ?? 'http://localhost:3000'

export default defineConfig({
  testDir: './tests',
  fullyParallel: false,
  forbidOnly: !!process.env.CI,
  retries: process.env.CI ? 1 : 0,
  workers: 1, // single device — sequential execution mandatory
  reporter: [
    ['html', { open: 'never' }],
    ['json', { outputFile: 'test-results/results.json' }],
    ['list'],
  ],
  timeout: 120_000, // 2 min per test — device operations are slow
  expect: {
    timeout: 10_000,
  },
  use: {
    baseURL: FRONTEND_URL,
    // WebCrypto (crypto.subtle, used by the Crypto Tools page) only exists in
    // secure contexts. When the UI is reached over plain HTTP on a non-localhost
    // name (e.g. http://frontend:3000 inside Docker), treat it as secure.
    launchOptions: /^http:\/\/(localhost|127\.0\.0\.1)(:|\/|$)/.test(FRONTEND_URL)
      ? {}
      : { args: [`--unsafely-treat-insecure-origin-as-secure=${new URL(FRONTEND_URL).origin}`] },
    trace: 'retain-on-failure',
    screenshot: 'only-on-failure',
    video: 'retain-on-failure',
  },
  globalSetup: path.resolve(__dirname, 'global-setup.ts'),
  globalTeardown: path.resolve(__dirname, 'global-teardown.ts'),
  projects: [
    {
      name: 'smoke',
      testDir: './tests/smoke',
      timeout: 30_000,
    },
    {
      name: 'tier1-full-ui',
      testDir: './tests/tier1-full-ui',
      dependencies: ['smoke'],
    },
    {
      name: 'tier2-api-push',
      testDir: './tests/tier2-api-push',
      dependencies: ['smoke'],
    },
  ],
})
