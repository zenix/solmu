// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
}

export function HttpListenForm({ config, onChange }: FormProps) {
  const port = (config.port as number) ?? 8080
  const uri = (config.uri as string) ?? '/ingest'

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  return (
    <div className="space-y-5">
      <div className="space-y-1.5">
        <Label htmlFor="http-listen-port">Port</Label>
        <Input
          id="http-listen-port"
          type="number"
          value={port}
          min={1}
          max={65535}
          onChange={(e) => set('port', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">TCP port to listen on.</p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="http-listen-uri">URI path</Label>
        <Input
          id="http-listen-uri"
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
    </div>
  )
}
