// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Reads ST*.json config files from the system test directory
 * and provides them as typed objects for the config-mapper.
 */

import fs from 'fs'
import path from 'path'
import type { ConfigDocument } from './api-client'

const DEFAULT_ST_DIR = path.resolve(__dirname, '../../../firmware/tests/system/configs')

export interface STConfig {
  /** e.g. "ST001" */
  id: string
  /** e.g. "passthrough" */
  label: string
  /** Full filename, e.g. "ST001_passthrough.json" */
  filename: string
  /** Parsed config document */
  config: ConfigDocument
}

/**
 * Load a single ST config by number (e.g. 1 → ST001_*.json).
 */
export function loadSTConfig(stNumber: number): STConfig {
  const stDir = process.env.ST_CONFIGS_DIR
    ? path.resolve(process.env.ST_CONFIGS_DIR)
    : DEFAULT_ST_DIR

  const prefix = `ST${String(stNumber).padStart(3, '0')}`
  const files = fs.readdirSync(stDir).filter((f) => f.startsWith(prefix) && f.endsWith('.json'))

  if (files.length === 0) {
    throw new Error(`No config file found for ${prefix} in ${stDir}`)
  }

  const filename = files[0]
  const filePath = path.join(stDir, filename)
  const raw = fs.readFileSync(filePath, 'utf-8')
  const config = JSON.parse(raw) as ConfigDocument

  // Extract label from filename: ST001_passthrough.json → "passthrough"
  const label = filename
    .replace(/^ST\d+_/, '')
    .replace(/\.json$/, '')

  return {
    id: prefix,
    label,
    filename,
    config,
  }
}

/**
 * Load all ST configs in the directory.
 */
export function loadAllSTConfigs(): STConfig[] {
  const stDir = process.env.ST_CONFIGS_DIR
    ? path.resolve(process.env.ST_CONFIGS_DIR)
    : DEFAULT_ST_DIR

  const files = fs.readdirSync(stDir)
    .filter((f) => /^ST\d{3}/.test(f) && f.endsWith('.json'))
    .sort()

  return files.map((filename) => {
    const filePath = path.join(stDir, filename)
    const raw = fs.readFileSync(filePath, 'utf-8')
    const config = JSON.parse(raw) as ConfigDocument
    const match = filename.match(/^(ST\d{3})_(.+)\.json$/)

    return {
      id: match?.[1] ?? filename,
      label: match?.[2] ?? filename,
      filename,
      config,
    }
  })
}

/**
 * Read the HMAC key file and return as hex string.
 */
export function readHmacKey(): string {
  const keyPath = process.env.HMAC_KEY_FILE
    ? path.resolve(process.env.HMAC_KEY_FILE)
    : path.resolve(__dirname, '../../../firmware/tests/system/.config_hmac_key')
  return fs.readFileSync(keyPath, 'utf-8').replace(/\s+/g, '').toLowerCase()
}

/**
 * Read the PSK key file and return as hex string.
 */
export function readPskKey(): string {
  const keyPath = process.env.PSK_KEY_FILE
    ? path.resolve(process.env.PSK_KEY_FILE)
    : path.resolve(__dirname, '../../../firmware/tests/system/.psk_key')
  return fs.readFileSync(keyPath, 'utf-8').replace(/\s+/g, '').toLowerCase()
}

/**
 * Read the WiFi provisioning HMAC key (ATECC slot 15) and return as hex string.
 */
export function readWifiProvKey(): string {
  const keyPath = process.env.WIFI_PROV_KEY_FILE
    ? path.resolve(process.env.WIFI_PROV_KEY_FILE)
    : path.resolve(__dirname, '../../../firmware/tests/system/.wifi_prov_key')
  return fs.readFileSync(keyPath, 'utf-8').replace(/\s+/g, '').toLowerCase()
}

/**
 * Check if the WiFi provisioning key file exists.
 */
export function hasWifiProvKey(): boolean {
  const keyPath = process.env.WIFI_PROV_KEY_FILE
    ? path.resolve(process.env.WIFI_PROV_KEY_FILE)
    : path.resolve(__dirname, '../../../firmware/tests/system/.wifi_prov_key')
  return fs.existsSync(keyPath)
}
