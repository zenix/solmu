// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'
import { Textarea } from '@/components/ui/textarea'
import { EncryptableInput } from '@/components/ui/EncryptableInput'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
}

const LEGACY_AUTH_KEYS = ['device_id', 'auth_header', 'username', 'password'] as const

export function HttpPullForm({ config, onChange }: FormProps) {
  const url = (config.url as string) ?? ''
  const intervalMs = (config.interval_ms as number) ?? 10000
  const clientKeyPem = (config.client_key_pem as string) ?? ''
  const clientCertPem = (config.client_cert_pem as string) ?? ''
  const caCertPem = (config.ca_cert_pem as string) ?? ''

  // Strip legacy inline auth fields when an old config is loaded
  React.useEffect(() => {
    const hasLegacy = LEGACY_AUTH_KEYS.some((k) => k in config)
    if (hasLegacy) {
      const next = { ...config }
      for (const k of LEGACY_AUTH_KEYS) delete next[k]
      onChange(next)
    }
    // Run only on mount
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [])

  const isHttps = url.toLowerCase().startsWith('https://')

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  return (
    <div className="space-y-5">
      <div className="space-y-1.5">
        <Label htmlFor="http-pull-url">
          URL <span className="text-destructive">*</span>
        </Label>
        <Input
          id="http-pull-url"
          type="text"
          value={url}
          maxLength={256}
          placeholder="http(s)://api.example.com/data"
          onChange={(e) => set('url', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          HTTP or HTTPS URL for polling. Device authentication is configured
          via auth profiles in a named configuration.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="http-pull-interval">Interval (ms)</Label>
        <Input
          id="http-pull-interval"
          type="number"
          value={intervalMs}
          min={1}
          onChange={(e) => set('interval_ms', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">
          Polling interval in milliseconds.
        </p>
      </div>

      {isHttps && (
        <>
          <div className="space-y-1.5">
            <Label htmlFor="http-pull-client-key-pem">Client key PEM</Label>
            <EncryptableInput
              multiline
              id="http-pull-client-key-pem"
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
            <Label htmlFor="http-pull-client-cert-pem">Client cert PEM</Label>
            <Textarea
              id="http-pull-client-cert-pem"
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
            <Label htmlFor="http-pull-ca-cert-pem">CA cert PEM</Label>
            <Textarea
              id="http-pull-ca-cert-pem"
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
