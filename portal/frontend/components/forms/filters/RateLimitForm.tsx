// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'
import {
  Select,
  SelectContent,
  SelectItem,
  SelectTrigger,
  SelectValue,
} from '@/components/ui/select'
import { Alert, AlertDescription } from '@/components/ui/alert'
import type { DeviceEntry } from '@/lib/types'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  devices?: DeviceEntry[]
}

export function RateLimitForm({ config, onChange }: FormProps) {
  const maxTokens = (config.max_tokens as number) ?? 10
  const refillMs = (config.refill_ms as number) ?? 1000
  const key = (config.key as string) ?? 'device'

  function set(k: string, value: unknown) {
    onChange({ ...config, [k]: value })
  }

  return (
    <div className="space-y-5">
      <div className="space-y-1.5">
        <Label htmlFor="rl-max-tokens">Max tokens (burst size)</Label>
        <Input
          id="rl-max-tokens"
          type="number"
          value={maxTokens}
          min={1}
          onChange={(e) => set('max_tokens', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">
          Bucket capacity (burst size).
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="rl-refill-ms">Refill interval (ms)</Label>
        <Input
          id="rl-refill-ms"
          type="number"
          value={refillMs}
          min={1}
          onChange={(e) => set('refill_ms', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">
          One token added every N milliseconds.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="rl-key">Key</Label>
        <Select value={key} onValueChange={(v) => set('key', v)}>
          <SelectTrigger id="rl-key" className="w-40">
            <SelectValue />
          </SelectTrigger>
          <SelectContent>
            <SelectItem value="device">device</SelectItem>
            <SelectItem value="topic">topic</SelectItem>
          </SelectContent>
        </Select>
      </div>

      <Alert variant="info">
        <AlertDescription>
          Per-key bucketing is not yet implemented. Currently a single shared
          bucket is used per instance regardless of the key setting.
        </AlertDescription>
      </Alert>
    </div>
  )
}
