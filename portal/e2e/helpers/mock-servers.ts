// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * HTTP/TCP mock servers for egress and auth tests.
 * Parallels common.sh's start_http_post_receiver, start_http_auth_server, start_tcp_listener.
 */

import http, { type Server as HttpServer, type IncomingMessage, type ServerResponse } from 'http'
import net, { type Server as TcpServer } from 'net'
import { URL } from 'url'

// ── HTTP POST Receiver ──────────────────────────────────────────────────────

export interface ReceivedPost {
  path: string
  headers: Record<string, string | string[] | undefined>
  body: string
  timestamp: number
}

export class HttpPostReceiver {
  private server: HttpServer | null = null
  private posts: ReceivedPost[] = []
  readonly port: number

  constructor(port: number = 9090) {
    this.port = port
  }

  async start(): Promise<void> {
    return new Promise<void>((resolve, reject) => {
      this.server = http.createServer((req: IncomingMessage, res: ServerResponse) => {
        let body = ''
        req.on('data', (chunk) => { body += chunk })
        req.on('end', () => {
          this.posts.push({
            path: req.url ?? '/',
            headers: req.headers as Record<string, string | string[] | undefined>,
            body,
            timestamp: Date.now(),
          })
          res.writeHead(200, { 'Content-Type': 'application/json' })
          res.end('{"status":"ok"}')
        })
      })

      this.server.on('error', reject)
      this.server.listen(this.port, '0.0.0.0', () => resolve())
    })
  }

  async stop(): Promise<void> {
    if (!this.server) return
    return new Promise<void>((resolve) => {
      this.server!.close(() => {
        this.server = null
        resolve()
      })
    })
  }

  getPosts(): ReceivedPost[] {
    return [...this.posts]
  }

  getLastPost(): ReceivedPost | undefined {
    return this.posts[this.posts.length - 1]
  }

  clearPosts(): void {
    this.posts = []
  }

  /** Wait until at least `count` posts are received, or timeout. */
  async waitForPosts(count: number = 1, timeoutMs: number = 15_000): Promise<ReceivedPost[]> {
    const start = Date.now()
    while (this.posts.length < count) {
      if (Date.now() - start > timeoutMs) {
        throw new Error(
          `Timeout: expected ${count} POST(s) but got ${this.posts.length} after ${timeoutMs}ms`,
        )
      }
      await new Promise((r) => setTimeout(r, 200))
    }
    return [...this.posts]
  }
}

// ── HTTP Auth Server ────────────────────────────────────────────────────────

export interface AuthServerConfig {
  /** Map of valid tokens/credentials for verification. */
  validTokens?: string[]
  validUsers?: Array<{ username: string; password: string }>
  validPsks?: string[]
}

export class HttpAuthServer {
  private server: HttpServer | null = null
  private receivedRequests: ReceivedPost[] = []
  readonly port: number
  private config: AuthServerConfig

  constructor(port: number = 9091, config: AuthServerConfig = {}) {
    this.port = port
    this.config = config
  }

  async start(): Promise<void> {
    return new Promise<void>((resolve, reject) => {
      this.server = http.createServer((req: IncomingMessage, res: ServerResponse) => {
        let body = ''
        req.on('data', (chunk) => { body += chunk })
        req.on('end', () => {
          this.receivedRequests.push({
            path: req.url ?? '/',
            headers: req.headers as Record<string, string | string[] | undefined>,
            body,
            timestamp: Date.now(),
          })

          // Check authorization
          const authHeader = req.headers.authorization ?? ''
          let authenticated = false

          // Bearer token check
          if (authHeader.startsWith('Bearer ')) {
            const token = authHeader.slice(7)
            authenticated = this.config.validTokens?.includes(token) ?? false
          }

          // Basic auth check
          if (authHeader.startsWith('Basic ')) {
            const decoded = Buffer.from(authHeader.slice(6), 'base64').toString()
            const [username, password] = decoded.split(':')
            authenticated = this.config.validUsers?.some(
              (u) => u.username === username && u.password === password,
            ) ?? false
          }

          // PSK check (via custom header)
          const pskHeader = req.headers['x-psk'] as string | undefined
          if (pskHeader) {
            authenticated = this.config.validPsks?.includes(pskHeader) ?? false
          }

          if (authenticated) {
            res.writeHead(200, { 'Content-Type': 'application/json' })
            res.end('{"status":"ok","authenticated":true}')
          } else {
            res.writeHead(401, { 'Content-Type': 'application/json' })
            res.end('{"status":"error","authenticated":false}')
          }
        })
      })

      this.server.on('error', reject)
      this.server.listen(this.port, '0.0.0.0', () => resolve())
    })
  }

  async stop(): Promise<void> {
    if (!this.server) return
    return new Promise<void>((resolve) => {
      this.server!.close(() => {
        this.server = null
        resolve()
      })
    })
  }

  getRequests(): ReceivedPost[] {
    return [...this.receivedRequests]
  }

  clearRequests(): void {
    this.receivedRequests = []
  }
}

// ── TCP Listener ────────────────────────────────────────────────────────────

export class TcpListener {
  private server: TcpServer | null = null
  private sockets: Set<net.Socket> = new Set()
  private receivedData: Array<{ data: string; timestamp: number }> = []
  readonly port: number

  constructor(port: number = 9092) {
    this.port = port
  }

  async start(): Promise<void> {
    return new Promise<void>((resolve, reject) => {
      this.server = net.createServer((socket) => {
        this.sockets.add(socket)
        socket.on('close', () => this.sockets.delete(socket))
        socket.on('data', (data) => {
          this.receivedData.push({
            data: data.toString('utf-8'),
            timestamp: Date.now(),
          })
        })
      })

      this.server.on('error', reject)
      this.server.listen(this.port, '0.0.0.0', () => resolve())
    })
  }

  async stop(): Promise<void> {
    if (!this.server) return
    // Force-close active connections so server.close() resolves promptly
    for (const socket of this.sockets) {
      socket.destroy()
    }
    this.sockets.clear()
    return new Promise<void>((resolve) => {
      this.server!.close(() => {
        this.server = null
        resolve()
      })
    })
  }

  getData(): Array<{ data: string; timestamp: number }> {
    return [...this.receivedData]
  }

  getLastData(): { data: string; timestamp: number } | undefined {
    return this.receivedData[this.receivedData.length - 1]
  }

  clearData(): void {
    this.receivedData = []
  }

  /** Wait until at least `count` data packets are received, or timeout. */
  async waitForData(count: number = 1, timeoutMs: number = 15_000): Promise<Array<{ data: string; timestamp: number }>> {
    const start = Date.now()
    while (this.receivedData.length < count) {
      if (Date.now() - start > timeoutMs) {
        throw new Error(
          `Timeout: expected ${count} TCP packet(s) but got ${this.receivedData.length} after ${timeoutMs}ms`,
        )
      }
      await new Promise((r) => setTimeout(r, 200))
    }
    return [...this.receivedData]
  }
}

// ── MTConnect Mock Agent ──────────────────────────────────────────────────

export interface MtconnectMockConfig {
  deviceName?: string
  dataItems?: Array<{ name: string; id: string; value: string; category: string; component: string }>
}

/**
 * Mock MTConnect Agent serving XML on /current and /sample.
 * Parallels firmware/tests/system/mtconnect_mock_agent.py.
 */
export class MtconnectMockAgent {
  private server: HttpServer | null = null
  private sequence = 1000
  private requestCount = 0
  readonly port: number
  private deviceName: string
  private dataItems: Array<{ name: string; id: string; value: string; category: string; component: string }>

  constructor(port: number = 9093, config: MtconnectMockConfig = {}) {
    this.port = port
    this.deviceName = config.deviceName ?? 'MockDevice'
    this.dataItems = config.dataItems ?? [
      { name: 'SpindleSpeed', id: 'ss1', value: '12000', category: 'Samples', component: 'Rotary' },
      { name: 'Execution', id: 'exec1', value: 'ACTIVE', category: 'Events', component: 'Controller' },
    ]
  }

  async start(): Promise<void> {
    return new Promise<void>((resolve, reject) => {
      this.server = http.createServer((req: IncomingMessage, res: ServerResponse) => {
        this.requestCount++
        const parsedUrl = new URL(req.url ?? '/', `http://localhost:${this.port}`)
        const pathname = parsedUrl.pathname

        if (pathname === '/current' || pathname === '/sample') {
          const isSample = pathname === '/sample'
          const from = isSample ? Number(parsedUrl.searchParams.get('from') ?? this.sequence) : 0

          const xml = this.buildXml(isSample, from)
          res.writeHead(200, { 'Content-Type': 'application/xml' })
          res.end(xml)

          if (isSample) {
            this.sequence += this.dataItems.length
          }
        } else {
          res.writeHead(404)
          res.end('Not Found')
        }
      })

      this.server.on('error', reject)
      this.server.listen(this.port, '0.0.0.0', () => resolve())
    })
  }

  async stop(): Promise<void> {
    if (!this.server) return
    return new Promise<void>((resolve) => {
      this.server!.close(() => {
        this.server = null
        resolve()
      })
    })
  }

  getRequestCount(): number {
    return this.requestCount
  }

  private buildXml(isSample: boolean, fromSeq: number): string {
    const nextSeq = fromSeq + this.dataItems.length
    const ts = new Date().toISOString()

    let itemsXml = ''
    for (let i = 0; i < this.dataItems.length; i++) {
      const item = this.dataItems[i]
      const seq = fromSeq + i
      itemsXml += `        <${item.name} dataItemId="${item.id}" timestamp="${ts}" sequence="${seq}">${item.value}</${item.name}>\n`
    }

    // Group items by category
    const byCategory = new Map<string, string[]>()
    for (let i = 0; i < this.dataItems.length; i++) {
      const item = this.dataItems[i]
      const seq = fromSeq + i
      const xml = `          <${item.name} dataItemId="${item.id}" timestamp="${ts}" sequence="${seq}">${item.value}</${item.name}>`
      const list = byCategory.get(item.category) ?? []
      list.push(xml)
      byCategory.set(item.category, list)
    }

    let categoriesXml = ''
    for (const [cat, items] of byCategory) {
      categoriesXml += `        <${cat}>\n${items.join('\n')}\n        </${cat}>\n`
    }

    return `<?xml version="1.0" encoding="UTF-8"?>
<MTConnectStreams xmlns="urn:mtconnect.org:MTConnectStreams:1.3">
  <Header nextSequence="${nextSeq}" firstSequence="${fromSeq}" lastSequence="${nextSeq - 1}" />
  <Streams>
    <DeviceStream name="${this.deviceName}">
      <ComponentStream component="Rotary" name="rotary">
${categoriesXml}      </ComponentStream>
    </DeviceStream>
  </Streams>
</MTConnectStreams>`
  }
}

// ── InfluxDB Client ───────────────────────────────────────────────────────

/**
 * Client for an InfluxDB 2.x instance started externally via docker-compose.
 * The InfluxDB service is defined in docker-compose.e2e.yml with profile "influxdb"
 * and must be started before the test run (run-e2e.sh handles this).
 */
export class InfluxDbContainer {
  readonly port: number
  readonly org: string
  readonly bucket: string
  readonly token: string

  constructor(opts: { port?: number; org?: string; bucket?: string; token?: string } = {}) {
    this.port = opts.port ?? 8086
    this.org = opts.org ?? 'e2e-org'
    this.bucket = opts.bucket ?? 'e2e-bucket'
    this.token = opts.token ?? 'e2e-test-token-12345'
  }

  get writeUrl(): string {
    return `http://${process.env.HOST_IP ?? '127.0.0.1'}:${this.port}/api/v2/write?org=${this.org}&bucket=${this.bucket}`
  }

  get queryUrl(): string {
    return `http://localhost:${this.port}/api/v2/query?org=${this.org}`
  }

  /** Wait for InfluxDB to be healthy (started externally by docker-compose). */
  async start(): Promise<void> {
    const start = Date.now()
    while (Date.now() - start < 30_000) {
      try {
        const res = await fetch(`http://localhost:${this.port}/health`)
        if (res.ok) return
      } catch {
        // not ready yet
      }
      await new Promise((r) => setTimeout(r, 500))
    }
    throw new Error(
      `InfluxDB not reachable at localhost:${this.port} within 30s. ` +
      `Ensure it is started via: docker compose -f docker-compose.yml -f docker-compose.e2e.yml --profile influxdb up -d influxdb`
    )
  }

  /** No-op — cleanup is handled by docker-compose down in run-e2e.sh. */
  async stop(): Promise<void> {
    // Managed by docker-compose lifecycle
  }

  /**
   * Parse InfluxDB annotated CSV into header + data rows.
   * Annotated CSV has #-prefixed annotation lines, then a header row,
   * then data rows — all starting with an empty first column.
   */
  private parseAnnotatedCsv(csv: string): { headers: string[]; rows: string[][] } {
    const lines = csv.split('\n').filter((l) => l.trim() && !l.startsWith('#'))
    if (lines.length === 0) return { headers: [], rows: [] }
    // First non-annotation line is the header (e.g. ",result,table,_start,...")
    const headers = lines[0].split(',')
    const rows = lines.slice(1)
      .filter((l) => l.trim())
      .map((l) => l.split(','))
    return { headers, rows }
  }

  /**
   * Query InfluxDB using Flux and return the count of records
   * matching the given measurement within the last hour.
   */
  async queryCount(measurement: string): Promise<number> {
    const flux = `from(bucket: "${this.bucket}") |> range(start: -1h) |> filter(fn: (r) => r._measurement == "${measurement}") |> count()`
    const res = await fetch(this.queryUrl, {
      method: 'POST',
      headers: {
        Authorization: `Token ${this.token}`,
        'Content-Type': 'application/vnd.flux',
        Accept: 'application/csv',
      },
      body: flux,
    })
    if (!res.ok) return 0
    const csv = await res.text()
    const { headers, rows } = this.parseAnnotatedCsv(csv)
    const valueIdx = headers.indexOf('_value')
    if (valueIdx < 0) return 0
    let total = 0
    for (const row of rows) {
      const n = parseInt(row[valueIdx], 10)
      if (!isNaN(n)) total += n
    }
    return total
  }

  /**
   * Query InfluxDB for the latest value of a specific field.
   */
  async queryLatestField(measurement: string, field: string): Promise<string | null> {
    const flux = `from(bucket: "${this.bucket}") |> range(start: -1h) |> filter(fn: (r) => r._measurement == "${measurement}" and r._field == "${field}") |> last()`
    const res = await fetch(this.queryUrl, {
      method: 'POST',
      headers: {
        Authorization: `Token ${this.token}`,
        'Content-Type': 'application/vnd.flux',
        Accept: 'application/csv',
      },
      body: flux,
    })
    if (!res.ok) return null
    const csv = await res.text()
    const { headers, rows } = this.parseAnnotatedCsv(csv)
    if (rows.length === 0) return null
    const idx = headers.indexOf('_value')
    return idx >= 0 ? rows[rows.length - 1][idx] : null
  }
}
