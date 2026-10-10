// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'
import { Alert, AlertDescription } from '@/components/ui/alert'
import type { DeviceEntry } from '@/lib/types'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  devices?: DeviceEntry[]
}

export function TcpSendForm({ config, onChange }: FormProps) {
  const host = (config.host as string) ?? ''
  const port = (config.port as number) ?? ''

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  return (
    <div className="space-y-5">
      <Alert variant="info">
        <AlertDescription>Reconnects automatically on failure.</AlertDescription>
      </Alert>

      <div className="space-y-1.5">
        <Label htmlFor="tcp-send-host">
          Host <span className="text-destructive">*</span>
        </Label>
        <Input
          id="tcp-send-host"
          type="text"
          value={host}
          maxLength={128}
          placeholder="192.168.1.100"
          onChange={(e) => set('host', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Hostname or IP address.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="tcp-send-port">
          Port <span className="text-destructive">*</span>
        </Label>
        <Input
          id="tcp-send-port"
          type="number"
          value={port}
          min={1}
          max={65535}
          placeholder="9000"
          onChange={(e) => set('port', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">TCP port.</p>
      </div>
    </div>
  )
}
