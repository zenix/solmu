// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useState } from 'react'
import { Loader2 } from 'lucide-react'
import { Button } from '@/components/ui/button'
import { Input } from '@/components/ui/input'
import { Label } from '@/components/ui/label'
import {
  Dialog,
  DialogContent,
  DialogHeader,
  DialogTitle,
  DialogDescription,
  DialogFooter,
} from '@/components/ui/dialog'
import { toast } from '@/components/ui/toast'
import { addDevice } from '@/lib/api'
import type { DeviceEntry } from '@/lib/types'

interface QuickCreateSensorProps {
  open: boolean
  onOpenChange: (open: boolean) => void
  existingIds: Set<string>
  onCreated: (device: DeviceEntry) => void
}

export function QuickCreateSensor({ open, onOpenChange, existingIds, onCreated }: QuickCreateSensorProps) {
  const [id, setId] = useState('')
  const [label, setLabel] = useState('')
  const [saving, setSaving] = useState(false)
  const [error, setError] = useState<string | null>(null)

  async function handleCreate() {
    const trimmedId = id.trim()
    if (!trimmedId) {
      setError('Sensor ID is required.')
      return
    }
    if (existingIds.has(trimmedId)) {
      setError('A sensor with this ID already exists.')
      return
    }
    setError(null)
    setSaving(true)
    try {
      const device: DeviceEntry = {
        id: trimmedId,
        label: label.trim() || undefined,
        tags: {},
        stages: [],
      }
      await addDevice(device)
      toast({ title: `Sensor "${trimmedId}" created`, variant: 'default' })
      onCreated(device)
      setId('')
      setLabel('')
      onOpenChange(false)
    } catch (e: unknown) {
      toast({
        title: 'Create failed',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setSaving(false)
    }
  }

  return (
    <Dialog open={open} onOpenChange={onOpenChange}>
      <DialogContent className="max-w-md">
        <DialogHeader>
          <DialogTitle>Quick Create Sensor</DialogTitle>
          <DialogDescription>
            Create a new sensor identity without leaving this page.
          </DialogDescription>
        </DialogHeader>

        <div className="flex flex-col gap-4 py-2">
          <div className="flex flex-col gap-1.5">
            <Label htmlFor="qc-sensor-id">
              Sensor ID <span className="text-destructive">*</span>
            </Label>
            <Input
              id="qc-sensor-id"
              value={id}
              onChange={(e) => { setId(e.target.value); setError(null) }}
              placeholder="e.g. temp-sensor-01"
              className={error ? 'border-destructive' : ''}
              autoFocus
            />
            {error && <p className="text-xs text-destructive">{error}</p>}
          </div>

          <div className="flex flex-col gap-1.5">
            <Label htmlFor="qc-sensor-label">
              Label <span className="text-xs text-muted-foreground">(optional)</span>
            </Label>
            <Input
              id="qc-sensor-label"
              value={label}
              onChange={(e) => setLabel(e.target.value)}
              placeholder="e.g. Temperature Sensor"
            />
          </div>
        </div>

        <DialogFooter>
          <Button variant="outline" onClick={() => onOpenChange(false)} disabled={saving}>
            Cancel
          </Button>
          <Button onClick={handleCreate} disabled={saving || !id.trim()}>
            {saving && <Loader2 className="h-4 w-4 mr-2 animate-spin" />}
            Create Sensor
          </Button>
        </DialogFooter>
      </DialogContent>
    </Dialog>
  )
}
