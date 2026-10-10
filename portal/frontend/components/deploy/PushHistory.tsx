// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React from 'react'
import Link from 'next/link'
import { Wifi, Usb, Globe } from 'lucide-react'
import { StatusBadge, formatDate } from './shared'
import type { PushEvent } from '@/lib/types'

interface PushHistoryProps {
  pushHistory: PushEvent[]
}

export function PushHistory({ pushHistory }: PushHistoryProps) {
  if (pushHistory.length === 0) return null

  return (
    <div className="flex flex-col gap-3">
      <h2 className="text-base font-semibold">Push History</h2>
      <div className="rounded-lg border border-border overflow-hidden">
        <table className="w-full text-sm">
          <thead className="bg-muted/50 border-b border-border">
            <tr>
              <th className="text-left px-4 py-3 font-medium text-muted-foreground">Version</th>
              <th className="text-left px-4 py-3 font-medium text-muted-foreground">Method</th>
              <th className="text-left px-4 py-3 font-medium text-muted-foreground">Target</th>
              <th className="text-left px-4 py-3 font-medium text-muted-foreground">Gateway</th>
              <th className="text-left px-4 py-3 font-medium text-muted-foreground">Layer</th>
              <th className="text-left px-4 py-3 font-medium text-muted-foreground">Status</th>
              <th className="text-left px-4 py-3 font-medium text-muted-foreground">Pushed At</th>
            </tr>
          </thead>
          <tbody>
            {pushHistory.map((ev, i) => (
              <tr
                key={ev.id}
                className={`border-b border-border last:border-0 hover:bg-muted/30 transition-colors ${
                  i % 2 === 0 ? '' : 'bg-muted/10'
                }`}
              >
                <td className="px-4 py-3 font-mono">v{ev.config_version}</td>
                <td className="px-4 py-3">
                  <span className="inline-flex items-center gap-1.5 text-xs">
                    {ev.push_method === 'mqtt' ? (
                      <Wifi className="h-3.5 w-3.5 text-blue-500" />
                    ) : ev.push_method === 'http_push' ? (
                      <Globe className="h-3.5 w-3.5 text-green-500" />
                    ) : (
                      <Usb className="h-3.5 w-3.5 text-purple-500" />
                    )}
                    {ev.push_method.toUpperCase()}
                  </span>
                </td>
                <td className="px-4 py-3 font-mono text-xs text-muted-foreground">
                  {ev.target}
                </td>
                <td className="px-4 py-3 font-mono text-xs">
                  {ev.edge_device_id ? (
                    <Link
                      href={`/edge-devices/${encodeURIComponent(ev.edge_device_id)}`}
                      className="text-primary hover:underline"
                    >
                      {ev.edge_device_id}
                    </Link>
                  ) : (
                    <span className="text-muted-foreground/40">—</span>
                  )}
                </td>
                <td className="px-4 py-3">
                  <span className="rounded-full bg-secondary px-2 py-0.5 text-xs">
                    {ev.layer}
                  </span>
                </td>
                <td className="px-4 py-3">
                  <StatusBadge status={ev.status} />
                </td>
                <td className="px-4 py-3 text-xs text-muted-foreground">
                  {formatDate(ev.pushed_at)}
                </td>
              </tr>
            ))}
          </tbody>
        </table>
      </div>
    </div>
  )
}
