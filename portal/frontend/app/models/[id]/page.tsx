// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useEffect, useState } from 'react'
import { useParams, useRouter } from 'next/navigation'
import {
  Brain,
  Loader2,
  ArrowLeft,
  XCircle,
  UploadCloud,
} from 'lucide-react'
import { Button } from '@/components/ui/button'
import { toast } from '@/components/ui/toast'
import { getModel } from '@/lib/api'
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

export default function ModelDetailPage() {
  const params  = useParams()
  const router  = useRouter()
  const modelId = Number(params.id)

  const [model, setModel]   = useState<TfliteModel | null>(null)
  const [loading, setLoading] = useState(true)

  useEffect(() => {
    if (!modelId) return
    setLoading(true)
    getModel(modelId)
      .then(setModel)
      .catch((e: unknown) => {
        toast({
          title: 'Failed to load model',
          description: e instanceof Error ? e.message : 'Unknown error',
          variant: 'destructive',
        })
      })
      .finally(() => setLoading(false))
  }, [modelId])

  if (loading) {
    return (
      <div className="flex items-center justify-center py-16 text-muted-foreground">
        <Loader2 className="h-6 w-6 animate-spin mr-3" />
        Loading model…
      </div>
    )
  }

  if (!model) {
    return (
      <div className="flex flex-col items-center justify-center py-16 gap-3 text-muted-foreground">
        <XCircle className="h-8 w-8" />
        <p>Model not found.</p>
        <Button variant="outline" onClick={() => router.push('/models')}>
          Back to Models
        </Button>
      </div>
    )
  }

  return (
    <div className="flex flex-col gap-6 max-w-lg">
      {/* Back */}
      <Button
        variant="ghost"
        size="sm"
        className="self-start -ml-2 gap-1.5 text-muted-foreground"
        onClick={() => router.push('/models')}
      >
        <ArrowLeft className="h-3.5 w-3.5" />
        Models
      </Button>

      {/* Header */}
      <div className="flex items-start gap-3">
        <div className="flex h-10 w-10 items-center justify-center rounded-lg bg-primary/10 shrink-0">
          <Brain className="h-5 w-5 text-primary" />
        </div>
        <div>
          <h1 className="text-xl font-bold tracking-tight">{model.filename}</h1>
          <p className="text-sm text-muted-foreground mt-0.5">
            {formatBytes(model.size_bytes)} &mdash; uploaded {formatDate(model.uploaded_at)}
          </p>
        </div>
      </div>

      {/* Metadata */}
      <div className="rounded-lg border border-border p-4 space-y-3 text-sm">
        <div className="flex items-center justify-between">
          <span className="text-muted-foreground">Partition label</span>
          <code className="font-mono text-sm">{model.label}</code>
        </div>
        <div className="flex items-start justify-between gap-4">
          <span className="text-muted-foreground shrink-0">SHA-256</span>
          <code className="font-mono text-xs break-all text-right">{model.sha256}</code>
        </div>
        <div className="flex items-center justify-between">
          <span className="text-muted-foreground">Size</span>
          <span>{formatBytes(model.size_bytes)} ({model.size_bytes.toLocaleString()} bytes)</span>
        </div>
        <div className="flex items-center justify-between">
          <span className="text-muted-foreground">ID</span>
          <span className="font-mono">{model.id}</span>
        </div>
      </div>

      {/* Deploy */}
      <div className="rounded-lg border border-border p-5 space-y-3">
        <h2 className="font-semibold">Deploy via MQTT OTA</h2>
        <p className="text-sm text-muted-foreground">
          Use the Deploy page to push this model to a device. Select{' '}
          <strong>TFLite Model</strong> mode, connect to your MQTT broker, then choose
          this model from the list.
        </p>
        <Button onClick={() => router.push('/deploy')} className="w-full">
          <UploadCloud className="h-4 w-4 mr-2" />
          Go to Deploy
        </Button>
      </div>
    </div>
  )
}
