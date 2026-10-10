// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

import type { ConfigDocument, Pipeline, DeviceEntry, PipelineMapping, AuthProfile } from './types'

// Firmware limits
export const LIMITS = {
  MAX_PIPELINES: 8,
  MAX_STAGES_PER_PIPELINE: 8,
  MAX_EGRESS_PER_PIPELINE: 4,
  MAX_DEVICES: 32,
  MAX_PIPELINE_ID_LEN: 32,
  MAX_DEVICE_ID_LEN: 32,
  ID_PATTERN: /^[a-zA-Z0-9_-]+$/,
}

/**
 * Validate a pipeline ID string.
 * Returns an error message string if invalid, or null if valid.
 */
export function validatePipelineId(id: string): string | null {
  if (!id || id.trim().length === 0) {
    return 'Pipeline ID is required.'
  }
  if (id.length > LIMITS.MAX_PIPELINE_ID_LEN) {
    return `Pipeline ID must be ${LIMITS.MAX_PIPELINE_ID_LEN} characters or fewer.`
  }
  if (!LIMITS.ID_PATTERN.test(id)) {
    return 'Pipeline ID may only contain letters, digits, underscores, and hyphens.'
  }
  return null
}

/**
 * Validate a device ID string.
 * Returns an error message string if invalid, or null if valid.
 */
export function validateDeviceId(id: string): string | null {
  if (!id || id.trim().length === 0) {
    return 'Device ID is required.'
  }
  if (id.length > LIMITS.MAX_DEVICE_ID_LEN) {
    return `Device ID must be ${LIMITS.MAX_DEVICE_ID_LEN} characters or fewer.`
  }
  if (!LIMITS.ID_PATTERN.test(id)) {
    return 'Device ID may only contain letters, digits, underscores, and hyphens.'
  }
  return null
}

/**
 * Validate a single pipeline's structure and limits.
 */
function validatePipeline(pipeline: Pipeline, index: number): string[] {
  const errors: string[] = []
  const prefix = `Pipeline[${index}] "${pipeline.id}"`

  const idErr = validatePipelineId(pipeline.id)
  if (idErr) errors.push(`${prefix}: ${idErr}`)

  if (pipeline.stages && pipeline.stages.length > LIMITS.MAX_STAGES_PER_PIPELINE) {
    errors.push(
      `${prefix}: has ${pipeline.stages.length} stages but firmware limit is ${LIMITS.MAX_STAGES_PER_PIPELINE}.`
    )
  }

  if (pipeline.egress && pipeline.egress.length > LIMITS.MAX_EGRESS_PER_PIPELINE) {
    errors.push(
      `${prefix}: has ${pipeline.egress.length} egress modules but firmware limit is ${LIMITS.MAX_EGRESS_PER_PIPELINE}.`
    )
  }

  // Validate stage types
  if (pipeline.stages) {
    pipeline.stages.forEach((stage, si) => {
      if (!stage.type) {
        errors.push(`${prefix} stage[${si}]: missing 'type' field.`)
      } else if (stage.type !== 'filter' && stage.type !== 'transform') {
        errors.push(`${prefix} stage[${si}]: type must be 'filter' or 'transform'.`)
      }
      if (!stage.name) {
        errors.push(`${prefix} stage[${si}]: missing 'name' field.`)
      }
    })
  }

  return errors
}

/**
 * Validate a single device entry.
 */
function validateDevice(device: DeviceEntry, index: number): string[] {
  const errors: string[] = []
  const prefix = `Device[${index}] "${device.id}"`

  const idErr = validateDeviceId(device.id)
  if (idErr) errors.push(`${prefix}: ${idErr}`)

  // Per-device stages
  if (device.stages && device.stages.length > LIMITS.MAX_STAGES_PER_PIPELINE) {
    errors.push(
      `${prefix}: has ${device.stages.length} device-level stages but firmware limit is ${LIMITS.MAX_STAGES_PER_PIPELINE}.`
    )
  }

  return errors
}

// Auth methods supported by each ingress protocol
export const METHODS_BY_PROTOCOL: Record<string, Set<string>> = {
  mqtt_listen:  new Set(['none', 'userpass', 'psk', 'token']),
  mqtt_sub:     new Set(['none', 'userpass', 'psk', 'token']),
  http_listen:  new Set(['none', 'userpass', 'psk', 'token']),
  https_listen: new Set(['none', 'userpass', 'psk', 'token', 'cert']),
  http_pull:    new Set(['none', 'userpass', 'psk', 'token']),
  https_pull:   new Set(['none', 'userpass', 'psk', 'token']),
  tcp_listen:   new Set(['none', 'psk', 'token']),
  mtconnect:    new Set(['none', 'userpass', 'token']),
}

/**
 * Validate pipeline mappings for a named configuration.
 * Checks pool existence, duplicates, firmware limits, and auth-protocol compatibility.
 * Returns an array of error strings. Empty array means valid.
 */
export function validateMappings(
  mappings: PipelineMapping[],
  knownPipelineIds: Set<string>,
  knownDeviceIds: Set<string>,
  knownAuthProfileIds: Set<string>,
  pipelineMap?: Map<string, Pipeline>,
  authProfileMap?: Map<string, AuthProfile>,
): string[] {
  const errors: string[] = []

  if (mappings.length > LIMITS.MAX_PIPELINES) {
    errors.push(
      `Too many pipelines (${mappings.length}) — firmware limit is ${LIMITS.MAX_PIPELINES}.`
    )
  }

  const seenPipelines = new Set<string>()
  const allDeviceIds = new Set<string>()

  for (const mapping of mappings) {
    if (!mapping.pipeline_id) {
      errors.push('A pipeline mapping is missing a pipeline ID.')
      continue
    }
    if (seenPipelines.has(mapping.pipeline_id)) {
      errors.push(`Duplicate pipeline in mappings: "${mapping.pipeline_id}".`)
    }
    seenPipelines.add(mapping.pipeline_id)

    if (!knownPipelineIds.has(mapping.pipeline_id)) {
      errors.push(`Pipeline "${mapping.pipeline_id}" not found in pool.`)
    }

    // Resolve ingress type for protocol-auth compatibility checks
    const pipeline = pipelineMap?.get(mapping.pipeline_id)
    const ingressType = pipeline?.ingress?.type ?? ''
    const allowedMethods = METHODS_BY_PROTOCOL[ingressType]

    const seenDevices = new Set<string>()
    for (const dm of mapping.devices) {
      if (!dm.device_id) {
        errors.push(`Pipeline "${mapping.pipeline_id}": a device mapping is missing a device ID.`)
        continue
      }
      if (seenDevices.has(dm.device_id)) {
        errors.push(
          `Pipeline "${mapping.pipeline_id}": duplicate device "${dm.device_id}".`
        )
      }
      seenDevices.add(dm.device_id)
      allDeviceIds.add(dm.device_id)

      if (!knownDeviceIds.has(dm.device_id)) {
        errors.push(
          `Pipeline "${mapping.pipeline_id}": device "${dm.device_id}" not found in pool.`
        )
      }
      if (dm.auth_profile_id && !knownAuthProfileIds.has(dm.auth_profile_id)) {
        errors.push(
          `Pipeline "${mapping.pipeline_id}", device "${dm.device_id}": auth profile "${dm.auth_profile_id}" not found.`
        )
      }

      // Auth profile / ingress protocol compatibility
      if (dm.auth_profile_id && allowedMethods && authProfileMap) {
        const profile = authProfileMap.get(dm.auth_profile_id)
        if (profile && !allowedMethods.has(profile.method)) {
          errors.push(
            `Pipeline "${mapping.pipeline_id}", device "${dm.device_id}": ` +
            `auth profile "${dm.auth_profile_id}" uses method "${profile.method}" ` +
            `which is not supported by ${ingressType} ` +
            `(supported: ${[...allowedMethods].join(', ')}).`
          )
        }
      }
    }
  }

  if (allDeviceIds.size > LIMITS.MAX_DEVICES) {
    errors.push(
      `Too many unique devices (${allDeviceIds.size}) — firmware limit is ${LIMITS.MAX_DEVICES}.`
    )
  }

  return errors
}

/**
 * Validate an entire ConfigDocument, returning an array of error strings.
 * Empty array means the config is valid.
 */
export function validateConfigDocument(config: ConfigDocument): string[] {
  const errors: string[] = []

  if (!config) {
    return ['Config document is empty or null.']
  }

  // Top-level array checks
  if (!Array.isArray(config.pipelines)) {
    errors.push("'pipelines' must be an array.")
  } else {
    if (config.pipelines.length > LIMITS.MAX_PIPELINES) {
      errors.push(
        `Config has ${config.pipelines.length} pipelines but firmware limit is ${LIMITS.MAX_PIPELINES}.`
      )
    }

    // Check for duplicate pipeline IDs
    const pipelineIds = config.pipelines.map((p) => p.id)
    const duplicatePipelineIds = pipelineIds.filter(
      (id, idx) => pipelineIds.indexOf(id) !== idx
    )
    if (duplicatePipelineIds.length > 0) {
      errors.push(`Duplicate pipeline IDs: ${[...new Set(duplicatePipelineIds)].join(', ')}.`)
    }

    config.pipelines.forEach((pipeline, i) => {
      errors.push(...validatePipeline(pipeline, i))
    })
  }

  if (!Array.isArray(config.devices)) {
    errors.push("'devices' must be an array.")
  } else {
    if (config.devices.length > LIMITS.MAX_DEVICES) {
      errors.push(
        `Config has ${config.devices.length} devices but firmware limit is ${LIMITS.MAX_DEVICES}.`
      )
    }

    // Check for duplicate device IDs
    const deviceIds = config.devices.map((d) => d.id)
    const duplicateDeviceIds = deviceIds.filter(
      (id, idx) => deviceIds.indexOf(id) !== idx
    )
    if (duplicateDeviceIds.length > 0) {
      errors.push(`Duplicate device IDs: ${[...new Set(duplicateDeviceIds)].join(', ')}.`)
    }

    config.devices.forEach((device, i) => {
      errors.push(...validateDevice(device, i))
    })
  }

  return errors
}
