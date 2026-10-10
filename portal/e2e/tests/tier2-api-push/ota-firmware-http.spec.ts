// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API-Seeded Tests: Firmware OTA via HTTP Push (ST024, ST064)
 * @tags @ota @http-push
 *
 * Uses a local mock HTTP server to simulate the device OTA push server.
 * Does NOT require a physical device.
 */

import * as http from 'http'
import * as net from 'net'
import { test, expect } from '../../fixtures/test-base'
import { cleanupE2eEntities } from '../../helpers/cleanup'

// ── Mock device push server ──────────────────────────────────────────────────

interface MockServer {
  server: http.Server
  port: number
  requests: { path: string; method: string; headers: http.IncomingHttpHeaders; bodyLength: number }[]
  close(): Promise<void>
}

function startMockPushServer(): Promise<MockServer> {
  return new Promise((resolve) => {
    const requests: MockServer['requests'] = []

    const server = http.createServer((req, res) => {
      const chunks: Buffer[] = []
      req.on('data', (chunk) => chunks.push(chunk as Buffer))
      req.on('end', () => {
        requests.push({
          path:       req.url ?? '',
          method:     req.method ?? '',
          headers:    req.headers,
          bodyLength: Buffer.concat(chunks).length,
        })
        // Simulate device: 200 on /ota/firmware, 400 on unknown paths
        if (req.url === '/ota/firmware' && req.headers['x-signature']) {
          res.writeHead(200, { 'Content-Type': 'application/json' })
          res.end(JSON.stringify({ status: 'ok' }))
        } else if (req.url === '/ota/firmware' && !req.headers['x-signature']) {
          res.writeHead(400, { 'Content-Type': 'application/json' })
          res.end(JSON.stringify({ status: 'missing_signature' }))
        } else {
          res.writeHead(404)
          res.end()
        }
      })
    })

    server.listen(0, '127.0.0.1', () => {
      const addr = server.address() as net.AddressInfo
      resolve({
        server,
        port: addr.port,
        requests,
        close: () => new Promise((res) => server.close(() => res())),
      })
    })
  })
}

// ── Test data helpers ────────────────────────────────────────────────────────

function makeDummyFirmware(size = 256): Buffer {
  return Buffer.alloc(size, 0xaa)
}

// A real ECDSA P-256 base64 signature is 88 chars (64 bytes encoded).
// We use a placeholder that passes format checks (the mock server accepts any non-empty value).
const DUMMY_SIG_B64 = Buffer.alloc(64, 0x01).toString('base64')

// ── Tests ────────────────────────────────────────────────────────────────────

test.describe('Tier 2: Firmware OTA via HTTP Push @ota @http-push', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('ST024: firmware HTTP push happy path', async ({ api }) => {
    const mock = await startMockPushServer()

    try {
      // Create edge device with push_server_url pointing at mock server
      const deviceId = `e2e_fw_http_push_${Date.now()}`
      await api.addEdgeDevice({
        id: deviceId,
        label: 'E2E HTTP Push Test Device (ST024)',
        push_server_url: `http://127.0.0.1:${mock.port}`,
      })

      // Upload firmware with signature
      const fwData = makeDummyFirmware()
      const fwFile = new File([fwData], 'test_fw.bin', { type: 'application/octet-stream' })
      const fw = await api.uploadFirmwareWithSignature(fwFile, 'ST024 test', '1.0.0', DUMMY_SIG_B64)
      expect(fw.id).toBeDefined()
      expect(fw.signature_b64).toBeTruthy()

      // Push directly to device
      const result = await api.pushFirmwareDirect(fw.id, deviceId)
      expect(result.firmware_id).toBe(fw.id)
      expect(result.device_id).toBe(deviceId)
      expect(result.target_url).toContain('/ota/firmware')
      expect(result.push_event_id).toBeGreaterThan(0)

      // Verify mock server received the request
      expect(mock.requests).toHaveLength(1)
      const req = mock.requests[0]
      expect(req.path).toBe('/ota/firmware')
      expect(req.method).toBe('POST')
      expect(req.headers['x-signature']).toBe(DUMMY_SIG_B64)
      expect(req.bodyLength).toBe(fwData.length)
    } finally {
      await mock.close()
    }
  })

  test('ST064: firmware HTTP push rejected when no signature stored', async ({ api }) => {
    const mock = await startMockPushServer()

    try {
      const deviceId = `e2e_fw_http_nosig_${Date.now()}`
      await api.addEdgeDevice({
        id: deviceId,
        label: 'E2E HTTP Push No-Sig Test (ST064)',
        push_server_url: `http://127.0.0.1:${mock.port}`,
      })

      // Upload firmware WITHOUT signature
      const fwData = makeDummyFirmware()
      const fwFile = new File([fwData], 'test_fw_nosig.bin', { type: 'application/octet-stream' })
      const fw = await api.uploadFirmwareWithSignature(fwFile, 'ST064 no-sig', '1.0.0')
      expect(fw.signature_b64).toBeFalsy()

      // Push should be rejected with 422 before reaching the device
      await expect(api.pushFirmwareDirect(fw.id, deviceId)).rejects.toThrow(/422|signature/i)

      // Mock server should not have been called
      expect(mock.requests).toHaveLength(0)
    } finally {
      await mock.close()
    }
  })
})
