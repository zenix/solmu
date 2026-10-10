// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Tier 2 API-Seeded Tests: Model OTA via HTTP Push (ST025, ST065)
 * @tags @ota @http-push
 *
 * Uses a local mock HTTP server to simulate the device OTA push server.
 * Verifies that the backend computes the correct X-HMAC header.
 */

import * as crypto from 'crypto'
import * as http from 'http'
import * as net from 'net'
import { test, expect } from '../../fixtures/test-base'
import { cleanupE2eEntities } from '../../helpers/cleanup'

// ── Mock device push server ──────────────────────────────────────────────────

interface MockModelServer {
  server: http.Server
  port: number
  requests: { path: string; method: string; headers: http.IncomingHttpHeaders; body: Buffer }[]
  close(): Promise<void>
}

function startMockModelServer(): Promise<MockModelServer> {
  return new Promise((resolve) => {
    const requests: MockModelServer['requests'] = []

    const server = http.createServer((req, res) => {
      const chunks: Buffer[] = []
      req.on('data', (chunk) => chunks.push(chunk as Buffer))
      req.on('end', () => {
        const body = Buffer.concat(chunks)
        requests.push({
          path:    req.url ?? '',
          method:  req.method ?? '',
          headers: req.headers,
          body,
        })
        if (req.url === '/ota/model' && req.headers['x-hmac']) {
          res.writeHead(200, { 'Content-Type': 'application/json' })
          res.end(JSON.stringify({ status: 'ok' }))
        } else {
          res.writeHead(400)
          res.end(JSON.stringify({ status: 'missing_hmac' }))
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

// ── Helpers ──────────────────────────────────────────────────────────────────

const TEST_HMAC_KEY_HEX = 'a'.repeat(64) // 32 bytes of 0xaa

function expectedHmacHex(modelBytes: Buffer): string {
  const sha256Digest = crypto.createHash('sha256').update(modelBytes).digest()
  return crypto
    .createHmac('sha256', Buffer.from(TEST_HMAC_KEY_HEX, 'hex'))
    .update(sha256Digest)
    .digest('hex')
}

function makeDummyModel(size = 512): Buffer {
  return Buffer.alloc(size, 0xbb)
}

// ── Tests ────────────────────────────────────────────────────────────────────

test.describe('Tier 2: Model OTA via HTTP Push @ota @http-push', () => {
  test.afterAll(async () => {
    await cleanupE2eEntities()
  })

  test('ST025: model HTTP push happy path with correct HMAC', async ({ api }) => {
    const mock = await startMockModelServer()

    try {
      const deviceId = `e2e_model_http_push_${Date.now()}`
      await api.addEdgeDevice({
        id:              deviceId,
        label:           'E2E Model HTTP Push Test (ST025)',
        push_server_url: `http://127.0.0.1:${mock.port}`,
        hmac_key_hex:    TEST_HMAC_KEY_HEX,
      })

      // Upload a dummy model
      const modelData = makeDummyModel()
      const modelFile = new File([modelData], 'test.tflite', { type: 'application/octet-stream' })
      const model = await api.uploadModel(modelFile, 'ST025 test model')
      expect(model.id).toBeDefined()

      // Push directly to device
      const result = await api.pushModelDirect(model.id, deviceId)
      expect(result.model_id).toBe(model.id)
      expect(result.device_id).toBe(deviceId)
      expect(result.target_url).toContain('/ota/model')
      expect(result.push_event_id).toBeGreaterThan(0)

      // Verify mock server received the request with correct HMAC
      expect(mock.requests).toHaveLength(1)
      const req = mock.requests[0]
      expect(req.path).toBe('/ota/model')
      expect(req.method).toBe('POST')
      expect(req.body.length).toBe(modelData.length)

      const receivedHmac = req.headers['x-hmac'] as string
      expect(receivedHmac).toMatch(/^[0-9a-f]{64}$/)
      expect(receivedHmac).toBe(expectedHmacHex(req.body))
    } finally {
      await mock.close()
    }
  })

  test('ST065: model HTTP push rejected when no HMAC key configured', async ({ api }) => {
    const mock = await startMockModelServer()

    try {
      const deviceId = `e2e_model_http_nokey_${Date.now()}`
      await api.addEdgeDevice({
        id:              deviceId,
        label:           'E2E Model HTTP Push No-Key (ST065)',
        push_server_url: `http://127.0.0.1:${mock.port}`,
        // deliberately no hmac_key_hex
      })

      const modelData = makeDummyModel()
      const modelFile = new File([modelData], 'test_nokey.tflite', { type: 'application/octet-stream' })
      const model = await api.uploadModel(modelFile, 'ST065 no-key model')

      // Push should be rejected by backend with 422 before reaching device
      await expect(api.pushModelDirect(model.id, deviceId)).rejects.toThrow(/422|HMAC/i)

      // Mock server should not have been called
      expect(mock.requests).toHaveLength(0)
    } finally {
      await mock.close()
    }
  })
})
