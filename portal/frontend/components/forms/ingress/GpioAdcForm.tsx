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
import type { DeviceEntry } from '@/lib/types'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  devices?: DeviceEntry[]
}

export function GpioAdcForm({ config, onChange, devices }: FormProps) {
  const channel = (config.channel as number) ?? 0
  const unit = (config.unit as number) ?? 0
  const sampleMs = (config.sample_ms as number) ?? 1000
  const deviceId = (config.device_id as string) ?? 'adc_local'
  const field = (config.field as string) ?? 'raw'

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  return (
    <div className="space-y-5">
      <div className="space-y-1.5">
        <Label htmlFor="adc-channel">Channel</Label>
        <Input
          id="adc-channel"
          type="number"
          value={channel}
          min={0}
          max={4}
          onChange={(e) => set('channel', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">
          ADC channel index (0–4 on ESP32-C3).
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="adc-unit">Unit</Label>
        <Input
          id="adc-unit"
          type="number"
          value={unit}
          min={0}
          onChange={(e) => set('unit', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">ADC unit (0 = ADC1).</p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="adc-sample-ms">Sample interval (ms)</Label>
        <Input
          id="adc-sample-ms"
          type="number"
          value={sampleMs}
          min={1}
          onChange={(e) => set('sample_ms', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">
          Sampling period in milliseconds.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="adc-device-id">Device ID</Label>
        {(devices ?? []).length > 0 ? (
          <Select
            value={deviceId}
            onValueChange={(v) => set('device_id', v)}
          >
            <SelectTrigger id="adc-device-id" className="w-56">
              <SelectValue placeholder="Select device..." />
            </SelectTrigger>
            <SelectContent>
              {(devices ?? []).map((d) => (
                <SelectItem key={d.id} value={d.id}>
                  <span className="font-mono">{d.id}</span>
                  {d.label && (
                    <span className="ml-2 text-muted-foreground">{d.label}</span>
                  )}
                </SelectItem>
              ))}
            </SelectContent>
          </Select>
        ) : (
          <Input
            id="adc-device-id"
            type="text"
            value={deviceId}
            placeholder="adc_local"
            onChange={(e) => set('device_id', e.target.value)}
          />
        )}
        <p className="text-xs text-muted-foreground">
          Device ID stamped on each reading.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="adc-field">Field name</Label>
        <Input
          id="adc-field"
          type="text"
          value={field}
          placeholder="raw"
          onChange={(e) => set('field', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          JSON key for the ADC value in output payload.
        </p>
      </div>

      <div className="rounded-md border border-border bg-muted/40 px-4 py-3">
        <p className="text-xs text-muted-foreground font-medium mb-1">
          Output example
        </p>
        <code className="text-xs font-mono text-foreground">
          {`{ "raw": 2048, "device_id": "adc_local", "timestamp_ms": 12345 }`}
        </code>
      </div>
    </div>
  )
}
