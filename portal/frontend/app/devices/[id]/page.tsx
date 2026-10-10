// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useEffect, useState } from 'react'
import { useParams, useRouter } from 'next/navigation'
import { ChevronRight, Loader2 } from 'lucide-react'
import { Button } from '@/components/ui/button'
import { DeviceForm } from '@/components/device/DeviceForm'
import { toast } from '@/components/ui/toast'
import { getDevices, updateDevice } from '@/lib/api'
import type { DeviceEntry } from '@/lib/types'

export default function EditDevicePage() {
  const params = useParams()
  const router = useRouter()
  const deviceId = decodeURIComponent(params.id as string)

  const [device, setDevice] = useState<DeviceEntry | null>(null)
  const [loading, setLoading] = useState(true)
  const [error, setError] = useState<string | null>(null)

  useEffect(() => {
    getDevices()
      .then((devs) => {
        const found = devs.find((d) => d.id === deviceId)
        if (!found) {
          setError(`Device "${deviceId}" not found.`)
        } else {
          setDevice(found)
        }
      })
      .catch((e: unknown) => {
        setError(e instanceof Error ? e.message : 'Failed to load device.')
      })
      .finally(() => setLoading(false))
  }, [deviceId])

  async function handleSave(updated: DeviceEntry) {
    await updateDevice(deviceId, updated)
    toast({ title: 'Device saved', variant: 'success' })
    router.push('/devices')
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
        <span className="font-mono font-medium text-foreground">{deviceId}</span>
      </div>

      <div>
        <h1 className="text-2xl font-bold tracking-tight">Edit Sensor</h1>
        <p className="text-sm text-muted-foreground mt-1">
          Update sensor authentication settings and tags.
        </p>
      </div>

      {loading ? (
        <div className="flex items-center gap-2 text-sm text-muted-foreground">
          <Loader2 className="h-4 w-4 animate-spin" />
          Loading…
        </div>
      ) : error ? (
        <div className="flex flex-col gap-4">
          <div className="rounded-lg border border-destructive/40 bg-destructive/10 px-5 py-4 text-sm text-destructive">
            {error}
          </div>
          <Button variant="outline" size="sm" onClick={() => router.push('/devices')} className="w-fit">
            Back to Sensors
          </Button>
        </div>
      ) : device ? (
        <DeviceForm initial={device} onSave={handleSave} isEditing />
      ) : null}
    </div>
  )
}
