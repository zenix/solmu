// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'
import { Switch } from '@/components/ui/switch'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
}

/** Supported BLE device types — maps to firmware decoder dispatch table in ble_decoders.c */
const BLE_DEVICE_TYPES: { id: number; label: string; description: string }[] = [
  { id: 1177, label: 'RuuviTag', description: 'Ruuvi Innovations — temperature, humidity, pressure, acceleration' },
  // Add new decoder entries here as they are added to firmware
]

export function BleScanForm({ config, onChange }: FormProps) {
  const scanIntervalMs = (config.scan_interval_ms as number) ?? 100
  const scanWindowMs = (config.scan_window_ms as number) ?? 50
  const scanDurationMs = (config.scan_duration_ms as number) ?? 0
  const activeScan = (config.active_scan as boolean) ?? false
  const filterDuplicates = (config.filter_duplicates as boolean) ?? true
  const minRssi = (config.min_rssi as number) ?? -80
  const manufacturerIds = (config.manufacturer_ids as number[]) ?? [1177]

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  function toggleDeviceType(companyId: number, enabled: boolean) {
    const ids = enabled
      ? [...manufacturerIds, companyId]
      : manufacturerIds.filter((id) => id !== companyId)
    set('manufacturer_ids', ids)
  }

  return (
    <div className="space-y-5">
      {/* ---- Scan Timing ---- */}
      <p className="text-sm font-medium text-muted-foreground">Scan Timing</p>

      <div className="space-y-1.5">
        <Label htmlFor="ble-scan-interval">Scan interval (ms)</Label>
        <Input
          id="ble-scan-interval"
          type="number"
          value={scanIntervalMs}
          min={10}
          onChange={(e) => set('scan_interval_ms', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">
          Time between scan cycles in milliseconds.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="ble-scan-window">Scan window (ms)</Label>
        <Input
          id="ble-scan-window"
          type="number"
          value={scanWindowMs}
          min={10}
          onChange={(e) => set('scan_window_ms', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">
          Active listening window within each scan interval.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="ble-scan-duration">Scan duration (ms)</Label>
        <Input
          id="ble-scan-duration"
          type="number"
          value={scanDurationMs}
          min={0}
          onChange={(e) => set('scan_duration_ms', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">
          Total scan duration. 0 = continuous scanning.
        </p>
      </div>

      {/* ---- Scan Options ---- */}
      <p className="text-sm font-medium text-muted-foreground">Scan Options</p>

      <div className="flex items-start gap-3">
        <Switch
          id="ble-active-scan"
          checked={activeScan}
          onCheckedChange={(v) => set('active_scan', v)}
        />
        <div className="space-y-1">
          <Label htmlFor="ble-active-scan" className="leading-none">
            Active scan
          </Label>
          <p className="text-xs text-muted-foreground">
            Send scan requests to get additional data from advertisers.
          </p>
        </div>
      </div>

      <div className="flex items-start gap-3">
        <Switch
          id="ble-filter-duplicates"
          checked={filterDuplicates}
          onCheckedChange={(v) => set('filter_duplicates', v)}
        />
        <div className="space-y-1">
          <Label htmlFor="ble-filter-duplicates" className="leading-none">
            Filter duplicates
          </Label>
          <p className="text-xs text-muted-foreground">
            Suppress repeated advertisements from the same device within a scan cycle.
          </p>
        </div>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="ble-min-rssi">Minimum RSSI</Label>
        <Input
          id="ble-min-rssi"
          type="number"
          value={minRssi}
          min={-127}
          max={0}
          onChange={(e) => set('min_rssi', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">
          Ignore advertisements weaker than this (dBm). 0 = no filter.
        </p>
      </div>

      {/* ---- Device Types ---- */}
      <p className="text-sm font-medium text-muted-foreground">
        Device Types
      </p>

      {BLE_DEVICE_TYPES.map((dt) => (
        <div key={dt.id} className="flex items-start gap-3">
          <Switch
            id={`ble-dtype-${dt.id}`}
            checked={manufacturerIds.includes(dt.id)}
            onCheckedChange={(v) => toggleDeviceType(dt.id, !!v)}
          />
          <div className="space-y-1">
            <Label htmlFor={`ble-dtype-${dt.id}`} className="leading-none">
              {dt.label}
            </Label>
            <p className="text-xs text-muted-foreground">
              {dt.description}
            </p>
          </div>
        </div>
      ))}

      {/* ---- Device Mapping Info ---- */}
      <div className="rounded-md border border-border bg-muted/40 px-4 py-3">
        <p className="text-sm text-muted-foreground">
          BLE devices are configured in the <span className="font-medium text-foreground">Devices</span> section
          using the <span className="font-medium text-foreground">Hardware Address</span> field.
          The BLE scanner automatically maps MAC addresses to device IDs from the device registry.
        </p>
      </div>

      {/* ---- Output Example ---- */}
      <div className="rounded-md border border-border bg-muted/40 px-4 py-3">
        <p className="text-xs text-muted-foreground font-medium mb-1">
          Output example
        </p>
        <code className="text-xs font-mono text-foreground">
          {`{"type":"ruuvitag","format":5,"temperature":24.30,"humidity":53.49,"pressure":100861,"battery_mv":2977,"device_id":"ruuvi_kitchen","rssi":-67}`}
        </code>
      </div>
    </div>
  )
}
