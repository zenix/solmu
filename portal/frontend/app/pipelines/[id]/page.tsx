// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useEffect, useState, useCallback } from 'react'
import { useParams, useRouter } from 'next/navigation'
import { Loader2, ChevronRight, ChevronLeft, AlertTriangle, CheckCircle2 } from 'lucide-react'
import { Button } from '@/components/ui/button'
import { JsonPreview } from '@/components/JsonPreview'
import { PipelineCanvas } from '@/components/pipeline/PipelineCanvas'
import { toast } from '@/components/ui/toast'
import { getPipelines, updatePipeline } from '@/lib/api'
import { LIMITS } from '@/lib/validators'
import type { Pipeline } from '@/lib/types'

function validatePipeline(pipeline: Pipeline): string[] {
  const errors: string[] = []
  if ((pipeline.stages?.length ?? 0) > LIMITS.MAX_STAGES_PER_PIPELINE) {
    errors.push(`Too many stages (max ${LIMITS.MAX_STAGES_PER_PIPELINE}).`)
  }
  if ((pipeline.egress?.length ?? 0) > LIMITS.MAX_EGRESS_PER_PIPELINE) {
    errors.push(`Too many egress modules (max ${LIMITS.MAX_EGRESS_PER_PIPELINE}).`)
  }
  return errors
}

export default function PipelineEditorPage() {
  const params = useParams()
  const router = useRouter()
  const pipelineId = decodeURIComponent(params.id as string)

  const [pipeline, setPipeline] = useState<Pipeline | null>(null)
  const [loading, setLoading] = useState(true)
  const [error, setError] = useState<string | null>(null)
  const [saving, setSaving] = useState(false)
  const [isDirty, setIsDirty] = useState(false)
  const [jsonOpen, setJsonOpen] = useState(false)
  const [validationErrors, setValidationErrors] = useState<string[]>([])

  async function load() {
    setLoading(true)
    setError(null)
    try {
      const pipelines = await getPipelines()
      const found = pipelines.find((p) => p.id === pipelineId)
      if (!found) {
        setError(`Pipeline "${pipelineId}" not found.`)
        return
      }
      setPipeline(found)
    } catch (e: unknown) {
      setError(e instanceof Error ? e.message : 'Failed to load pipeline.')
    } finally {
      setLoading(false)
    }
  }

  useEffect(() => {
    load()
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [pipelineId])

  const handleChange = useCallback((updated: Pipeline) => {
    setPipeline(updated)
    setIsDirty(true)
    setValidationErrors(validatePipeline(updated))
  }, [])

  async function handleSave() {
    if (!pipeline) return
    const errs = validatePipeline(pipeline)
    if (errs.length > 0) {
      setValidationErrors(errs)
      toast({
        title: 'Validation errors',
        description: errs.join(' '),
        variant: 'destructive',
      })
      return
    }

    setSaving(true)
    try {
      const saved = await updatePipeline(pipeline.id, pipeline)
      setPipeline(saved)
      setIsDirty(false)
      setValidationErrors([])
      toast({ title: 'Pipeline saved', variant: 'success' })
    } catch (e: unknown) {
      toast({
        title: 'Save failed',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setSaving(false)
    }
  }

  if (loading) {
    return (
      <div className="flex items-center justify-center py-20 text-muted-foreground">
        <Loader2 className="h-6 w-6 animate-spin mr-3" />
        Loading pipeline…
      </div>
    )
  }

  if (error || !pipeline) {
    return (
      <div className="flex flex-col gap-4 py-10">
        <div className="rounded-lg border border-destructive/40 bg-destructive/10 px-5 py-4 text-sm text-destructive">
          {error ?? 'Pipeline not found.'}
        </div>
        <Button variant="outline" size="sm" onClick={() => router.push('/pipelines')} className="w-fit">
          Back to Pipelines
        </Button>
      </div>
    )
  }

  return (
    <div className="flex flex-col gap-0 h-[calc(100vh-6rem)]">
      {/* Breadcrumb + header */}
      <div className="flex items-center justify-between mb-4 shrink-0">
        <div className="flex items-center gap-2 text-sm">
          <button
            className="text-muted-foreground hover:text-foreground transition-colors"
            onClick={() => router.push('/pipelines')}
          >
            Pipelines
          </button>
          <ChevronRight className="h-4 w-4 text-muted-foreground/50" />
          <span className="font-mono font-semibold">{pipeline.id}</span>
          {isDirty && (
            <span className="ml-2 text-xs text-amber-600 bg-amber-50 border border-amber-200 rounded-full px-2 py-0.5">
              Unsaved
            </span>
          )}
        </div>
        <div className="flex items-center gap-2">
          <Button
            variant="outline"
            size="sm"
            onClick={() => setJsonOpen((o) => !o)}
          >
            {jsonOpen ? (
              <>
                <ChevronRight className="h-4 w-4 mr-1.5" />
                Hide JSON
              </>
            ) : (
              <>
                <ChevronLeft className="h-4 w-4 mr-1.5" />
                Show JSON
              </>
            )}
          </Button>
          <Button
            onClick={handleSave}
            disabled={saving || !isDirty || validationErrors.length > 0}
          >
            {saving ? (
              <Loader2 className="h-4 w-4 mr-2 animate-spin" />
            ) : (
              <CheckCircle2 className="h-4 w-4 mr-2" />
            )}
            Save Changes
          </Button>
        </div>
      </div>

      {/* Validation errors */}
      {validationErrors.length > 0 && (
        <div className="mb-4 flex flex-col gap-1 rounded-md border border-destructive/40 bg-destructive/10 px-4 py-3 shrink-0">
          {validationErrors.map((err, i) => (
            <div key={i} className="flex items-center gap-2 text-xs text-destructive">
              <AlertTriangle className="h-3.5 w-3.5 shrink-0" />
              {err}
            </div>
          ))}
        </div>
      )}

      {/* Main content */}
      <div className="flex flex-1 gap-4 overflow-hidden min-h-0">
        {/* Canvas */}
        <div className="flex-1 rounded-lg border border-border bg-card overflow-hidden flex flex-col">
          <div className="flex items-center justify-between px-4 py-2 border-b border-border bg-muted/20 shrink-0">
            <div className="flex items-center gap-3 text-xs text-muted-foreground">
              <span>
                Exec:{' '}
                <span className="font-semibold text-foreground capitalize">
                  {pipeline.exec ?? 'dedicated'}
                </span>
              </span>
              <span>
                Stages:{' '}
                <span
                  className={`font-semibold ${
                    (pipeline.stages?.length ?? 0) >= LIMITS.MAX_STAGES_PER_PIPELINE
                      ? 'text-destructive'
                      : 'text-foreground'
                  }`}
                >
                  {pipeline.stages?.length ?? 0}/{LIMITS.MAX_STAGES_PER_PIPELINE}
                </span>
              </span>
              <span>
                Egress:{' '}
                <span className="font-semibold text-foreground">
                  {pipeline.egress?.length ?? 0}/{LIMITS.MAX_EGRESS_PER_PIPELINE}
                </span>
              </span>
            </div>
          </div>
          <PipelineCanvas pipeline={pipeline} onChange={handleChange} />
        </div>

        {/* JSON Panel */}
        {jsonOpen && (
          <div className="w-80 shrink-0 flex flex-col">
            <JsonPreview
              value={pipeline}
              title="Pipeline JSON"
              maxHeight="100%"
              className="flex-1 h-full"
            />
          </div>
        )}
      </div>
    </div>
  )
}
