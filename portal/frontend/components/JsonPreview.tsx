// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useState, useCallback } from 'react'
import { Copy, Check, Maximize2, Minimize2, ShieldCheck } from 'lucide-react'
import { cn } from '@/lib/utils'
import { Button } from '@/components/ui/button'

interface JsonPreviewProps {
  value: unknown
  title?: string
  maxHeight?: string
  splitView?: boolean
  className?: string
  /** When true, sensitive fields are shown unmasked (for debugging). */
  showSensitive?: boolean
}

// Must stay in sync with backend _SENSITIVE_FIELDS in credential_crypto.py.
const SENSITIVE_KEYS = new Set(['psk', 'psk_hex', 'token', 'auth_header', 'client_key_pem', 'password', 'private_key', 'preshared_key'])
const ENCRYPTED_PREFIXES = ['$enc:v1b:', '$enc:v1:', '$enc:v2:', '$senc:v1:']

function maskSensitiveValues(node: unknown): unknown {
  if (Array.isArray(node)) return node.map(maskSensitiveValues)
  if (node !== null && typeof node === 'object') {
    return Object.fromEntries(
      Object.entries(node as Record<string, unknown>).map(([k, v]) => {
        if (SENSITIVE_KEYS.has(k) && typeof v === 'string' && v.length > 0) {
          return [k, '[hidden]']
        }
        return [k, maskSensitiveValues(v)]
      })
    )
  }
  return node
}

function syntaxHighlight(json: string): string {
  // Replace special chars to avoid XSS
  const escaped = json
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;')

  return escaped.replace(
    /("(\\u[a-zA-Z0-9]{4}|\\[^u]|[^\\"])*"(\s*:)?|\b(true|false|null)\b|-?\d+(?:\.\d*)?(?:[eE][+\-]?\d+)?)/g,
    (match) => {
      let cls = 'text-blue-400' // number
      if (/^"/.test(match)) {
        if (/:$/.test(match)) {
          cls = 'text-violet-400' // key
        } else {
          cls = 'text-emerald-400' // string
        }
      } else if (/true|false/.test(match)) {
        cls = 'text-amber-400' // boolean
      } else if (/null/.test(match)) {
        cls = 'text-red-400' // null
      }
      return `<span class="${cls}">${match}</span>`
    }
  )
}

export function JsonPreview({
  value,
  title,
  maxHeight = '400px',
  splitView: _splitView,
  className,
  showSensitive = false,
}: JsonPreviewProps) {
  const [copied, setCopied] = useState(false)
  const [expanded, setExpanded] = useState(false)

  const masked = !showSensitive

  const jsonStr = React.useMemo(() => {
    try {
      const data = masked ? maskSensitiveValues(value) : value
      return JSON.stringify(data, null, 2)
    } catch {
      return '"[Invalid JSON]"'
    }
  }, [value, masked])

  const highlighted = React.useMemo(
    () => syntaxHighlight(jsonStr),
    [jsonStr]
  )

  const handleCopy = useCallback(async () => {
    try {
      await navigator.clipboard.writeText(jsonStr)
      setCopied(true)
      setTimeout(() => setCopied(false), 2000)
    } catch {
      // clipboard API not available (e.g. non-secure context)
      const el = document.createElement('textarea')
      el.value = jsonStr
      document.body.appendChild(el)
      el.select()
      document.execCommand('copy')
      document.body.removeChild(el)
      setCopied(true)
      setTimeout(() => setCopied(false), 2000)
    }
  }, [jsonStr])

  return (
    <div
      className={cn(
        'flex flex-col rounded-lg border border-border bg-zinc-950 text-zinc-100 overflow-hidden',
        className
      )}
    >
      {/* Header bar */}
      <div className="flex items-center justify-between px-4 py-2 border-b border-zinc-800 bg-zinc-900">
        <div className="flex items-center gap-2">
          <span className="text-xs font-semibold text-zinc-400 uppercase tracking-wider">
            {title ?? 'JSON Preview'}
          </span>
          {masked && (
            <span className="flex items-center gap-1 text-[10px] text-zinc-500" title="Credential values are masked">
              <ShieldCheck className="h-3 w-3" />
              Credentials masked
            </span>
          )}
        </div>
        <div className="flex items-center gap-1">
          <Button
            variant="ghost"
            size="icon"
            className="h-7 w-7 text-zinc-400 hover:text-zinc-100 hover:bg-zinc-700"
            onClick={() => setExpanded((e) => !e)}
            title={expanded ? 'Collapse' : 'Expand'}
          >
            {expanded ? (
              <Minimize2 className="h-3.5 w-3.5" />
            ) : (
              <Maximize2 className="h-3.5 w-3.5" />
            )}
          </Button>
          <Button
            variant="ghost"
            size="icon"
            className="h-7 w-7 text-zinc-400 hover:text-zinc-100 hover:bg-zinc-700"
            onClick={handleCopy}
            title="Copy JSON"
          >
            {copied ? (
              <Check className="h-3.5 w-3.5 text-emerald-400" />
            ) : (
              <Copy className="h-3.5 w-3.5" />
            )}
          </Button>
        </div>
      </div>

      {/* Code area */}
      <div
        className="overflow-auto transition-all duration-200"
        style={{ maxHeight: expanded ? 'none' : maxHeight }}
      >
        <pre
          className="p-4 text-xs font-mono leading-relaxed"
          dangerouslySetInnerHTML={{ __html: highlighted }}
        />
      </div>

      {/* Line count */}
      <div className="flex justify-end px-4 py-1.5 border-t border-zinc-800 bg-zinc-900">
        <span className="text-[10px] text-zinc-600">
          {jsonStr.split('\n').length} lines &bull; {jsonStr.length} bytes
        </span>
      </div>
    </div>
  )
}
