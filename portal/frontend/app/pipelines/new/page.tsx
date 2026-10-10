// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useEffect, useState } from 'react'
import { useRouter } from 'next/navigation'
import { Loader2 } from 'lucide-react'
import { Button } from '@/components/ui/button'
import { Input } from '@/components/ui/input'
import { Label } from '@/components/ui/label'
import {
  Select,
  SelectContent,
  SelectItem,
  SelectTrigger,
  SelectValue,
} from '@/components/ui/select'
import { toast } from '@/components/ui/toast'
import { addPipeline, getPipelines } from '@/lib/api'
import { validatePipelineId } from '@/lib/validators'
import type { ExecMode } from '@/lib/types'

export default function NewPipelinePage() {
  const router = useRouter()
  const [pipelineId, setPipelineId] = useState('')
  const [execMode, setExecMode] = useState<ExecMode>('dedicated')
  const [existingIds, setExistingIds] = useState<string[]>([])
  const [idError, setIdError] = useState<string | null>(null)
  const [saving, setSaving] = useState(false)
  const [loadingIds, setLoadingIds] = useState(true)

  useEffect(() => {
    getPipelines()
      .then((pl) => setExistingIds(pl.map((p) => p.id)))
      .catch(() => {})
      .finally(() => setLoadingIds(false))
  }, [])

  function validateId(value: string): string | null {
    const err = validatePipelineId(value)
    if (err) return err
    if (existingIds.includes(value)) {
      return `A pipeline with ID "${value}" already exists.`
    }
    return null
  }

  function handleIdChange(value: string) {
    setPipelineId(value)
    setIdError(validateId(value))
  }

  async function handleSubmit(e: React.FormEvent) {
    e.preventDefault()

    const err = validateId(pipelineId)
    if (err) {
      setIdError(err)
      return
    }

    setSaving(true)
    try {
      await addPipeline({ id: pipelineId, exec: execMode, stages: [], egress: [] })
      toast({ title: 'Pipeline created', variant: 'default' })
      router.push(`/pipelines/${encodeURIComponent(pipelineId)}`)
    } catch (e: unknown) {
      toast({
        title: 'Failed to create pipeline',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setSaving(false)
    }
  }

  return (
    <div className="flex flex-col gap-6 max-w-lg">
      <div>
        <h1 className="text-2xl font-bold tracking-tight">New Pipeline</h1>
        <p className="text-sm text-muted-foreground mt-1">
          Create a new data processing pipeline.
        </p>
      </div>

      <form onSubmit={handleSubmit} className="flex flex-col gap-6">
        {/* Pipeline ID */}
        <div className="flex flex-col gap-1.5">
          <Label htmlFor="pipeline-id">
            Pipeline ID <span className="text-destructive">*</span>
          </Label>
          <Input
            id="pipeline-id"
            value={pipelineId}
            onChange={(e) => handleIdChange(e.target.value)}
            placeholder="my_pipeline"
            maxLength={15}
            disabled={saving || loadingIds}
            className={idError ? 'border-destructive' : ''}
            autoFocus
          />
          {idError ? (
            <p className="text-xs text-destructive">{idError}</p>
          ) : (
            <p className="text-xs text-muted-foreground">
              Up to 15 characters. Letters, digits, underscores, and hyphens only.
            </p>
          )}
        </div>

        {/* Exec mode */}
        <div className="flex flex-col gap-1.5">
          <Label htmlFor="exec-mode">Execution Mode</Label>
          <Select
            value={execMode}
            onValueChange={(v) => setExecMode(v as ExecMode)}
            disabled={saving}
          >
            <SelectTrigger id="exec-mode">
              <SelectValue />
            </SelectTrigger>
            <SelectContent>
              <SelectItem value="dedicated">
                Dedicated — runs in its own FreeRTOS task
              </SelectItem>
              <SelectItem value="shared">
                Shared — runs in the shared pipeline task pool
              </SelectItem>
            </SelectContent>
          </Select>
          <p className="text-xs text-muted-foreground">
            Dedicated mode gives the pipeline its own CPU task. Shared mode is more memory
            efficient when running many lightweight pipelines.
          </p>
        </div>

        {/* Actions */}
        <div className="flex items-center gap-3">
          <Button type="submit" disabled={saving || loadingIds || !!idError || !pipelineId}>
            {saving && <Loader2 className="h-4 w-4 mr-2 animate-spin" />}
            Create Pipeline
          </Button>
          <Button
            type="button"
            variant="outline"
            onClick={() => router.push('/pipelines')}
            disabled={saving}
          >
            Cancel
          </Button>
        </div>
      </form>
    </div>
  )
}
