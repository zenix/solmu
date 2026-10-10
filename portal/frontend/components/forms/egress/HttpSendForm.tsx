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
import type { DeviceEntry } from '@/lib/types'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  devices?: DeviceEntry[]
}

type AuthMethod = 'none' | 'bearer' | 'basic' | 'custom'

function deriveAuthMethod(config: Record<string, unknown>): AuthMethod {
  if ('username' in config) return 'basic'
  if (!('auth_header' in config)) return 'none'
  const hdr = (config.auth_header as string) ?? ''
  if (hdr.startsWith('Bearer ')) return 'bearer'
  return 'custom'
}

export function HttpSendForm({ config, onChange }: FormProps) {
  const url = (config.url as string) ?? ''
  const method = (config.method as string) ?? 'POST'
  const contentType = (config.content_type as string) ?? 'application/json'
  const authHeader = (config.auth_header as string) ?? ''
  const authUser = (config.username as string) ?? ''
  const authPass = (config.password as string) ?? ''
  const clientKeyPem = (config.client_key_pem as string) ?? ''
  const clientCertPem = (config.client_cert_pem as string) ?? ''
  const caCertPem = (config.ca_cert_pem as string) ?? ''

  const authMethod = deriveAuthMethod(config)
  const bearerToken = authMethod === 'bearer' ? authHeader.replace(/^Bearer\s+/, '') : ''

  const isHttps = url.toLowerCase().startsWith('https://')

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  function setAuthMethod(m: AuthMethod) {
    const next = { ...config }
    // Clear all auth fields, then set the relevant ones
    delete next.auth_header
    delete next.username
    delete next.password
    if (m === 'bearer') next.auth_header = 'Bearer '
    if (m === 'custom') next.auth_header = ''
    if (m === 'basic') { next.username = ''; next.password = '' }
    onChange(next)
  }

  return (
    <div className="space-y-5">
      <div className="space-y-1.5">
        <Label htmlFor="http-send-url">
          URL <span className="text-destructive">*</span>
        </Label>
        <Input
          id="http-send-url"
          type="text"
          value={url}
          maxLength={256}
          placeholder="http(s)://api.example.com/data/{device_id}"
          onChange={(e) => set('url', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          HTTP or HTTPS URL. {'{device_id}'} in URL is expanded at runtime.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="http-send-method">Method</Label>
        <Select
          value={method}
          onValueChange={(v) => set('method', v)}
        >
          <SelectTrigger id="http-send-method" className="w-40">
            <SelectValue />
          </SelectTrigger>
          <SelectContent>
            <SelectItem value="POST">POST</SelectItem>
            <SelectItem value="PUT">PUT</SelectItem>
            <SelectItem value="PATCH">PATCH</SelectItem>
          </SelectContent>
        </Select>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="http-send-content-type">Content-Type</Label>
        <Input
          id="http-send-content-type"
          type="text"
          value={contentType}
          maxLength={64}
          placeholder="application/json"
          onChange={(e) => set('content_type', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          HTTP Content-Type header value.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="http-send-auth-method">Authentication</Label>
        <Select
          value={authMethod}
          onValueChange={(v) => setAuthMethod(v as AuthMethod)}
        >
          <SelectTrigger id="http-send-auth-method" className="w-48">
            <SelectValue />
          </SelectTrigger>
          <SelectContent>
            <SelectItem value="none">None</SelectItem>
            <SelectItem value="bearer">Bearer token</SelectItem>
            <SelectItem value="basic">Basic (user/pass)</SelectItem>
            <SelectItem value="custom">Custom header</SelectItem>
          </SelectContent>
        </Select>
      </div>

      {authMethod === 'bearer' && (
        <div className="space-y-1.5">
          <Label htmlFor="http-send-bearer-token">Bearer token</Label>
          <EncryptableInput
            id="http-send-bearer-token"
            value={bearerToken}
            onChange={(v) => set('auth_header', v ? `Bearer ${v}` : '')}
            maxLength={120}
            placeholder="eyJhbGciOi..."
          />
        </div>
      )}

      {authMethod === 'basic' && (
        <>
          <div className="space-y-1.5">
            <Label htmlFor="http-send-auth-user">Username</Label>
            <Input
              id="http-send-auth-user"
              type="text"
              value={authUser}
              maxLength={64}
              placeholder="user"
              onChange={(e) => set('username', e.target.value)}
            />
          </div>
          <div className="space-y-1.5">
            <Label htmlFor="http-send-auth-pass">Password</Label>
            <EncryptableInput
              id="http-send-auth-pass"
              value={authPass}
              onChange={(v) => set('password', v)}
              maxLength={64}
              placeholder="secret"
            />
          </div>
        </>
      )}

      {authMethod === 'custom' && (
        <div className="space-y-1.5">
          <Label htmlFor="http-send-auth-header">Authorization header</Label>
          <EncryptableInput
            id="http-send-auth-header"
            value={authHeader}
            onChange={(v) => set('auth_header', v)}
            maxLength={128}
            placeholder="ApiKey abc123..."
          />
          <p className="text-xs text-muted-foreground">
            Full value for the Authorization header.
          </p>
        </div>
      )}

      {isHttps && (
        <>
          <div className="space-y-1.5">
            <Label htmlFor="http-send-client-key-pem">Client key PEM</Label>
            <EncryptableInput
              multiline
              id="http-send-client-key-pem"
              value={clientKeyPem}
              onChange={(v) => set('client_key_pem', v)}
              maxLength={2048}
              rows={6}
              placeholder="-----BEGIN EC PRIVATE KEY-----..."
              className="font-mono text-xs"
            />
            <p className="text-xs text-muted-foreground">
              PEM private key for mTLS client authentication (optional).
            </p>
          </div>

          <div className="space-y-1.5">
            <Label htmlFor="http-send-client-cert-pem">Client cert PEM</Label>
            <Textarea
              id="http-send-client-cert-pem"
              value={clientCertPem}
              maxLength={2048}
              rows={6}
              placeholder={"-----BEGIN CERTIFICATE-----\n...\n-----END CERTIFICATE-----"}
              className="font-mono text-xs"
              onChange={(e) => set('client_cert_pem', e.target.value)}
            />
            <p className="text-xs text-muted-foreground">
              PEM client certificate for mTLS (optional).
            </p>
          </div>

          <div className="space-y-1.5">
            <Label htmlFor="http-send-ca-cert-pem">CA cert PEM</Label>
            <Textarea
              id="http-send-ca-cert-pem"
              value={caCertPem}
              maxLength={2048}
              rows={6}
              placeholder={"-----BEGIN CERTIFICATE-----\n...\n-----END CERTIFICATE-----"}
              className="font-mono text-xs"
              onChange={(e) => set('ca_cert_pem', e.target.value)}
            />
            <p className="text-xs text-muted-foreground">
              Custom CA certificate PEM for server TLS verification. If empty,
              system CA bundle is used.
            </p>
          </div>
        </>
      )}
    </div>
  )
}
