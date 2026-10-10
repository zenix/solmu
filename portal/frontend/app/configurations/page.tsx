// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useEffect, useState } from 'react'
import Link from 'next/link'
import { useRouter } from 'next/navigation'
import { Plus, Pencil, Trash2, Layers, Loader2 } from 'lucide-react'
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
import { listConfigurations, deleteConfiguration } from '@/lib/api'
import type { NamedConfiguration } from '@/lib/types'

function formatDate(iso: string | null | undefined): string {
  if (!iso) return '\u2014'
  try { return new Date(iso).toLocaleString() } catch { return iso }
}

export default function ConfigurationsPage() {
  const router = useRouter()
  const [configs, setConfigs]           = useState<NamedConfiguration[]>([])
  const [loading, setLoading]           = useState(true)
  const [error, setError]               = useState<string | null>(null)
  const [deleteTarget, setDeleteTarget] = useState<NamedConfiguration | null>(null)
  const [deleting, setDeleting]         = useState(false)

  async function load() {
    setLoading(true)
    setError(null)
    try {
      setConfigs(await listConfigurations())
    } catch (e: unknown) {
      setError(e instanceof Error ? e.message : 'Failed to load configurations.')
    } finally {
      setLoading(false)
    }
  }

  useEffect(() => { load() }, [])

  async function handleDelete() {
    if (!deleteTarget) return
    setDeleting(true)
    try {
      await deleteConfiguration(deleteTarget.id)
      toast({ title: `Configuration "${deleteTarget.name}" deleted`, variant: 'default' })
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
          <h1 className="text-2xl font-bold tracking-tight">Configurations</h1>
          <p className="text-sm text-muted-foreground mt-1">
            Manage named configurations — each combines devices and pipelines from the global pool.
          </p>
        </div>
        <Button onClick={() => router.push('/configurations/new')}>
          <Plus className="h-4 w-4 mr-2" />
          New Configuration
        </Button>
      </div>

      {/* Content */}
      {loading ? (
        <div className="flex items-center justify-center py-16 text-muted-foreground">
          <Loader2 className="h-6 w-6 animate-spin mr-3" />
          Loading configurations…
        </div>
      ) : error ? (
        <div className="rounded-lg border border-destructive/40 bg-destructive/10 px-5 py-4 text-sm text-destructive">
          {error}
          <button className="ml-4 underline hover:no-underline" onClick={load}>Retry</button>
        </div>
      ) : configs.length === 0 ? (
        <div className="flex flex-col items-center justify-center gap-4 rounded-lg border border-dashed border-border py-20 text-center">
          <Layers className="h-10 w-10 text-muted-foreground/40" />
          <div>
            <p className="text-sm font-medium text-muted-foreground">No configurations yet</p>
            <p className="text-xs text-muted-foreground/70 mt-1">
              Create a configuration to compose devices and pipelines for deployment.
            </p>
          </div>
          <Button variant="outline" size="sm" onClick={() => router.push('/configurations/new')}>
            <Plus className="h-4 w-4 mr-2" />
            New Configuration
          </Button>
        </div>
      ) : (
        <div className="rounded-lg border border-border overflow-hidden">
          <table className="w-full text-sm">
            <thead className="bg-muted/50 border-b border-border">
              <tr>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Name</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Devices</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Pipelines</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Latest Version</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Last Updated</th>
                <th className="text-right px-4 py-3 font-medium text-muted-foreground">Actions</th>
              </tr>
            </thead>
            <tbody>
              {configs.map((c, i) => (
                <tr
                  key={c.id}
                  className={`border-b border-border last:border-0 hover:bg-muted/30 transition-colors ${
                    i % 2 === 0 ? '' : 'bg-muted/10'
                  }`}
                >
                  <td className="px-4 py-3">
                    <div className="flex flex-col gap-0.5">
                      <span className="font-semibold">{c.name}</span>
                      {c.description && (
                        <span className="text-xs text-muted-foreground">{c.description}</span>
                      )}
                    </div>
                  </td>
                  <td className="px-4 py-3">
                    <span className="font-mono text-xs">{c.device_count}</span>
                  </td>
                  <td className="px-4 py-3">
                    <span className="font-mono text-xs">{c.pipeline_count}</span>
                  </td>
                  <td className="px-4 py-3">
                    {c.latest_version != null ? (
                      <span className="rounded-full bg-secondary px-2 py-0.5 text-xs font-mono">
                        v{c.latest_version}
                      </span>
                    ) : (
                      <span className="text-xs text-muted-foreground/50 italic">No versions</span>
                    )}
                  </td>
                  <td className="px-4 py-3 text-xs text-muted-foreground">
                    {formatDate(c.updated_at)}
                  </td>
                  <td className="px-4 py-3">
                    <div className="flex items-center justify-end gap-1">
                      <Link href={`/configurations/${c.id}`}>
                        <Button variant="ghost" size="sm" className="h-8 px-2">
                          <Pencil className="h-3.5 w-3.5" />
                          <span className="ml-1.5 hidden sm:inline">Edit</span>
                        </Button>
                      </Link>
                      <Button
                        variant="ghost"
                        size="sm"
                        className="h-8 px-2 text-muted-foreground hover:text-destructive"
                        onClick={() => setDeleteTarget(c)}
                      >
                        <Trash2 className="h-3.5 w-3.5" />
                        <span className="ml-1.5 hidden sm:inline">Delete</span>
                      </Button>
                    </div>
                  </td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>
      )}

      {/* Delete confirmation */}
      <Dialog open={!!deleteTarget} onOpenChange={(open) => !open && setDeleteTarget(null)}>
        <DialogContent>
          <DialogHeader>
            <DialogTitle>Delete Configuration</DialogTitle>
            <DialogDescription>
              Are you sure you want to delete{' '}
              <span className="font-semibold">"{deleteTarget?.name}"</span>? All version history
              for this configuration will be removed. This action cannot be undone.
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
