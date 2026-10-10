// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'
import { Switch } from '@/components/ui/switch'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
}

export function TcpListenForm({ config, onChange }: FormProps) {
  const port = (config.port as number) ?? 9000
  const tls = (config.tls as boolean) ?? false

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  return (
    <div className="space-y-5">
      <div className="space-y-1.5">
        <Label htmlFor="tcp-listen-port">Port</Label>
        <Input
          id="tcp-listen-port"
          type="number"
          value={port}
          min={1}
          max={65535}
          onChange={(e) => set('port', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">TCP port to listen on.</p>
      </div>

      <div className="flex items-start gap-3">
        <Switch
          id="tcp-listen-tls"
          checked={tls}
          onCheckedChange={(v) => set('tls', v)}
        />
        <div className="space-y-1">
          <Label htmlFor="tcp-listen-tls" className="leading-none">
            TLS
          </Label>
          <p className="text-xs text-muted-foreground">
            If enabled, wraps the TCP socket in TLS. The server certificate is
            loaded from the ATECC608C hardware security module at runtime.
          </p>
        </div>
      </div>
    </div>
  )
}
