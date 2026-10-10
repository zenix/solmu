// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useEffect, useState } from 'react'
import Link from 'next/link'
import { useRouter } from 'next/navigation'
import {
  Brain,
  Plus,
  Trash2,
  Loader2,
  ChevronRight,
} from 'lucide-react'
import { Button } from '@/components/ui/button'
import { toast } from '@/components/ui/toast'
import { listModels, deleteModel } from '@/lib/api'
import type { TfliteModel } from '@/lib/types'

function formatBytes(bytes: number): string {
  if (bytes < 1024) return `${bytes} B`
  if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} KB`
  return `${(bytes / 1024 / 1024).toFixed(2)} MB`
}

function formatDate(iso: string | null | undefined): string {
  if (!iso) return '\u2014'
  try { return new Date(iso).toLocaleString() } catch { return iso }
}

export default function ModelsPage() {
  const router = useRouter()
  const [models, setModels] = useState<TfliteModel[]>([])
  const [loading, setLoading] = useState(true)
  const [deleting, setDeleting] = useState<number | null>(null)

  async function load() {
    setLoading(true)
    try {
      setModels(await listModels())
    } catch (e: unknown) {
      toast({
        title: 'Failed to load models',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setLoading(false)
    }
  }

  useEffect(() => { load() }, [])

  async function handleDelete(id: number, filename: string) {
    if (!confirm(`Delete model "${filename}"? This cannot be undone.`)) return
    setDeleting(id)
    try {
      await deleteModel(id)
      toast({ title: `Model "${filename}" deleted`, variant: 'default' })
      setModels((prev) => prev.filter((m) => m.id !== id))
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
          <h1 className="text-2xl font-bold tracking-tight">TFLite Models</h1>
          <p className="text-sm text-muted-foreground mt-0.5">
            Upload <code className="font-mono text-xs">.tflite</code> model binaries and push them to
            device flash partitions via MQTT OTA.
          </p>
        </div>
        <Button asChild>
          <Link href="/models/new">
            <Plus className="h-4 w-4 mr-2" />
            Upload Model
          </Link>
        </Button>
      </div>

      {/* Table */}
      {loading ? (
        <div className="flex items-center justify-center py-16 text-muted-foreground">
          <Loader2 className="h-6 w-6 animate-spin mr-3" />
          Loading models…
        </div>
      ) : models.length === 0 ? (
        <div className="flex flex-col items-center justify-center rounded-lg border border-dashed border-border py-16 gap-3 text-muted-foreground">
          <Brain className="h-10 w-10 opacity-30" />
          <p className="text-sm">No models uploaded yet.</p>
          <Button asChild variant="outline" size="sm">
            <Link href="/models/new">
              <Plus className="h-3.5 w-3.5 mr-1.5" />
              Upload your first model
            </Link>
          </Button>
        </div>
      ) : (
        <div className="rounded-lg border border-border overflow-hidden">
          <table className="w-full text-sm">
            <thead className="bg-muted/50 border-b border-border">
              <tr>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Filename</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Partition</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Size</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">SHA-256</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Uploaded</th>
                <th className="px-4 py-3" />
              </tr>
            </thead>
            <tbody>
              {models.map((m, i) => (
                <tr
                  key={m.id}
                  className={`border-b border-border last:border-0 hover:bg-muted/30 transition-colors ${
                    i % 2 === 0 ? '' : 'bg-muted/10'
                  }`}
                >
                  <td className="px-4 py-3 font-semibold">
                    <button
                      className="hover:underline text-left"
                      onClick={() => router.push(`/models/${m.id}`)}
                    >
                      {m.filename}
                    </button>
                  </td>
                  <td className="px-4 py-3 font-mono text-xs text-muted-foreground">{m.label}</td>
                  <td className="px-4 py-3 text-muted-foreground">{formatBytes(m.size_bytes)}</td>
                  <td className="px-4 py-3 font-mono text-xs text-muted-foreground">
                    {m.sha256.slice(0, 16)}…
                  </td>
                  <td className="px-4 py-3 text-xs text-muted-foreground">
                    {formatDate(m.uploaded_at)}
                  </td>
                  <td className="px-4 py-3">
                    <div className="flex items-center gap-1 justify-end">
                      <Button
                        variant="ghost"
                        size="sm"
                        onClick={() => router.push(`/models/${m.id}`)}
                        className="h-8 w-8 p-0"
                        title="View / Push"
                      >
                        <ChevronRight className="h-4 w-4" />
                      </Button>
                      <Button
                        variant="ghost"
                        size="sm"
                        onClick={() => handleDelete(m.id, m.filename)}
                        disabled={deleting === m.id}
                        className="h-8 w-8 p-0 text-muted-foreground hover:text-destructive"
                        title="Delete"
                      >
                        {deleting === m.id ? (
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
