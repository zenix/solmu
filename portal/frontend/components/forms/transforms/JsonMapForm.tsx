// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'
import type { DeviceEntry } from '@/lib/types'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  devices?: DeviceEntry[]
}

interface Mapping {
  from: string
  to: string
}

const MAX_MAPPINGS = 16

export function JsonMapForm({ config, onChange }: FormProps) {
  const rawMappings = config.mappings as Array<{ from: string; to: string }> | undefined
  const mappings: Mapping[] = rawMappings ?? []

  function setMappings(next: Mapping[]) {
    onChange({ ...config, mappings: next })
  }

  function addMapping() {
    if (mappings.length >= MAX_MAPPINGS) return
    setMappings([...mappings, { from: '', to: '' }])
  }

  function removeMapping(index: number) {
    setMappings(mappings.filter((_, i) => i !== index))
  }

  function updateMapping(index: number, key: 'from' | 'to', value: string) {
    const next = mappings.map((m, i) =>
      i === index ? { ...m, [key]: value } : m
    )
    setMappings(next)
  }

  return (
    <div className="space-y-5">
      <div className="space-y-3">
        <div className="flex items-center justify-between">
          <Label>
            Mappings
            <span className="ml-1 text-xs text-muted-foreground font-normal">
              ({mappings.length}/{MAX_MAPPINGS})
            </span>
          </Label>
          <button
            type="button"
            onClick={addMapping}
            disabled={mappings.length >= MAX_MAPPINGS}
            className="text-xs px-2.5 py-1 rounded-md border border-input bg-background hover:bg-accent hover:text-accent-foreground transition-colors disabled:opacity-50 disabled:cursor-not-allowed"
          >
            + Add Mapping
          </button>
        </div>

        {mappings.length === 0 && (
          <p className="text-xs text-muted-foreground italic py-2">
            No mappings defined. Add one to rename or drop fields.
          </p>
        )}

        <div className="space-y-2">
          {mappings.map((mapping, i) => (
            <div key={i} className="flex items-center gap-2">
              <Input
                type="text"
                value={mapping.from}
                maxLength={32}
                placeholder="source_key"
                className="flex-1 font-mono text-sm"
                onChange={(e) => updateMapping(i, 'from', e.target.value)}
              />
              <span className="text-muted-foreground text-sm shrink-0">
                &rarr;
              </span>
              <Input
                type="text"
                value={mapping.to}
                maxLength={32}
                placeholder="dest_key (empty = drop)"
                className="flex-1 font-mono text-sm"
                onChange={(e) => updateMapping(i, 'to', e.target.value)}
              />
              <button
                type="button"
                onClick={() => removeMapping(i)}
                className="shrink-0 text-xs px-2 py-1 rounded-md border border-destructive/40 text-destructive hover:bg-destructive/10 transition-colors"
                aria-label={`Remove mapping ${i + 1}`}
              >
                &times;
              </button>
            </div>
          ))}
        </div>

        <p className="text-xs text-muted-foreground">
          Set &quot;to&quot; to empty string to drop the field.
        </p>
      </div>
    </div>
  )
}
