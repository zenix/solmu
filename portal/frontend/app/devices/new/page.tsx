// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useEffect, useState } from 'react'
import { useRouter } from 'next/navigation'
import { ChevronRight, Loader2 } from 'lucide-react'
import { Button } from '@/components/ui/button'
import { DeviceForm } from '@/components/device/DeviceForm'
import { toast } from '@/components/ui/toast'
import { addDevice, getDevices } from '@/lib/api'
import { LIMITS } from '@/lib/validators'
import type { DeviceEntry } from '@/lib/types'

export default function NewDevicePage() {
  const router = useRouter()
  const [existingIds, setExistingIds] = useState<string[]>([])
  const [loadingIds, setLoadingIds] = useState(true)
  const [atLimit, setAtLimit] = useState(false)

  useEffect(() => {
    getDevices()
      .then((devs) => {
        setExistingIds(devs.map((d) => d.id))
        setAtLimit(devs.length >= LIMITS.MAX_DEVICES)
      })
      .catch(() => {})
      .finally(() => setLoadingIds(false))
  }, [])

  async function handleSave(device: DeviceEntry) {
    await addDevice(device)
    toast({ title: 'Device created', variant: 'default' })
    router.push(`/devices/${encodeURIComponent(device.id)}`)
  }

  return (
    <div className="flex flex-col gap-6">
      {/* Breadcrumb */}
      <div className="flex items-center gap-2 text-sm text-muted-foreground">
        <button
          className="hover:text-foreground transition-colors"
          onClick={() => router.push('/devices')}
        >
          Sensors
        </button>
        <ChevronRight className="h-4 w-4 opacity-50" />
        <span className="text-foreground font-medium">New Sensor</span>
      </div>

      <div>
        <h1 className="text-2xl font-bold tracking-tight">Add Sensor</h1>
        <p className="text-sm text-muted-foreground mt-1">
          Register a new logical data source identity with authentication settings.
        </p>
      </div>

      {loadingIds ? (
        <div className="flex items-center gap-2 text-sm text-muted-foreground">
          <Loader2 className="h-4 w-4 animate-spin" />
          Loading…
        </div>
      ) : atLimit ? (
        <div className="rounded-lg border border-destructive/40 bg-destructive/10 px-5 py-4 text-sm text-destructive">
          Sensor limit reached ({LIMITS.MAX_DEVICES}). Delete an existing sensor before adding a
          new one.
          <Button
            variant="outline"
            size="sm"
            className="ml-4"
            onClick={() => router.push('/devices')}
          >
            Back to Sensors
          </Button>
        </div>
      ) : (
        <DeviceForm existingIds={existingIds} onSave={handleSave} />
      )}
    </div>
  )
}
