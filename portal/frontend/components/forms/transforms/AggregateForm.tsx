// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'
import { Alert, AlertTitle, AlertDescription } from '@/components/ui/alert'
import type { DeviceEntry } from '@/lib/types'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  devices?: DeviceEntry[]
}

export function AggregateForm({ config, onChange }: FormProps) {
  const field = (config.field as string) ?? ''
  const windowCount = (config.window_count as number) ?? 0
  const windowMs = (config.window_ms as number) ?? 0

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  return (
    <div className="space-y-5">
      <Alert variant="warning">
        <AlertTitle>Output only</AlertTitle>
        <AlertDescription>
          Aggregate suppresses individual messages. Only aggregated output is
          emitted.
        </AlertDescription>
      </Alert>

      <div className="space-y-1.5">
        <Label htmlFor="agg-field">
          Field <span className="text-destructive">*</span>
        </Label>
        <Input
          id="agg-field"
          type="text"
          value={field}
          placeholder="temperature"
          onChange={(e) => set('field', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Numeric JSON field to aggregate.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="agg-window-count">Window count</Label>
        <Input
          id="agg-window-count"
          type="number"
          value={windowCount}
          min={0}
          onChange={(e) => set('window_count', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">
          Emit after N values. 0 = disabled.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="agg-window-ms">Window time (ms)</Label>
        <Input
          id="agg-window-ms"
          type="number"
          value={windowMs}
          min={0}
          onChange={(e) => set('window_ms', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">
          Emit after T milliseconds. 0 = disabled.
        </p>
      </div>

      <div className="rounded-md border border-border bg-muted/40 px-4 py-3 space-y-1">
        <p className="text-xs text-muted-foreground font-medium">Output keys</p>
        <code className="text-xs font-mono text-foreground">
          avg, min, max, count
        </code>
      </div>

      <p className="text-xs text-muted-foreground">
        If both window_count and window_ms are 0, defaults to window_count=10.
      </p>
    </div>
  )
}
