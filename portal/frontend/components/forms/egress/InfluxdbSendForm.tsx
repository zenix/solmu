// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'
import { Textarea } from '@/components/ui/textarea'
import { EncryptableInput } from '@/components/ui/EncryptableInput'
import {
  Select,
  SelectContent,
  SelectItem,
  SelectTrigger,
  SelectValue,
} from '@/components/ui/select'
import { Alert, AlertDescription } from '@/components/ui/alert'
import type { DeviceEntry } from '@/lib/types'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  devices?: DeviceEntry[]
}

type AuthMethod = 'token' | 'basic' | 'none'

function deriveAuthMethod(config: Record<string, unknown>): AuthMethod {
  if ('token' in config) return 'token'
  if ('username' in config) return 'basic'
  return 'none'
}

export function InfluxdbSendForm({ config, onChange }: FormProps) {
  const url = (config.url as string) ?? ''
  const token = (config.token as string) ?? ''
  const username = (config.username as string) ?? ''
  const password = (config.password as string) ?? ''
  const measurement = (config.measurement as string) ?? 'sensor'
  const tagFields = (config.tag_fields as string[]) ?? []
  const tagFieldsStr = tagFields.join(', ')
  const batchCount = (config.batch_count as number) ?? 10
  const batchMs = (config.batch_ms as number) ?? 5000
  const caCertPem = (config.ca_cert_pem as string) ?? ''

  const authMethod = deriveAuthMethod(config)
  const isHttps = url.toLowerCase().startsWith('https://')

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  function setAuthMethod(m: AuthMethod) {
    const next = { ...config }
    delete next.token
    delete next.username
    delete next.password
    if (m === 'token') next.token = ''
    if (m === 'basic') { next.username = ''; next.password = '' }
    onChange(next)
  }

  function setTagFields(str: string) {
    const arr = str
      .split(',')
      .map((s) => s.trim())
      .filter((s) => s.length > 0)
    set('tag_fields', arr)
  }

  return (
    <div className="space-y-5">
      <Alert>
        <AlertDescription>
          Writes line protocol data to InfluxDB via HTTP. Payloads are
          converted from JSON to line protocol automatically.
        </AlertDescription>
      </Alert>

      <div className="space-y-1.5">
        <Label htmlFor="influxdb-url">
          Write URL <span className="text-destructive">*</span>
        </Label>
        <Input
          id="influxdb-url"
          type="text"
          value={url}
          maxLength={256}
          placeholder="http://influxdb:8086/api/v2/write?org=myorg&bucket=mybucket"
          onChange={(e) => set('url', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          v2: <code>/api/v2/write?org=...&bucket=...</code>{' '}
          v1: <code>/write?db=mydb</code>
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="influxdb-measurement">Measurement</Label>
        <Input
          id="influxdb-measurement"
          type="text"
          value={measurement}
          maxLength={32}
          placeholder="sensor"
          onChange={(e) => set('measurement', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Line protocol measurement name. Default: sensor
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="influxdb-auth-method">Authentication</Label>
        <Select
          value={authMethod}
          onValueChange={(v) => setAuthMethod(v as AuthMethod)}
        >
          <SelectTrigger id="influxdb-auth-method" className="w-48">
            <SelectValue />
          </SelectTrigger>
          <SelectContent>
            <SelectItem value="token">Token (v2)</SelectItem>
            <SelectItem value="basic">Basic auth (v1)</SelectItem>
            <SelectItem value="none">None</SelectItem>
          </SelectContent>
        </Select>
      </div>

      {authMethod === 'token' && (
        <div className="space-y-1.5">
          <Label htmlFor="influxdb-token">API Token</Label>
          <EncryptableInput
            id="influxdb-token"
            value={token}
            onChange={(v) => set('token', v)}
            maxLength={120}
            placeholder="influxdb-api-token..."
          />
          <p className="text-xs text-muted-foreground">
            InfluxDB v2 API token. Sent as <code>Token &lt;value&gt;</code> header.
          </p>
        </div>
      )}

      {authMethod === 'basic' && (
        <>
          <div className="space-y-1.5">
            <Label htmlFor="influxdb-username">Username</Label>
            <Input
              id="influxdb-username"
              type="text"
              value={username}
              maxLength={64}
              placeholder="admin"
              onChange={(e) => set('username', e.target.value)}
            />
          </div>
          <div className="space-y-1.5">
            <Label htmlFor="influxdb-password">Password</Label>
            <EncryptableInput
              id="influxdb-password"
              value={password}
              onChange={(v) => set('password', v)}
              maxLength={64}
              placeholder="secret"
            />
          </div>
        </>
      )}

      <div className="space-y-1.5">
        <Label htmlFor="influxdb-tag-fields">Tag fields</Label>
        <Input
          id="influxdb-tag-fields"
          type="text"
          value={tagFieldsStr}
          maxLength={128}
          placeholder="location, sensor_type"
          onChange={(e) => setTagFields(e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Comma-separated JSON field names to use as InfluxDB tags (max 4).
          Remaining fields become values. <code>device_id</code> is always a tag.
        </p>
      </div>

      <div className="grid grid-cols-2 gap-4">
        <div className="space-y-1.5">
          <Label htmlFor="influxdb-batch-count">Batch count</Label>
          <Input
            id="influxdb-batch-count"
            type="number"
            value={batchCount}
            min={1}
            max={100}
            onChange={(e) => set('batch_count', parseInt(e.target.value) || 10)}
          />
          <p className="text-xs text-muted-foreground">
            Flush after N messages
          </p>
        </div>

        <div className="space-y-1.5">
          <Label htmlFor="influxdb-batch-ms">Batch interval (ms)</Label>
          <Input
            id="influxdb-batch-ms"
            type="number"
            value={batchMs}
            min={100}
            max={60000}
            onChange={(e) => set('batch_ms', parseInt(e.target.value) || 5000)}
          />
          <p className="text-xs text-muted-foreground">
            Flush after T milliseconds
          </p>
        </div>
      </div>

      {isHttps && (
        <div className="space-y-1.5">
          <Label htmlFor="influxdb-ca-cert-pem">CA cert PEM</Label>
          <Textarea
            id="influxdb-ca-cert-pem"
            value={caCertPem}
            maxLength={2048}
            rows={6}
            placeholder={"-----BEGIN CERTIFICATE-----\n...\n-----END CERTIFICATE-----"}
            className="font-mono text-xs"
            onChange={(e) => set('ca_cert_pem', e.target.value)}
          />
          <p className="text-xs text-muted-foreground">
            Custom CA certificate for TLS verification (optional).
          </p>
        </div>
      )}
    </div>
  )
}
