// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Cleanup helper — deletes all e2e_ prefixed entities via API.
 */

import { ApiClient } from '../fixtures/api-client'

/**
 * Delete all entities with e2e_ prefix. Safe to call multiple times.
 */
export async function cleanupE2eEntities(
  api?: ApiClient,
): Promise<Record<string, number>> {
  const client = api ?? new ApiClient()
  try {
    return await client.cleanupAll()
  } catch (err) {
    console.warn('[cleanup] Failed to clean up e2e entities:', err)
    return { configs: 0, pipelines: 0, devices: 0, authProfiles: 0, vpnProfiles: 0, edgeDevices: 0, models: 0 }
  }
}
