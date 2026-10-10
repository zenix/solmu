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

export function MqttListenForm({ config, onChange }: FormProps) {
  const port = (config.port as number) ?? 1883

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  return (
    <div className="space-y-5">
      <div className="space-y-1.5">
        <Label htmlFor="mqtt-listen-port">
          Port <span className="text-destructive">*</span>
        </Label>
        <Input
          id="mqtt-listen-port"
          type="number"
          min={1}
          max={65535}
          value={port}
          onChange={(e) => set('port', Number(e.target.value))}
          className="w-32"
        />
        <p className="text-xs text-muted-foreground">
          TCP port the ESP32 MQTT broker listens on (default 1883).
        </p>
      </div>
    </div>
  )
}
