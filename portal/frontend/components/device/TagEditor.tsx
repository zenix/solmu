// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React from 'react'
import { Plus, Trash2 } from 'lucide-react'
import { Button } from '@/components/ui/button'
import { Input } from '@/components/ui/input'

export interface TagRow {
  key: string
  value: string
}

interface TagEditorProps {
  tags: TagRow[]
  onChange: (tags: TagRow[]) => void
  disabled?: boolean
}

export function TagEditor({ tags, onChange, disabled }: TagEditorProps) {
  function handleAdd() {
    onChange([...tags, { key: '', value: '' }])
  }

  function handleRemove(index: number) {
    onChange(tags.filter((_, i) => i !== index))
  }

  function handleKeyChange(index: number, key: string) {
    const next = tags.map((t, i) => (i === index ? { ...t, key } : t))
    onChange(next)
  }

  function handleValueChange(index: number, value: string) {
    const next = tags.map((t, i) => (i === index ? { ...t, value } : t))
    onChange(next)
  }

  return (
    <div className="flex flex-col gap-2">
      {tags.length === 0 && (
        <p className="text-sm text-muted-foreground italic">No tags defined.</p>
      )}
      {tags.map((tag, i) => (
        <div key={i} className="flex items-center gap-2">
          <Input
            placeholder="key"
            value={tag.key}
            onChange={(e) => handleKeyChange(i, e.target.value)}
            disabled={disabled}
            className="flex-1 font-mono text-sm"
          />
          <span className="text-muted-foreground text-sm shrink-0">=</span>
          <Input
            placeholder="value"
            value={tag.value}
            onChange={(e) => handleValueChange(i, e.target.value)}
            disabled={disabled}
            className="flex-1 font-mono text-sm"
          />
          <Button
            type="button"
            variant="ghost"
            size="icon"
            className="h-9 w-9 shrink-0 text-muted-foreground hover:text-destructive"
            onClick={() => handleRemove(i)}
            disabled={disabled}
            title="Remove tag"
          >
            <Trash2 className="h-4 w-4" />
          </Button>
        </div>
      ))}
      <Button
        type="button"
        variant="outline"
        size="sm"
        className="w-fit"
        onClick={handleAdd}
        disabled={disabled}
      >
        <Plus className="h-3.5 w-3.5 mr-1.5" />
        Add Tag
      </Button>
    </div>
  )
}

/** Convert TagRow[] to Record<string, unknown>, coercing numeric strings */
export function tagsToRecord(rows: TagRow[]): Record<string, unknown> {
  const record: Record<string, unknown> = {}
  for (const { key, value } of rows) {
    if (!key) continue
    const num = Number(value)
    record[key] = value !== '' && !isNaN(num) ? num : value
  }
  return record
}

/** Convert Record<string, unknown> to TagRow[] */
export function recordToTags(record: Record<string, unknown> | undefined): TagRow[] {
  if (!record) return []
  return Object.entries(record).map(([key, value]) => ({
    key,
    value: String(value),
  }))
}
