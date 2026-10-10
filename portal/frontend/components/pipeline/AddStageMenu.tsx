// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useState } from 'react'
import { X } from 'lucide-react'
import { Button } from '@/components/ui/button'
import { cn } from '@/lib/utils'
import type { StageType, FilterName, TransformName } from '@/lib/types'

// ─── Module catalog ──────────────────────────────────────────────────────────

interface ModuleInfo {
  name: FilterName | TransformName
  type: StageType
  displayName: string
  description: string
}

const FILTER_MODULES: ModuleInfo[] = [
  {
    name: 'range_check',
    type: 'filter',
    displayName: 'Range Check',
    description: 'Drop messages where a numeric field is outside [min, max].',
  },
  {
    name: 'deduplicate',
    type: 'filter',
    displayName: 'Deduplicate',
    description: 'Suppress repeated identical messages within a time window.',
  },
  {
    name: 'rate_limit',
    type: 'filter',
    displayName: 'Rate Limit',
    description: 'Token-bucket rate limiter — limits messages per device per second.',
  },
  {
    name: 'topic_match',
    type: 'filter',
    displayName: 'Topic Match',
    description: 'Allow or block messages based on a topic/path glob pattern.',
  },
  {
    name: 'change_detect',
    type: 'filter',
    displayName: 'Change Detect',
    description: 'Only pass messages when a field value changes by more than delta.',
  },
  {
    name: 'device_filter',
    type: 'filter',
    displayName: 'Device Filter',
    description: 'Restrict pipeline to specific device IDs or authenticated devices only.',
  },
]

const TRANSFORM_MODULES: ModuleInfo[] = [
  {
    name: 'enrich_metadata',
    type: 'transform',
    displayName: 'Enrich Metadata',
    description: 'Attach device_id, timestamp, topic, and/or device tags to payload.',
  },
  {
    name: 'unit_convert',
    type: 'transform',
    displayName: 'Unit Convert',
    description: 'Apply linear transform y = m·x + b to a numeric field.',
  },
  {
    name: 'json_map',
    type: 'transform',
    displayName: 'JSON Map',
    description: 'Rename, copy, or remove JSON fields via a mapping table.',
  },
  {
    name: 'aggregate',
    type: 'transform',
    displayName: 'Aggregate',
    description: 'Accumulate samples and emit average over a count or time window.',
  },
  {
    name: 'nanopb_encode',
    type: 'transform',
    displayName: 'NanoPB Encode',
    description: 'Encode payload as a Protocol Buffer using a NanoPB schema.',
  },
  {
    name: 'nanopb_decode',
    type: 'transform',
    displayName: 'NanoPB Decode',
    description: 'Decode a Protocol Buffer payload back to JSON.',
  },
  {
    name: 'sign_payload',
    type: 'transform',
    displayName: 'Sign Payload',
    description: 'Sign the payload using the ATECC608C secure element (requires hardware).',
  },
  {
    name: 'tinyml_inference',
    type: 'transform',
    displayName: 'TinyML Inference',
    description: 'Run a TFLite Micro model from a flash partition and write the output score to the payload.',
  },
]

// ─── Component ───────────────────────────────────────────────────────────────

interface AddStageMenuProps {
  onSelect: (type: StageType, name: FilterName | TransformName) => void
  onClose: () => void
}

export function AddStageMenu({ onSelect, onClose }: AddStageMenuProps) {
  const [tab, setTab] = useState<'filter' | 'transform'>('filter')

  const modules = tab === 'filter' ? FILTER_MODULES : TRANSFORM_MODULES

  return (
    <div className="fixed inset-0 z-50 flex items-center justify-center bg-black/60">
      <div className="relative w-full max-w-2xl mx-4 rounded-xl border border-border bg-background shadow-2xl overflow-hidden">
        {/* Header */}
        <div className="flex items-center justify-between px-6 py-4 border-b border-border bg-muted/30">
          <h2 className="text-base font-semibold">Add Stage</h2>
          <Button variant="ghost" size="icon" onClick={onClose} className="h-8 w-8">
            <X className="h-4 w-4" />
          </Button>
        </div>

        {/* Tabs */}
        <div className="flex border-b border-border px-6">
          <button
            className={cn(
              'px-4 py-2.5 text-sm font-medium border-b-2 transition-colors',
              tab === 'filter'
                ? 'border-blue-500 text-blue-600'
                : 'border-transparent text-muted-foreground hover:text-foreground'
            )}
            onClick={() => setTab('filter')}
          >
            Filters
          </button>
          <button
            className={cn(
              'px-4 py-2.5 text-sm font-medium border-b-2 transition-colors',
              tab === 'transform'
                ? 'border-purple-500 text-purple-600'
                : 'border-transparent text-muted-foreground hover:text-foreground'
            )}
            onClick={() => setTab('transform')}
          >
            Transforms
          </button>
        </div>

        {/* Module grid */}
        <div className="p-6 grid grid-cols-1 sm:grid-cols-2 gap-3 max-h-[420px] overflow-y-auto">
          {modules.map((mod) => (
            <button
              key={mod.name}
              className={cn(
                'text-left rounded-lg border p-4 transition-all hover:shadow-md focus:outline-none focus:ring-2 focus:ring-ring',
                tab === 'filter'
                  ? 'border-blue-200 hover:border-blue-400 hover:bg-blue-50/50'
                  : 'border-purple-200 hover:border-purple-400 hover:bg-purple-50/50'
              )}
              onClick={() => {
                onSelect(mod.type, mod.name)
                onClose()
              }}
            >
              <div className="flex items-start gap-3">
                <span
                  className={cn(
                    'mt-0.5 inline-flex items-center rounded px-1.5 py-0.5 text-[10px] font-bold uppercase tracking-wider shrink-0',
                    tab === 'filter'
                      ? 'bg-blue-100 text-blue-700'
                      : 'bg-purple-100 text-purple-700'
                  )}
                >
                  {tab === 'filter' ? 'F' : 'T'}
                </span>
                <div>
                  <p className="text-sm font-semibold leading-tight">{mod.displayName}</p>
                  <p className="text-xs text-muted-foreground mt-1 leading-snug">{mod.description}</p>
                </div>
              </div>
            </button>
          ))}
        </div>
      </div>
    </div>
  )
}
