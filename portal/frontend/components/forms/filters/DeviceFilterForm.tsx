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

const MAX_DEVICE_IDS = 8

export function DeviceFilterForm({ config, onChange, devices }: FormProps) {
  const deviceIds = (config.device_ids as string[]) ?? []
  const requireAuthenticated = (config.require_authenticated as boolean) ?? false
  const tagKey = (config.tag_key as string) ?? ''
  const tagValue = (config.tag_value as string) ?? ''

  const knownIds = React.useMemo(() => (devices ?? []).map((d) => d.id), [devices])
  const manualIds = React.useMemo(
    () => deviceIds.filter((id) => !knownIds.includes(id)),
    [deviceIds, knownIds]
  )
  const manualIdStr = manualIds.join(', ')

  // Local draft: only committed to config on blur so partial words don't consume slots
  const [manualDraft, setManualDraft] = React.useState(manualIdStr)
  const isManualFocused = React.useRef(false)

  // Sync draft when manual IDs change from outside (e.g. checkbox toggle truncates the list)
  React.useEffect(() => {
    if (!isManualFocused.current) {
      setManualDraft(manualIdStr)
    }
  }, [manualIdStr])

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  // Toggle a known device on/off
  function toggleDeviceId(id: string) {
    if (deviceIds.includes(id)) {
      set('device_ids', deviceIds.filter((d) => d !== id))
    } else if (deviceIds.length < MAX_DEVICE_IDS) {
      set('device_ids', [...deviceIds, id])
    }
  }

  // Commit the manual (non-known) portion of the ID list — called on blur
  function commitManualIds(raw: string) {
    const parsed = raw
      .split(',')
      .map((s) => s.trim())
      .filter(Boolean)
    const knownSelected = deviceIds.filter((id) => knownIds.includes(id))
    const combined = [...knownSelected, ...parsed].slice(0, MAX_DEVICE_IDS)
    set('device_ids', combined)
  }

  // Free-text input when no devices list is available
  function handleFreeTextIds(raw: string) {
    const ids = raw
      .split(',')
      .map((s) => s.trim())
      .filter(Boolean)
      .slice(0, MAX_DEVICE_IDS)
    set('device_ids', ids)
  }

  // remaining reflects committed slots only (checkbox + committed manual IDs combined)
  const remaining = MAX_DEVICE_IDS - deviceIds.length

  return (
    <div className="space-y-5">
      <div className="space-y-2">
        <Label>
          Allowed device IDs
          <span className="ml-1 text-xs text-muted-foreground font-normal">
            (max {MAX_DEVICE_IDS})
          </span>
        </Label>

        {devices && devices.length > 0 ? (
          <div className="space-y-2">
            <div className="rounded-md border border-input bg-background p-3 space-y-2 max-h-40 overflow-y-auto">
              {devices.map((d) => {
                const checked = deviceIds.includes(d.id)
                const disabled = !checked && deviceIds.length >= MAX_DEVICE_IDS
                return (
                  <label
                    key={d.id}
                    className={`flex items-center gap-2 cursor-pointer select-none ${
                      disabled ? 'opacity-40 cursor-not-allowed' : ''
                    }`}
                  >
                    <input
                      type="checkbox"
                      className="h-4 w-4 rounded border-input accent-primary"
                      checked={checked}
                      disabled={disabled}
                      onChange={() => toggleDeviceId(d.id)}
                    />
                    <span className="text-sm font-mono">{d.id}</span>
                    {d.label && (
                      <span className="text-xs text-muted-foreground">
                        — {d.label}
                      </span>
                    )}
                  </label>
                )
              })}
            </div>
            <div className="space-y-1">
              <Label className="text-xs text-muted-foreground font-normal">
                Add manually
                {remaining > 0
                  ? ` (${remaining} slot${remaining !== 1 ? 's' : ''} left)`
                  : ' (limit reached)'}
              </Label>
              <Input
                type="text"
                value={manualDraft}
                placeholder="device_c, device_d"
                disabled={remaining === 0 && manualIds.length === 0}
                onChange={(e) => setManualDraft(e.target.value)}
                onFocus={() => { isManualFocused.current = true }}
                onBlur={() => {
                  isManualFocused.current = false
                  commitManualIds(manualDraft)
                }}
              />
            </div>
          </div>
        ) : (
          <Input
            id="df-device-ids-text"
            type="text"
            value={deviceIds.join(', ')}
            placeholder="device_a, device_b"
            onChange={(e) => handleFreeTextIds(e.target.value)}
          />
        )}

        <p className="text-xs text-muted-foreground">
          Whitelist of device IDs. Leave empty to allow all devices.
        </p>
      </div>

      <div className="flex items-start gap-3">
        <Switch
          id="df-require-auth"
          checked={requireAuthenticated}
          onCheckedChange={(v) => set('require_authenticated', v)}
        />
        <div className="space-y-1">
          <Label htmlFor="df-require-auth" className="leading-none">
            Require authenticated
          </Label>
          <p className="text-xs text-muted-foreground">
            Drop messages from unauthenticated devices.
          </p>
        </div>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="df-tag-key">Tag key</Label>
        <Input
          id="df-tag-key"
          type="text"
          value={tagKey}
          placeholder="env"
          onChange={(e) => set('tag_key', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Required tag key in device registry. Leave empty to disable.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="df-tag-value">Tag value</Label>
        <Input
          id="df-tag-value"
          type="text"
          value={tagValue}
          placeholder="production"
          onChange={(e) => set('tag_value', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Required tag value. Leave empty to require only key presence.
        </p>
      </div>
    </div>
  )
}
