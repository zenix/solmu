// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React from 'react'
import { Label } from '@/components/ui/label'
import {
  Select,
  SelectContent,
  SelectItem,
  SelectTrigger,
  SelectValue,
} from '@/components/ui/select'
import type { EdgeDevice } from '@/lib/types'

interface EdgeDeviceSelectorProps {
  edgeDevices: EdgeDevice[]
  edgeDeviceId: string
  onChange: (id: string) => void
}

export function EdgeDeviceSelector({ edgeDevices, edgeDeviceId, onChange }: EdgeDeviceSelectorProps) {
  if (edgeDevices.length === 0) return null
  const dev = edgeDevices.find((d) => d.id === edgeDeviceId)
  const lp  = dev?.last_push
  return (
    <div className="flex flex-col gap-1.5">
      <Label>Target Gateway</Label>
      <Select
        value={edgeDeviceId || '__none__'}
        onValueChange={(v) => onChange(v === '__none__' ? '' : v)}
      >
        <SelectTrigger>
          <SelectValue placeholder="— None (untracked) —" />
        </SelectTrigger>
        <SelectContent>
          <SelectItem value="__none__">— None (untracked) —</SelectItem>
          {edgeDevices.map((d) => (
            <SelectItem key={d.id} value={d.id}>
              {d.label ? `${d.id} — ${d.label}` : d.id}
            </SelectItem>
          ))}
        </SelectContent>
      </Select>
      {edgeDeviceId && lp && (
        <p className="text-xs text-muted-foreground">
          Currently on <span className="font-mono">v{lp.config_version}</span> — {lp.status}
        </p>
      )}
      {edgeDeviceId && !lp && (
        <p className="text-xs text-muted-foreground italic">Never deployed to this gateway.</p>
      )}
    </div>
  )
}
