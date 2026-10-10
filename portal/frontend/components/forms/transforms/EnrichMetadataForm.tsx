// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Switch } from '@/components/ui/switch'
import type { DeviceEntry } from '@/lib/types'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  devices?: DeviceEntry[]
}

export function EnrichMetadataForm({ config, onChange }: FormProps) {
  const injectDeviceId = config.device_id !== undefined ? (config.device_id as boolean) : true
  const injectTimestamp = config.timestamp !== undefined ? (config.timestamp as boolean) : true
  const injectTopic = (config.topic as boolean) ?? false
  const injectTags = (config.tags as boolean) ?? false

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  const fields: { key: string; label: string; checked: boolean; help: string }[] = [
    {
      key: 'device_id',
      label: 'Inject device_id',
      checked: injectDeviceId,
      help: 'Injects device_id field from message envelope.',
    },
    {
      key: 'timestamp',
      label: 'Inject timestamp',
      checked: injectTimestamp,
      help: 'Injects timestamp_ms (ms since boot).',
    },
    {
      key: 'topic',
      label: 'Inject topic',
      checked: injectTopic,
      help: 'Injects topic field.',
    },
    {
      key: 'tags',
      label: 'Inject tags',
      checked: injectTags,
      help: 'Injects tags object from device registry entry.',
    },
  ]

  return (
    <div className="space-y-5">
      {fields.map(({ key, label, checked, help }) => (
        <div key={key} className="flex items-start gap-3">
          <Switch
            id={`em-${key}`}
            checked={checked}
            onCheckedChange={(v) => set(key, v)}
          />
          <div className="space-y-1">
            <Label htmlFor={`em-${key}`} className="leading-none">
              {label}
            </Label>
            <p className="text-xs text-muted-foreground">{help}</p>
          </div>
        </div>
      ))}
    </div>
  )
}
