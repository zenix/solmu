// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useState } from 'react'
import { Loader2 } from 'lucide-react'
import { Button } from '@/components/ui/button'
import { Input } from '@/components/ui/input'
import { Label } from '@/components/ui/label'
import {
  Dialog,
  DialogContent,
  DialogHeader,
  DialogTitle,
  DialogDescription,
  DialogFooter,
} from '@/components/ui/dialog'
import { toast } from '@/components/ui/toast'
import { addPipeline as apiAddPipeline } from '@/lib/api'
import type { Pipeline } from '@/lib/types'

interface QuickCreatePipelineProps {
  open: boolean
  onOpenChange: (open: boolean) => void
  existingIds: Set<string>
  onCreated: (pipeline: Pipeline) => void
}

export function QuickCreatePipeline({ open, onOpenChange, existingIds, onCreated }: QuickCreatePipelineProps) {
  const [id, setId] = useState('')
  const [saving, setSaving] = useState(false)
  const [error, setError] = useState<string | null>(null)

  async function handleCreate() {
    const trimmedId = id.trim()
    if (!trimmedId) {
      setError('Pipeline ID is required.')
      return
    }
    if (existingIds.has(trimmedId)) {
      setError('A pipeline with this ID already exists.')
      return
    }
    setError(null)
    setSaving(true)
    try {
      const pipeline: Pipeline = {
        id: trimmedId,
        ingress: undefined,
        stages: [],
        egress: [],
        exec: 'dedicated',
      }
      await apiAddPipeline(pipeline)
      toast({ title: `Pipeline "${trimmedId}" created`, variant: 'default' })
      onCreated(pipeline)
      setId('')
      onOpenChange(false)
    } catch (e: unknown) {
      toast({
        title: 'Create failed',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setSaving(false)
    }
  }

  return (
    <Dialog open={open} onOpenChange={onOpenChange}>
      <DialogContent className="max-w-md">
        <DialogHeader>
          <DialogTitle>Quick Create Pipeline</DialogTitle>
          <DialogDescription>
            Create a minimal pipeline. You can add ingress, stages, and egress later.
          </DialogDescription>
        </DialogHeader>

        <div className="flex flex-col gap-4 py-2">
          <div className="flex flex-col gap-1.5">
            <Label htmlFor="qc-pipe-id">
              Pipeline ID <span className="text-destructive">*</span>
            </Label>
            <Input
              id="qc-pipe-id"
              value={id}
              onChange={(e) => { setId(e.target.value); setError(null) }}
              placeholder="e.g. mqtt-to-influx"
              className={error ? 'border-destructive' : ''}
              autoFocus
            />
            {error && <p className="text-xs text-destructive">{error}</p>}
            <p className="text-xs text-muted-foreground">
              Use a descriptive slug. You can edit the pipeline stages from the Pipelines page.
            </p>
          </div>
        </div>

        <DialogFooter>
          <Button variant="outline" onClick={() => onOpenChange(false)} disabled={saving}>
            Cancel
          </Button>
          <Button onClick={handleCreate} disabled={saving || !id.trim()}>
            {saving && <Loader2 className="h-4 w-4 mr-2 animate-spin" />}
            Create Pipeline
          </Button>
        </DialogFooter>
      </DialogContent>
    </Dialog>
  )
}
