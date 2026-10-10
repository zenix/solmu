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

export function UnitConvertForm({ config, onChange }: FormProps) {
  const field = (config.field as string) ?? ''
  const m = config.m !== undefined ? (config.m as number) : 1.0
  const b = config.b !== undefined ? (config.b as number) : 0.0
  const label = (config.label as string) ?? ''

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  return (
    <div className="space-y-5">
      <div className="space-y-1.5">
        <Label htmlFor="uc-field">
          Field <span className="text-destructive">*</span>
        </Label>
        <Input
          id="uc-field"
          type="text"
          value={field}
          placeholder="temperature_raw"
          onChange={(e) => set('field', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">Source JSON key.</p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="uc-m">Multiplier (m)</Label>
        <Input
          id="uc-m"
          type="number"
          value={m}
          step="any"
          onChange={(e) => set('m', parseFloat(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">Multiplier (slope).</p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="uc-b">Offset (b)</Label>
        <Input
          id="uc-b"
          type="number"
          value={b}
          step="any"
          onChange={(e) => set('b', parseFloat(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">
          Offset (applied after multiply).
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="uc-label">Output key (label)</Label>
        <Input
          id="uc-label"
          type="text"
          value={label}
          placeholder="temperature_c"
          onChange={(e) => set('label', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Output key name. If different from source, keeps original field
          alongside.
        </p>
      </div>

      <div className="rounded-md border border-border bg-muted/40 px-4 py-3">
        <p className="text-xs text-muted-foreground font-medium mb-1">Formula</p>
        <code className="text-sm font-mono text-foreground">
          output = m &times; input + b
        </code>
      </div>
    </div>
  )
}
