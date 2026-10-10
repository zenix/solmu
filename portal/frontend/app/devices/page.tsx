// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useEffect, useState } from 'react'
import Link from 'next/link'
import { useRouter } from 'next/navigation'
import { Plus, Pencil, Trash2, Cpu, Loader2 } from 'lucide-react'
import { Button } from '@/components/ui/button'
import {
  Dialog,
  DialogContent,
  DialogHeader,
  DialogTitle,
  DialogDescription,
  DialogFooter,
} from '@/components/ui/dialog'
import { toast } from '@/components/ui/toast'
import { getDevices, deleteDevice } from '@/lib/api'
import { LIMITS } from '@/lib/validators'
import type { DeviceEntry } from '@/lib/types'

export default function DevicesPage() {
  const router = useRouter()
  const [devices, setDevices] = useState<DeviceEntry[]>([])
  const [loading, setLoading] = useState(true)
  const [error, setError] = useState<string | null>(null)
  const [deleteTarget, setDeleteTarget] = useState<DeviceEntry | null>(null)
  const [deleting, setDeleting] = useState(false)

  async function load() {
    setLoading(true)
    setError(null)
    try {
      setDevices(await getDevices())
    } catch (e: unknown) {
      setError(e instanceof Error ? e.message : 'Failed to load devices.')
    } finally {
      setLoading(false)
    }
  }

  useEffect(() => {
    load()
  }, [])

  async function handleDelete() {
    if (!deleteTarget) return
    setDeleting(true)
    try {
      await deleteDevice(deleteTarget.id)
      toast({ title: 'Device deleted', variant: 'default' })
      setDeleteTarget(null)
      await load()
    } catch (e: unknown) {
      toast({
        title: 'Delete failed',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setDeleting(false)
    }
  }

  return (
    <div className="flex flex-col gap-6">
      {/* Header */}
      <div className="flex items-center justify-between">
        <div>
          <h1 className="text-2xl font-bold tracking-tight">Sensors</h1>
          <p className="text-sm text-muted-foreground mt-1">
            Logical data source identities — assign to pipelines in a Configuration to include them in deployments.
          </p>
        </div>
        <Button
          onClick={() => router.push('/devices/new')}
          disabled={devices.length >= LIMITS.MAX_DEVICES}
        >
          <Plus className="h-4 w-4 mr-2" />
          Add Sensor
        </Button>
      </div>

      {/* Content */}
      {loading ? (
        <div className="flex items-center justify-center py-16 text-muted-foreground">
          <Loader2 className="h-6 w-6 animate-spin mr-3" />
          Loading sensors…
        </div>
      ) : error ? (
        <div className="rounded-lg border border-destructive/40 bg-destructive/10 px-5 py-4 text-sm text-destructive">
          {error}
          <button className="ml-4 underline hover:no-underline" onClick={load}>
            Retry
          </button>
        </div>
      ) : devices.length === 0 ? (
        <div className="flex flex-col items-center justify-center gap-4 rounded-lg border border-dashed border-border py-20 text-center">
          <Cpu className="h-10 w-10 text-muted-foreground/40" />
          <div>
            <p className="text-sm font-medium text-muted-foreground">No sensors registered</p>
            <p className="text-xs text-muted-foreground/70 mt-1">
              Add your first sensor to start managing data source identities and routing.
            </p>
          </div>
          <Link href="/devices/new">
            <Button variant="outline" size="sm">
              <Plus className="h-4 w-4 mr-2" />
              Add Sensor
            </Button>
          </Link>
        </div>
      ) : (
        <div className="rounded-lg border border-border overflow-hidden">
          <table className="w-full text-sm">
            <thead className="bg-muted/50 border-b border-border">
              <tr>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">ID</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Label</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">HW Address</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Tags</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Stages</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Used by</th>
                <th className="text-right px-4 py-3 font-medium text-muted-foreground">Actions</th>
              </tr>
            </thead>
            <tbody>
              {devices.map((d, i) => {
                const tagCount = d.tags ? Object.keys(d.tags).length : 0
                const stageCount = d.stages?.length ?? 0

                return (
                  <tr
                    key={d.id}
                    className={`border-b border-border last:border-0 hover:bg-muted/30 transition-colors ${
                      i % 2 === 0 ? '' : 'bg-muted/10'
                    }`}
                  >
                    <td className="px-4 py-3">
                      <span className="font-mono font-semibold">{d.id}</span>
                    </td>
                    <td className="px-4 py-3 text-muted-foreground">
                      {d.label ?? <span className="italic text-muted-foreground/50">—</span>}
                    </td>
                    <td className="px-4 py-3">
                      {d.hw_addr ? (
                        <span className="font-mono text-xs">{d.hw_addr}</span>
                      ) : (
                        <span className="italic text-muted-foreground/50">—</span>
                      )}
                    </td>
                    <td className="px-4 py-3">
                      <span className="text-xs font-mono">{tagCount}</span>
                    </td>
                    <td className="px-4 py-3">
                      <span className="text-xs font-mono">{stageCount}</span>
                    </td>
                    <td className="px-4 py-3">
                      {(d.referenced_by?.length ?? 0) > 0 ? (
                        <div className="flex flex-wrap gap-1">
                          {d.referenced_by!.map((name) => (
                            <span
                              key={name}
                              className="inline-flex items-center rounded-full bg-primary/10 text-primary px-2 py-0.5 text-xs font-medium"
                            >
                              {name}
                            </span>
                          ))}
                        </div>
                      ) : (
                        <span className="text-xs text-muted-foreground/50 italic">unused</span>
                      )}
                    </td>
                    <td className="px-4 py-3">
                      <div className="flex items-center justify-end gap-1">
                        <Link href={`/devices/${encodeURIComponent(d.id)}`}>
                          <Button variant="ghost" size="sm" className="h-8 px-2">
                            <Pencil className="h-3.5 w-3.5" />
                            <span className="ml-1.5 hidden sm:inline">Edit</span>
                          </Button>
                        </Link>
                        <Button
                          variant="ghost"
                          size="sm"
                          className="h-8 px-2 text-muted-foreground hover:text-destructive"
                          onClick={() => setDeleteTarget(d)}
                        >
                          <Trash2 className="h-3.5 w-3.5" />
                          <span className="ml-1.5 hidden sm:inline">Delete</span>
                        </Button>
                      </div>
                    </td>
                  </tr>
                )
              })}
            </tbody>
          </table>
        </div>
      )}

      {/* Delete confirmation dialog */}
      <Dialog open={!!deleteTarget} onOpenChange={(open) => !open && setDeleteTarget(null)}>
        <DialogContent>
          <DialogHeader>
            <DialogTitle>Delete Device</DialogTitle>
            <DialogDescription>
              Are you sure you want to delete device{' '}
              <span className="font-mono font-semibold">{deleteTarget?.id}</span>? This action
              cannot be undone.
            </DialogDescription>
          </DialogHeader>
          <DialogFooter>
            <Button variant="outline" onClick={() => setDeleteTarget(null)} disabled={deleting}>
              Cancel
            </Button>
            <Button variant="destructive" onClick={handleDelete} disabled={deleting}>
              {deleting && <Loader2 className="h-4 w-4 mr-2 animate-spin" />}
              Delete
            </Button>
          </DialogFooter>
        </DialogContent>
      </Dialog>
    </div>
  )
}
