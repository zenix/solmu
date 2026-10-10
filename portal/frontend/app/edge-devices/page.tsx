// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useEffect, useState } from 'react'
import Link from 'next/link'
import { useRouter } from 'next/navigation'
import {
  Server,
  Plus,
  Trash2,
  Loader2,
  Wifi,
  Usb,
  ChevronRight,
  ShieldCheck,
} from 'lucide-react'
import { Button } from '@/components/ui/button'
import { toast } from '@/components/ui/toast'
import { getEdgeDevices, deleteEdgeDevice } from '@/lib/api'
import type { EdgeDevice, PushEvent } from '@/lib/types'

function StatusBadge({ status }: { status: PushEvent['status'] }) {
  const map: Record<PushEvent['status'], { label: string; className: string }> = {
    pending:    { label: 'Pending',    className: 'bg-yellow-100 text-yellow-700' },
    sent:       { label: 'Sent',       className: 'bg-blue-100 text-blue-700' },
    ack_ok:     { label: 'ACK OK',     className: 'bg-green-100 text-green-700' },
    ack_failed: { label: 'ACK Failed', className: 'bg-destructive/10 text-destructive' },
    error:      { label: 'Error',      className: 'bg-destructive/10 text-destructive' },
  }
  const { label, className } = map[status] ?? { label: status, className: 'bg-muted text-muted-foreground' }
  return (
    <span className={`inline-flex items-center rounded-full px-2 py-0.5 text-xs font-medium ${className}`}>
      {label}
    </span>
  )
}

function formatDate(iso: string | null | undefined): string {
  if (!iso) return '\u2014'
  try { return new Date(iso).toLocaleString() } catch { return iso }
}

export default function EdgeDevicesPage() {
  const router = useRouter()
  const [devices, setDevices] = useState<EdgeDevice[]>([])
  const [loading, setLoading] = useState(true)
  const [deleting, setDeleting] = useState<string | null>(null)

  async function load() {
    setLoading(true)
    try {
      setDevices(await getEdgeDevices())
    } catch (e: unknown) {
      toast({
        title: 'Failed to load edge devices',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setLoading(false)
    }
  }

  useEffect(() => { load() }, [])

  async function handleDelete(id: string) {
    if (!confirm(`Delete edge device "${id}"? Deployment history for this device will be preserved.`)) return
    setDeleting(id)
    try {
      await deleteEdgeDevice(id)
      toast({ title: `Edge device "${id}" deleted`, variant: 'default' })
      setDevices((prev) => prev.filter((d) => d.id !== id))
    } catch (e: unknown) {
      toast({
        title: 'Delete failed',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setDeleting(null)
    }
  }

  return (
    <div className="flex flex-col gap-6">
      {/* Header */}
      <div className="flex items-center justify-between">
        <div>
          <h1 className="text-2xl font-bold tracking-tight">Gateways</h1>
          <p className="text-sm text-muted-foreground mt-0.5">
            Physical ESP32 / gateway hardware where configurations are deployed.
          </p>
        </div>
        <Button asChild>
          <Link href="/edge-devices/new">
            <Plus className="h-4 w-4 mr-2" />
            Add Gateway
          </Link>
        </Button>
      </div>

      {/* Table */}
      {loading ? (
        <div className="flex items-center justify-center py-16 text-muted-foreground">
          <Loader2 className="h-6 w-6 animate-spin mr-3" />
          Loading gateways…
        </div>
      ) : devices.length === 0 ? (
        <div className="flex flex-col items-center justify-center rounded-lg border border-dashed border-border py-16 gap-3 text-muted-foreground">
          <Server className="h-10 w-10 opacity-30" />
          <p className="text-sm">No gateways yet.</p>
          <Button asChild variant="outline" size="sm">
            <Link href="/edge-devices/new">
              <Plus className="h-3.5 w-3.5 mr-1.5" />
              Add your first gateway
            </Link>
          </Button>
        </div>
      ) : (
        <div className="rounded-lg border border-border overflow-hidden">
          <table className="w-full text-sm">
            <thead className="bg-muted/50 border-b border-border">
              <tr>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">ID</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Label</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Description</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Last Deploy</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Status</th>
                <th className="px-4 py-3" />
              </tr>
            </thead>
            <tbody>
              {devices.map((d, i) => (
                <tr
                  key={d.id}
                  className={`border-b border-border last:border-0 hover:bg-muted/30 transition-colors ${
                    i % 2 === 0 ? '' : 'bg-muted/10'
                  }`}
                >
                  <td className="px-4 py-3 font-mono font-semibold">
                    <div className="flex items-center gap-1.5">
                      <button
                        className="hover:underline text-left"
                        onClick={() => router.push(`/edge-devices/${encodeURIComponent(d.id)}`)}
                      >
                        {d.id}
                      </button>
                      {d.hmac_key_configured && (
                        <span title="HMAC key configured"><ShieldCheck className="h-3.5 w-3.5 text-green-500 shrink-0" /></span>
                      )}
                    </div>
                  </td>
                  <td className="px-4 py-3 text-muted-foreground">{d.label ?? '—'}</td>
                  <td className="px-4 py-3 text-muted-foreground max-w-[200px] truncate">
                    {d.description ?? '—'}
                  </td>
                  <td className="px-4 py-3 text-xs text-muted-foreground">
                    {d.last_push ? (
                      <div className="flex items-center gap-1.5">
                        {d.last_push.push_method === 'mqtt' ? (
                          <Wifi className="h-3.5 w-3.5 text-blue-500 shrink-0" />
                        ) : (
                          <Usb className="h-3.5 w-3.5 text-purple-500 shrink-0" />
                        )}
                        <span>v{d.last_push.config_version}</span>
                        <span className="text-muted-foreground/60">
                          {formatDate(d.last_push.pushed_at)}
                        </span>
                      </div>
                    ) : (
                      <span className="italic">Never deployed</span>
                    )}
                  </td>
                  <td className="px-4 py-3">
                    {d.last_push ? <StatusBadge status={d.last_push.status} /> : null}
                  </td>
                  <td className="px-4 py-3">
                    <div className="flex items-center gap-1 justify-end">
                      <Button
                        variant="ghost"
                        size="sm"
                        onClick={() => router.push(`/edge-devices/${encodeURIComponent(d.id)}`)}
                        className="h-8 w-8 p-0"
                        title="View details"
                      >
                        <ChevronRight className="h-4 w-4" />
                      </Button>
                      <Button
                        variant="ghost"
                        size="sm"
                        onClick={() => handleDelete(d.id)}
                        disabled={deleting === d.id}
                        className="h-8 w-8 p-0 text-muted-foreground hover:text-destructive"
                        title="Delete"
                      >
                        {deleting === d.id ? (
                          <Loader2 className="h-4 w-4 animate-spin" />
                        ) : (
                          <Trash2 className="h-4 w-4" />
                        )}
                      </Button>
                    </div>
                  </td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>
      )}
    </div>
  )
}
