// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'
import type { DeviceEntry } from '@/lib/types'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  devices?: DeviceEntry[]
}

export function DeduplicateForm({ config, onChange }: FormProps) {
  const windowMs = (config.window_ms as number) ?? 5000

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  return (
    <div className="space-y-5">
      <div className="space-y-1.5">
        <Label htmlFor="dedup-window">Window (ms)</Label>
        <Input
          id="dedup-window"
          type="number"
          value={windowMs}
          min={1}
          onChange={(e) => set('window_ms', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">
          Time window in ms. Identical payloads within this window are dropped.
          Tracks up to 32 entries.
        </p>
      </div>
    </div>
  )
}
