// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

import type { ConfigRecord, PushEvent } from '@/lib/types'

const ATECC_TYPES = new Set(['aws_iot', 'azure_iot', 'gcp_wif', 'sign_payload'])

export function configHasAtecc(config: ConfigRecord): boolean {
  const doc = config.config_json
  return (
    doc.pipelines?.some(
      (p) =>
        p.egress?.some((e) => ATECC_TYPES.has(e.type)) ||
        p.stages?.some((s) => ATECC_TYPES.has(s.name))
    ) ?? false
  )
}

export function formatDate(iso: string | null | undefined): string {
  if (!iso) return '\u2014'
  try { return new Date(iso).toLocaleString() } catch { return iso }
}

export function formatBytes(bytes: number): string {
  if (bytes < 1024) return `${bytes} B`
  if (bytes < 1024 * 1024) return `${(bytes / 1024).toFixed(1)} KB`
  return `${(bytes / 1024 / 1024).toFixed(2)} MB`
}

export function StatusBadge({ status }: { status: PushEvent['status'] }) {
  const map: Record<PushEvent['status'], { label: string; className: string }> = {
    pending:    { label: 'Pending',    className: 'bg-yellow-100 text-yellow-700' },
    sent:       { label: 'Sent',       className: 'bg-blue-100 text-blue-700' },
    ack_ok:     { label: 'ACK OK',     className: 'bg-green-100 text-green-700' },
    ack_failed: { label: 'ACK Failed', className: 'bg-destructive/10 text-destructive' },
    error:      { label: 'Error',      className: 'bg-destructive/10 text-destructive' },
  }
  const { label, className } = map[status] ?? { label: status, className: 'bg-muted text-muted-foreground' }
  return (
    <span className={`inline-flex items-center rounded-full px-2 py-0.5 text-xs font-medium ${className}`}>
      {label}
    </span>
  )
}

export const WS_BASE = typeof window !== 'undefined'
  ? `${window.location.protocol === 'https:' ? 'wss:' : 'ws:'}//${window.location.host}`
  : ''
