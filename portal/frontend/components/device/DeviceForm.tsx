// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useState } from 'react'
import { Loader2 } from 'lucide-react'
import { Button } from '@/components/ui/button'
import { Input } from '@/components/ui/input'
import { Label } from '@/components/ui/label'
import { TagEditor, tagsToRecord, recordToTags, type TagRow } from '@/components/device/TagEditor'
import { validateDeviceId } from '@/lib/validators'
import type { DeviceEntry } from '@/lib/types'

interface DeviceFormProps {
  initial?: DeviceEntry
  existingIds?: string[]
  onSave: (device: DeviceEntry) => Promise<void>
  isEditing?: boolean
}

export function DeviceForm({ initial, existingIds = [], onSave, isEditing = false }: DeviceFormProps) {
  const [id, setId] = useState(initial?.id ?? '')
  const [label, setLabel] = useState(initial?.label ?? '')
  const [hwAddr, setHwAddr] = useState(initial?.hw_addr ?? '')
  const [tags, setTags] = useState<TagRow[]>(recordToTags(initial?.tags))
  const [saving, setSaving] = useState(false)
  const [errors, setErrors] = useState<Record<string, string>>({})

  function validate(): boolean {
    const errs: Record<string, string> = {}

    if (!isEditing) {
      const idErr = validateDeviceId(id)
      if (idErr) {
        errs.id = idErr
      } else if (existingIds.includes(id)) {
        errs.id = `A device with ID "${id}" already exists.`
      }
    }

    if (label.length > 47) {
      errs.label = 'Label must be 47 characters or fewer.'
    }

    if (hwAddr.trim() && !/^([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}$/.test(hwAddr.trim())) {
      errs.hw_addr = 'Must be a valid MAC address (e.g. AA:BB:CC:DD:EE:FF).'
    }

    setErrors(errs)
    return Object.keys(errs).length === 0
  }

  async function handleSubmit(e: React.FormEvent) {
    e.preventDefault()
    if (!validate()) return

    const device: DeviceEntry = {
      id: isEditing ? (initial?.id ?? id) : id,
      ...(label.trim() ? { label: label.trim() } : {}),
      ...(hwAddr.trim() ? { hw_addr: hwAddr.trim().toUpperCase() } : {}),
    }

    const tagRecord = tagsToRecord(tags)
    if (Object.keys(tagRecord).length > 0) {
      device.tags = tagRecord
    }

    setSaving(true)
    try {
      await onSave(device)
    } finally {
      setSaving(false)
    }
  }

  return (
    <form onSubmit={handleSubmit} className="flex flex-col gap-6 max-w-xl">
      {/* ID */}
      <div className="flex flex-col gap-1.5">
        <Label htmlFor="device-id">
          Device ID <span className="text-destructive">*</span>
        </Label>
        <Input
          id="device-id"
          value={id}
          onChange={(e) => setId(e.target.value)}
          placeholder="my_device_01"
          maxLength={31}
          disabled={isEditing || saving}
          className={errors.id ? 'border-destructive' : ''}
        />
        {errors.id && <p className="text-xs text-destructive">{errors.id}</p>}
        <p className="text-xs text-muted-foreground">
          Up to 31 characters. Letters, digits, underscores, and hyphens only.
          {isEditing && ' (Cannot be changed after creation.)'}
        </p>
      </div>

      {/* Label */}
      <div className="flex flex-col gap-1.5">
        <Label htmlFor="device-label">Label (optional)</Label>
        <Input
          id="device-label"
          value={label}
          onChange={(e) => setLabel(e.target.value)}
          placeholder="Human-readable name"
          maxLength={47}
          disabled={saving}
          className={errors.label ? 'border-destructive' : ''}
        />
        {errors.label && <p className="text-xs text-destructive">{errors.label}</p>}
        <p className="text-xs text-muted-foreground">Up to 47 characters.</p>
      </div>

      {/* Hardware Address */}
      <div className="flex flex-col gap-1.5">
        <Label htmlFor="device-hw-addr">Hardware Address (optional)</Label>
        <Input
          id="device-hw-addr"
          value={hwAddr}
          onChange={(e) => setHwAddr(e.target.value)}
          placeholder="AA:BB:CC:DD:EE:FF"
          maxLength={17}
          disabled={saving}
          className={errors.hw_addr ? 'border-destructive' : ''}
        />
        {errors.hw_addr && <p className="text-xs text-destructive">{errors.hw_addr}</p>}
        <p className="text-xs text-muted-foreground">
          BLE MAC address. When set, BLE scan will automatically map this address to the device.
        </p>
      </div>

      {/* Tags */}
      <div className="flex flex-col gap-2">
        <Label>Tags (key-value pairs)</Label>
        <TagEditor tags={tags} onChange={setTags} disabled={saving} />
      </div>

      {/* Submit */}
      <div className="flex gap-3 pt-2">
        <Button type="submit" disabled={saving}>
          {saving && <Loader2 className="h-4 w-4 mr-2 animate-spin" />}
          {isEditing ? 'Save Changes' : 'Create Device'}
        </Button>
      </div>
    </form>
  )
}
