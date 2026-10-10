// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useEffect, useState } from 'react'
import Link from 'next/link'
import { useRouter } from 'next/navigation'
import {
  Plus,
  Pencil,
  Trash2,
  AlertTriangle,
  GitBranch,
  Loader2,
} from 'lucide-react'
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
import { getPipelines, deletePipeline } from '@/lib/api'
import { egressLabels } from '@/lib/config-defaults'
import { LIMITS } from '@/lib/validators'
import type { Pipeline } from '@/lib/types'

const ATECC_EGRESS_TYPES = new Set(['aws_iot', 'azure_iot', 'gcp_wif', 'sign_payload'])

function hasAteccDependency(pipeline: Pipeline): boolean {
  if (pipeline.egress?.some((e) => ATECC_EGRESS_TYPES.has(e.type))) return true
  if (pipeline.stages?.some((s) => s.name === 'sign_payload')) return true
  return false
}

export default function PipelinesPage() {
  const router = useRouter()
  const [pipelines, setPipelines] = useState<Pipeline[]>([])
  const [loading, setLoading] = useState(true)
  const [error, setError] = useState<string | null>(null)
  const [deleteTarget, setDeleteTarget] = useState<Pipeline | null>(null)
  const [deleting, setDeleting] = useState(false)

  async function load() {
    setLoading(true)
    setError(null)
    try {
      setPipelines(await getPipelines())
    } catch (e: unknown) {
      setError(e instanceof Error ? e.message : 'Failed to load pipelines.')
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
      await deletePipeline(deleteTarget.id)
      toast({ title: 'Pipeline deleted', variant: 'default' })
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
          <h1 className="text-2xl font-bold tracking-tight">Pipelines</h1>
          <p className="text-sm text-muted-foreground mt-1">
            Global pool of pipelines — select items in a Configuration to include them in deployments.
          </p>
        </div>
        <Button
          onClick={() => router.push('/pipelines/new')}
          disabled={pipelines.length >= LIMITS.MAX_PIPELINES}
        >
          <Plus className="h-4 w-4 mr-2" />
          New Pipeline
        </Button>
      </div>

      {/* Content */}
      {loading ? (
        <div className="flex items-center justify-center py-16 text-muted-foreground">
          <Loader2 className="h-6 w-6 animate-spin mr-3" />
          Loading pipelines…
        </div>
      ) : error ? (
        <div className="rounded-lg border border-destructive/40 bg-destructive/10 px-5 py-4 text-sm text-destructive">
          {error}
          <button className="ml-4 underline hover:no-underline" onClick={load}>
            Retry
          </button>
        </div>
      ) : pipelines.length === 0 ? (
        <div className="flex flex-col items-center justify-center gap-4 rounded-lg border border-dashed border-border py-20 text-center">
          <GitBranch className="h-10 w-10 text-muted-foreground/40" />
          <div>
            <p className="text-sm font-medium text-muted-foreground">No pipelines yet</p>
            <p className="text-xs text-muted-foreground/70 mt-1">
              Create your first pipeline to start routing IoT data.
            </p>
          </div>
          <Link href="/pipelines/new">
            <Button variant="outline" size="sm">
              <Plus className="h-4 w-4 mr-2" />
              Create Pipeline
            </Button>
          </Link>
        </div>
      ) : (
        <div className="rounded-lg border border-border overflow-hidden">
          <table className="w-full text-sm">
            <thead className="bg-muted/50 border-b border-border">
              <tr>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">ID</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Exec Mode</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Ingress</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Stages</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Egress</th>
                <th className="text-right px-4 py-3 font-medium text-muted-foreground">Actions</th>
              </tr>
            </thead>
            <tbody>
              {pipelines.map((p, i) => {
                const atecc = hasAteccDependency(p)
                return (
                  <tr
                    key={p.id}
                    className={`border-b border-border last:border-0 hover:bg-muted/30 transition-colors ${
                      i % 2 === 0 ? '' : 'bg-muted/10'
                    }`}
                  >
                    <td className="px-4 py-3">
                      <div className="flex items-center gap-2">
                        <span className="font-mono font-semibold">{p.id}</span>
                        {atecc && (
                          <span title="Uses ATECC608C-dependent module">
                            <AlertTriangle className="h-3.5 w-3.5 text-amber-500" />
                          </span>
                        )}
                      </div>
                    </td>
                    <td className="px-4 py-3">
                      <span className="inline-flex items-center rounded-full px-2 py-0.5 text-xs font-medium bg-secondary text-secondary-foreground">
                        {p.exec ?? 'dedicated'}
                      </span>
                    </td>
                    <td className="px-4 py-3 text-muted-foreground">
                      {p.ingress ? (
                        <span className="inline-flex items-center rounded px-1.5 py-0.5 text-xs bg-green-100 text-green-700">
                          {p.ingress.type}
                        </span>
                      ) : (
                        <span className="text-muted-foreground/50 text-xs italic">None</span>
                      )}
                    </td>
                    <td className="px-4 py-3">
                      <span
                        className={`font-mono text-xs ${
                          (p.stages?.length ?? 0) >= LIMITS.MAX_STAGES_PER_PIPELINE
                            ? 'text-destructive font-bold'
                            : ''
                        }`}
                      >
                        {p.stages?.length ?? 0}
                      </span>
                    </td>
                    <td className="px-4 py-3">
                      <div className="flex flex-wrap gap-1">
                        {(p.egress ?? []).map((eg, j) => (
                          <span
                            key={j}
                            className="inline-flex items-center gap-1 rounded px-1.5 py-0.5 text-xs bg-orange-100 text-orange-700"
                          >
                            {ATECC_EGRESS_TYPES.has(eg.type) && (
                              <AlertTriangle className="h-2.5 w-2.5" />
                            )}
                            {egressLabels[eg.type] ?? eg.type}
                          </span>
                        ))}
                        {(p.egress?.length ?? 0) === 0 && (
                          <span className="text-muted-foreground/50 text-xs italic">None</span>
                        )}
                      </div>
                    </td>
                    <td className="px-4 py-3">
                      <div className="flex items-center justify-end gap-1">
                        <Link href={`/pipelines/${p.id}`}>
                          <Button variant="ghost" size="sm" className="h-8 px-2">
                            <Pencil className="h-3.5 w-3.5" />
                            <span className="ml-1.5 hidden sm:inline">Edit</span>
                          </Button>
                        </Link>
                        <Button
                          variant="ghost"
                          size="sm"
                          className="h-8 px-2 text-muted-foreground hover:text-destructive"
                          onClick={() => setDeleteTarget(p)}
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
            <DialogTitle>Delete Pipeline</DialogTitle>
            <DialogDescription>
              Are you sure you want to delete pipeline{' '}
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
