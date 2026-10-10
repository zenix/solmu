// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Maps ST*.json system test configs into config-UI API entities.
 *
 * Reads a ST config, rewrites broker URLs and IP addresses,
 * creates pipelines/devices/auth-profiles/configurations via API,
 * saves a version, and returns everything the test needs.
 */

import type {
  ApiClient,
  Pipeline,
  DeviceEntry,
  PipelineMapping,
  DeviceMapping,
  AuthProfile,
  ConfigDocument,
  NamedConfiguration,
  ConfigRecord,
} from '../fixtures/api-client'
import { loadSTConfig, readPskKey } from '../fixtures/st-config-loader'

const MQTT_HOST = process.env.MQTT_HOST ?? 'localhost'
const MQTT_PORT = process.env.MQTT_PORT ?? '1883'
const HOST_IP = process.env.HOST_IP ?? MQTT_HOST

/**
 * Strip `$encrypt:` prefix from credential values.
 * Firmware configs use `$encrypt:` to mark values for device-side encryption,
 * but config-UI manages encryption separately via credential_crypto.
 */
function stripEncryptPrefix(value: unknown): string | undefined {
  if (typeof value !== 'string') return undefined
  return value.startsWith('$encrypt:') ? value.slice('$encrypt:'.length) : value
}

/**
 * Sanitise a device ID from firmware config for use as an API entity ID.
 * Wildcards (`*`) become `wildcard`; other special chars are replaced.
 */
function sanitizeDeviceId(id: string): string {
  if (id === '*') return 'wildcard'
  return id.replace(/[^a-zA-Z0-9_-]/g, '_')
}

export interface SeededSTConfig {
  /** ST identifier, e.g. "ST001" */
  stId: string
  /** Named configuration id in the database */
  configId: number
  /** Configuration name, e.g. "E2E-ST001" */
  configName: string
  /** The named configuration object */
  namedConfig: NamedConfiguration
  /** The saved config version record */
  configRecord: ConfigRecord
  /** Created pipelines (e2e-prefixed IDs) */
  pipelines: Pipeline[]
  /** Created devices (if any) */
  devices: DeviceEntry[]
  /** Created auth profiles (if any) */
  authProfiles: AuthProfile[]
  /** Primary ingress topic (for MQTT-based tests) */
  ingressTopic: string | null
  /** Primary egress topic (for MQTT-based tests) */
  egressTopic: string | null
  /** Primary ingress port (for HTTP/TCP listener tests) */
  ingressPort: number | null
  /** Primary ingress URI path (for HTTP listener tests) */
  ingressUri: string | null
  /** Original ST config for reference */
  originalConfig: ConfigDocument
}

/**
 * Load a ST config, create all entities via API, and return test context.
 *
 * @param uniqueKey  Optional key to make entity IDs unique when multiple tests
 *                   reuse the same ST config (e.g. ST062 reuses ST022).
 *                   When provided, entity IDs use this key instead of the ST id.
 */
export async function loadAndSeedSTConfig(
  stNumber: number,
  api: ApiClient,
  uniqueKey?: string,
): Promise<SeededSTConfig> {
  const st = loadSTConfig(stNumber)
  const key = uniqueKey ?? st.id.toLowerCase()
  const config = rewriteConfig(st.config)

  // ID helpers: when uniqueKey is provided, use it as prefix for ALL entity IDs
  // to avoid collisions with entities from other tests using the same ST config.
  const devId = (origId: string) => uniqueKey ? `e2e_${key}_${origId}` : `e2e_${origId}`
  const pipeId = (origId: string) => uniqueKey ? `e2e_${key}_${origId}` : `e2e_${origId}`

  // 1. Create devices (if any)
  const devices: DeviceEntry[] = []
  const createdDeviceIds = new Set<string>()
  for (const dev of config.devices ?? []) {
    // Firmware configs may use tags as {key: value} objects; config-UI expects string[]
    let tags: string[] = []
    if (Array.isArray(dev.tags)) {
      tags = dev.tags
    } else if (dev.tags && typeof dev.tags === 'object') {
      tags = Object.entries(dev.tags).map(([k, v]) => `${k}:${v}`)
    }

    const device = await api.addDevice({
      ...dev,
      id: devId(dev.id),
      tags,
      ...(dev.hw_addr ? { hw_addr: dev.hw_addr } : {}),
    })
    devices.push(device)
    createdDeviceIds.add(devId(dev.id))
  }

  // Create placeholder devices for wildcard/auth-only device IDs not in the devices array
  for (const pipeline of config.pipelines) {
    const rawAuth = (pipeline.ingress?.config as Record<string, unknown>)?.auth
    let authDeviceIds: string[] = []
    if (Array.isArray(rawAuth)) {
      authDeviceIds = rawAuth.map((item: Record<string, unknown>) => String(item.device_id ?? '*'))
    } else if (rawAuth && typeof rawAuth === 'object') {
      authDeviceIds = Object.keys(rawAuth as Record<string, unknown>)
    }
    for (const did of authDeviceIds) {
      const resolvedId = devId(sanitizeDeviceId(did))
      if (!createdDeviceIds.has(resolvedId)) {
        const device = await api.addDevice({
          id: resolvedId,
          label: `E2E ${key} ${sanitizeDeviceId(did)}`,
        })
        devices.push(device)
        createdDeviceIds.add(resolvedId)
      }
    }
  }

  // 2. Extract and create auth profiles from ingress auth maps
  //    Firmware configs use two formats:
  //    - Object-style: { "sensor_b": { "method": "psk", "psk": "..." } }
  //    - Array-style:  [{ "device_id": "*", "method": "psk", "psk": "..." }]
  const authProfiles: AuthProfile[] = []
  const authProfileMap = new Map<string, string>() // original device_id → auth_profile_id

  for (const pipeline of config.pipelines) {
    const rawAuth = (pipeline.ingress?.config as Record<string, unknown>)?.auth

    // Normalise both formats into [{deviceId, ...entry}]
    let authEntries: { deviceId: string; entry: Record<string, unknown> }[] = []
    if (Array.isArray(rawAuth)) {
      authEntries = rawAuth.map((item: Record<string, unknown>) => ({
        deviceId: String(item.device_id ?? '*'),
        entry: item,
      }))
    } else if (rawAuth && typeof rawAuth === 'object') {
      authEntries = Object.entries(rawAuth as Record<string, Record<string, unknown>>).map(
        ([deviceId, entry]) => ({ deviceId, entry }),
      )
    }

    for (const { deviceId, entry } of authEntries) {
      const safeDeviceId = sanitizeDeviceId(deviceId)
      const profileId = `e2e_${key}_${safeDeviceId}`
      const method = (entry.method as string) ?? 'none'

      // Strip $encrypt: prefix — config-UI handles encryption separately
      const psk = stripEncryptPrefix(entry.psk)
      const pskHex = stripEncryptPrefix(entry.psk_hex)
      const token = stripEncryptPrefix(entry.token)
      const password = stripEncryptPrefix(entry.password)

      const profile = await api.createAuthProfile({
        id: profileId,
        name: `E2E ${key} ${safeDeviceId} auth`,
        method: method as AuthProfile['method'],
        ...(psk ? { psk } : {}),
        ...(pskHex ? { psk_hex: pskHex } : {}),
        ...(token ? { token } : {}),
        ...(entry.username ? { username: String(entry.username) } : {}),
        ...(password ? { password } : {}),
        ...(entry.atecc_slot != null ? { atecc_slot: Number(entry.atecc_slot) } : {}),
      })
      authProfiles.push(profile)
      authProfileMap.set(deviceId, profileId)
    }
  }

  // 3. Create pipelines (strip auth from ingress config — it's handled by auth profiles)
  const pipelines: Pipeline[] = []
  for (const srcPipeline of config.pipelines) {
    const pipelineId = pipeId(srcPipeline.id)
    const ingressConfig = { ...srcPipeline.ingress?.config } as Record<string, unknown>
    delete ingressConfig.auth // auth is managed via profiles in config-UI

    const pipeline = await api.addPipeline({
      id: pipelineId,
      exec: srcPipeline.exec,
      ingress: srcPipeline.ingress
        ? { type: srcPipeline.ingress.type, config: ingressConfig }
        : undefined,
      stages: (srcPipeline.stages ?? []).map((stage: any) => {
        // Rewrite device_ids references to match e2e-prefixed device IDs
        if (stage.config?.device_ids && Array.isArray(stage.config.device_ids)) {
          return {
            ...stage,
            config: {
              ...stage.config,
              device_ids: stage.config.device_ids.map((id: string) => devId(id)),
            },
          }
        }
        return stage
      }),
      egress: srcPipeline.egress ?? [],
    })
    pipelines.push(pipeline)
  }

  // 4. Build mappings
  const mappings: PipelineMapping[] = config.pipelines.map((srcPipeline) => {
    const pipelineId = pipeId(srcPipeline.id)
    const rawAuth = (srcPipeline.ingress?.config as Record<string, unknown>)?.auth

    const deviceMappings: DeviceMapping[] = []
    if (rawAuth) {
      // Extract device IDs from both auth formats
      const deviceIds: string[] = Array.isArray(rawAuth)
        ? rawAuth.map((item: Record<string, unknown>) => String(item.device_id ?? '*'))
        : Object.keys(rawAuth)
      for (const deviceId of deviceIds) {
        deviceMappings.push({
          device_id: devId(sanitizeDeviceId(deviceId)),
          auth_profile_id: authProfileMap.get(deviceId) ?? null,
        })
      }
    } else {
      // Map all devices without auth
      for (const dev of config.devices ?? []) {
        deviceMappings.push({
          device_id: devId(dev.id),
          auth_profile_id: null,
        })
      }
    }

    return { pipeline_id: pipelineId, devices: deviceMappings }
  })

  // 5. Create named configuration
  const configName = uniqueKey ? `E2E-${uniqueKey.toUpperCase()}` : `E2E-${st.id}`
  const namedConfig = await api.createConfiguration({
    name: configName,
    description: `Auto-seeded from ${st.filename}`,
    mappings,
  })

  // 6. Save a version
  const configRecord = await api.saveConfigurationVersion(
    namedConfig.id,
    mappings,
    `${key} initial`,
  )

  // 7. Extract topics/ports for test verification
  const firstPipeline = config.pipelines[0]
  const ingressConfig = firstPipeline?.ingress?.config as Record<string, unknown> | undefined
  const ingressTopic = extractMqttTopic(ingressConfig)
  const egressTopic = extractMqttTopic(firstPipeline?.egress?.[0]?.config)
  const ingressPort = (ingressConfig?.port as number) ?? null
  const ingressUri = (ingressConfig?.uri as string) ?? null

  return {
    stId: st.id,
    configId: namedConfig.id,
    configName,
    namedConfig,
    configRecord,
    pipelines,
    devices,
    authProfiles,
    ingressTopic,
    egressTopic,
    ingressPort,
    ingressUri,
    originalConfig: st.config,
  }
}

/**
 * Rewrite broker URLs and IP addresses for local testing.
 */
function rewriteConfig(config: ConfigDocument): ConfigDocument {
  const json = JSON.stringify(config)

  let rewritten = json
    // Rewrite MQTT broker URLs — use HOST_IP so the device can reach the broker
    .replace(/mqtt:\/\/broker\.emqx\.io:\d+/g, `mqtt://${HOST_IP}:${MQTT_PORT}`)
    .replace(/mqtt:\/\/localhost:\d+/g, `mqtt://${HOST_IP}:${MQTT_PORT}`)
    // Rewrite host IP addresses
    .replace(/10\.0\.0\.1/g, HOST_IP)
    // Strip $encrypt: prefix — config-UI manages encryption via credential_crypto
    .replace(/\$encrypt:/g, '')

  // Replace PSK placeholder
  if (rewritten.includes('__PSK_HEX__')) {
    try {
      const pskKey = readPskKey()
      rewritten = rewritten.replace(/__PSK_HEX__/g, pskKey)
    } catch {
      // PSK key file not found — leave placeholder
    }
  }

  // Replace InfluxDB token placeholder (used by ST082)
  if (rewritten.includes('__INFLUXDB_TOKEN__')) {
    const influxToken = process.env.E2E_INFLUXDB_TOKEN ?? 'e2e-test-token-12345'
    rewritten = rewritten.replace(/__INFLUXDB_TOKEN__/g, influxToken)
  }

  return JSON.parse(rewritten) as ConfigDocument
}

/**
 * Extract MQTT topic from a config block (ingress or egress).
 * Wildcards (+ and #) are resolved to concrete values so the topic
 * can be used for publishing in tests (MQTT forbids wildcards in
 * publish targets).
 */
function extractMqttTopic(config: Record<string, unknown> | undefined): string | null {
  if (!config) return null
  const topic = (config.topic as string) ?? null
  if (!topic) return null
  // Replace MQTT wildcards with concrete segments for publishing
  return topic.replace(/\+/g, 'pass').replace(/#/g, 'pass')
}
