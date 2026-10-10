// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Playwright global teardown — runs once after all tests.
 *
 * 1. Stop Mosquitto
 * 2. Clean up test data
 */

import { stopBroker } from './helpers/broker-manager'
import { cleanupE2eEntities } from './helpers/cleanup'

async function globalTeardown() {
  console.log('\n[global-teardown] Starting teardown...\n')

  // 1. Clean up e2e entities
  console.log('[global-teardown] Cleaning up e2e entities...')
  const cleaned = await cleanupE2eEntities()
  const total = Object.values(cleaned).reduce((a, b) => a + b, 0)
  if (total > 0) {
    console.log(`[global-teardown] Cleaned up ${total} entities:`, cleaned)
  }

  // 2. Stop Mosquitto
  console.log('[global-teardown] Stopping Mosquitto...')
  await stopBroker()

  console.log('\n[global-teardown] Teardown complete\n')
}

export default globalTeardown
