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

export function RangeCheckForm({ config, onChange }: FormProps) {
  const field = (config.field as string) ?? ''
  const min = config.min !== undefined && config.min !== null ? String(config.min) : ''
  const max = config.max !== undefined && config.max !== null ? String(config.max) : ''

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  function handleNumericOptional(key: string, raw: string) {
    if (raw === '' || raw === '-') {
      const next = { ...config }
      delete next[key]
      onChange(next)
    } else {
      const n = parseFloat(raw)
      if (!isNaN(n)) set(key, n)
    }
  }

  return (
    <div className="space-y-5">
      <div className="space-y-1.5">
        <Label htmlFor="range-field">
          Field <span className="text-destructive">*</span>
        </Label>
        <Input
          id="range-field"
          type="text"
          value={field}
          placeholder="temperature"
          onChange={(e) => set('field', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          JSON key in payload to check.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="range-min">Minimum</Label>
        <Input
          id="range-min"
          type="number"
          value={min}
          placeholder="-∞ (no limit)"
          onChange={(e) => handleNumericOptional('min', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Minimum allowed value (inclusive). Leave empty for -&#x221E;.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="range-max">Maximum</Label>
        <Input
          id="range-max"
          type="number"
          value={max}
          placeholder="+∞ (no limit)"
          onChange={(e) => handleNumericOptional('max', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Maximum allowed value (inclusive). Leave empty for +&#x221E;.
        </p>
      </div>
    </div>
  )
}
