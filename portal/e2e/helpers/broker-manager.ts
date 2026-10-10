// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Start/stop a local Mosquitto broker for E2E tests.
 * Parallels common.sh's start_mqtt_broker / stop_mqtt_broker.
 */

import { execSync, spawn, type ChildProcess } from 'child_process'
import fs from 'fs'
import os from 'os'
import path from 'path'

let brokerProcess: ChildProcess | null = null
let configFile: string | null = null

/**
 * Start Mosquitto on the given port.
 * Returns once the broker is listening.
 */
export async function startBroker(port: number = 1883): Promise<void> {
  if (brokerProcess) {
    console.log('[broker-manager] Broker already running')
    return
  }

  // Check if something is already listening on the port
  try {
    execSync(`ss -tlnp | grep :${port}`, { stdio: 'pipe' })
    console.log(`[broker-manager] Port ${port} already in use — assuming broker is running`)
    return
  } catch {
    // Port is free — proceed to start
  }

  // Create minimal config file
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'e2e-mosquitto-'))
  configFile = path.join(tmpDir, 'mosquitto.conf')
  fs.writeFileSync(configFile, [
    `listener ${port} 0.0.0.0`,
    'allow_anonymous true',
    `log_dest file ${path.join(tmpDir, 'mosquitto.log')}`,
    'log_type all',
    '',
  ].join('\n'))

  brokerProcess = spawn('mosquitto', ['-c', configFile], {
    stdio: 'pipe',
    detached: false,
  })

  brokerProcess.on('error', (err) => {
    console.error('[broker-manager] Failed to start mosquitto:', err.message)
    brokerProcess = null
  })

  brokerProcess.on('exit', (code) => {
    if (code !== null && code !== 0) {
      console.error(`[broker-manager] Mosquitto exited with code ${code}`)
    }
    brokerProcess = null
  })

  // Wait for broker to be ready
  await waitForPort(port, 10_000)
  console.log(`[broker-manager] Mosquitto started on port ${port}`)
}

/**
 * Stop the Mosquitto broker.
 */
export async function stopBroker(): Promise<void> {
  if (!brokerProcess) return

  return new Promise<void>((resolve) => {
    brokerProcess!.on('exit', () => {
      brokerProcess = null
      // Clean up config file
      if (configFile) {
        const tmpDir = path.dirname(configFile)
        try {
          fs.rmSync(tmpDir, { recursive: true, force: true })
        } catch { /* ignore */ }
        configFile = null
      }
      resolve()
    })

    brokerProcess!.kill('SIGTERM')

    // Force kill after 5s
    setTimeout(() => {
      if (brokerProcess) {
        brokerProcess.kill('SIGKILL')
      }
    }, 5_000)
  })
}

/**
 * Wait for a TCP port to become available.
 */
async function waitForPort(port: number, timeoutMs: number): Promise<void> {
  const { createConnection } = await import('net')
  const start = Date.now()

  while (Date.now() - start < timeoutMs) {
    const connected = await new Promise<boolean>((resolve) => {
      const socket = createConnection({ port, host: '127.0.0.1' })
      socket.on('connect', () => {
        socket.destroy()
        resolve(true)
      })
      socket.on('error', () => {
        socket.destroy()
        resolve(false)
      })
    })
    if (connected) return
    await new Promise((r) => setTimeout(r, 200))
  }

  throw new Error(`Port ${port} not available after ${timeoutMs}ms`)
}
