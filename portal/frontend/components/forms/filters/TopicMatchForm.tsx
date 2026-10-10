// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'
import { Switch } from '@/components/ui/switch'
import type { DeviceEntry } from '@/lib/types'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  devices?: DeviceEntry[]
}

export function TopicMatchForm({ config, onChange }: FormProps) {
  const pattern = (config.pattern as string) ?? ''
  const invert = (config.invert as boolean) ?? false

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  return (
    <div className="space-y-5">
      <div className="space-y-1.5">
        <Label htmlFor="topic-match-pattern">
          Pattern <span className="text-destructive">*</span>
        </Label>
        <Input
          id="topic-match-pattern"
          type="text"
          value={pattern}
          maxLength={64}
          placeholder="sensors/+/temperature"
          onChange={(e) => set('pattern', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          MQTT-style wildcard. Use + for one level, # for remaining levels.
        </p>
      </div>

      <div className="flex items-start gap-3">
        <Switch
          id="topic-match-invert"
          checked={invert}
          onCheckedChange={(v) => set('invert', v)}
        />
        <div className="space-y-1">
          <Label htmlFor="topic-match-invert" className="leading-none">
            Invert (blocklist mode)
          </Label>
          <p className="text-xs text-muted-foreground">
            If enabled, drop messages whose topic matches (blocklist mode).
          </p>
        </div>
      </div>
    </div>
  )
}
