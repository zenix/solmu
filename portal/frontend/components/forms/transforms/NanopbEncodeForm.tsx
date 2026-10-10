// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'
import { Alert, AlertDescription } from '@/components/ui/alert'
import type { DeviceEntry } from '@/lib/types'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  devices?: DeviceEntry[]
}

export function NanopbEncodeForm({ config, onChange }: FormProps) {
  const proto = (config.proto as string) ?? ''

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  return (
    <div className="space-y-5">
      <Alert variant="info">
        <AlertDescription>
          Use before egress targets that prefer binary (e.g. TCP Send).
        </AlertDescription>
      </Alert>

      <div className="space-y-1.5">
        <Label htmlFor="npb-proto">Protocol / schema name</Label>
        <Input
          id="npb-proto"
          type="text"
          value={proto}
          placeholder="sensor_reading"
          onChange={(e) => set('proto', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Protocol/schema name. Informational only, logged at init.
        </p>
      </div>
    </div>
  )
}
