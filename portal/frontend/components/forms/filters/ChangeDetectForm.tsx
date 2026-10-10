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

export function ChangeDetectForm({ config, onChange }: FormProps) {
  const field = (config.field as string) ?? ''
  const delta = (config.delta as number) ?? 1.0

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  return (
    <div className="space-y-5">
      <div className="space-y-1.5">
        <Label htmlFor="cd-field">
          Field <span className="text-destructive">*</span>
        </Label>
        <Input
          id="cd-field"
          type="text"
          value={field}
          placeholder="temperature"
          onChange={(e) => set('field', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Numeric JSON key to monitor.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="cd-delta">Delta</Label>
        <Input
          id="cd-delta"
          type="number"
          value={delta}
          min={0}
          step="any"
          onChange={(e) => set('delta', parseFloat(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">
          Minimum absolute change required to pass the message forward.
        </p>
      </div>
    </div>
  )
}
