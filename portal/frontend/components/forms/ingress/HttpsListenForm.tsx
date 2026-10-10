// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'
import { Switch } from '@/components/ui/switch'
import { Textarea } from '@/components/ui/textarea'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
}

export function HttpsListenForm({ config, onChange }: FormProps) {
  const port = (config.port as number) ?? 8443
  const uri = (config.uri as string) ?? '/ingest'
  const useAteccCert = (config.use_atecc_cert as boolean) ?? false
  const mtls = (config.mtls as boolean) ?? false
  const caCert = (config.ca_cert as string) ?? ''

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  return (
    <div className="space-y-5">
      <div className="space-y-1.5">
        <Label htmlFor="https-listen-port">Port</Label>
        <Input
          id="https-listen-port"
          type="number"
          value={port}
          min={1}
          max={65535}
          onChange={(e) => set('port', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">TCP port to listen on.</p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="https-listen-uri">URI path</Label>
        <Input
          id="https-listen-uri"
          type="text"
          value={uri}
          maxLength={64}
          placeholder="/ingest"
          onChange={(e) => set('uri', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          URL path for POST requests.
        </p>
      </div>

      <div className="flex items-start gap-3">
        <Switch
          id="https-listen-use-atecc-cert"
          checked={useAteccCert}
          onCheckedChange={(v) => set('use_atecc_cert', v)}
        />
        <div className="space-y-1">
          <Label htmlFor="https-listen-use-atecc-cert" className="leading-none">
            Use ATECC608C server certificate
          </Label>
          <p className="text-xs text-muted-foreground">
            If enabled, the server TLS certificate is loaded from the ATECC608C
            hardware security module at runtime.
          </p>
        </div>
      </div>

      <div className="flex items-start gap-3">
        <Switch
          id="https-listen-mtls"
          checked={mtls}
          onCheckedChange={(v) => set('mtls', v)}
        />
        <div className="space-y-1">
          <Label htmlFor="https-listen-mtls" className="leading-none">
            Require client certificate (mTLS)
          </Label>
          <p className="text-xs text-muted-foreground">
            If enabled, clients must present a valid certificate signed by the
            CA below. Works with device auth method &ldquo;cert&rdquo;.
          </p>
        </div>
      </div>

      {mtls && (
        <div className="space-y-1.5">
          <Label htmlFor="https-listen-ca-cert">CA Certificate (PEM)</Label>
          <Textarea
            id="https-listen-ca-cert"
            value={caCert}
            rows={6}
            placeholder={"-----BEGIN CERTIFICATE-----\n...\n-----END CERTIFICATE-----"}
            onChange={(e) => set('ca_cert', e.target.value)}
            className="font-mono text-xs"
          />
          <p className="text-xs text-muted-foreground">
            PEM-encoded CA certificate used to verify client certificates.
          </p>
        </div>
      )}
    </div>
  )
}
