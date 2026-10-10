// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'
import { Textarea } from '@/components/ui/textarea'
import {
  Select,
  SelectContent,
  SelectItem,
  SelectTrigger,
  SelectValue,
} from '@/components/ui/select'
import { Button } from '@/components/ui/button'
import { X } from 'lucide-react'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
}

const LEGACY_KEYS = ['device_id', 'auth_header', 'username', 'password', 'mtc_device'] as const

export function MtconnectForm({ config, onChange }: FormProps) {
  const baseUrl = (config.base_url as string) ?? ''
  const mode = (config.mode as string) ?? 'current'
  const intervalMs = (config.interval_ms as number) ?? 5000
  const sampleCount = (config.sample_count as number) ?? 100
  const dataItems = (config.data_items as string[]) ?? []
  const caCertPem = (config.ca_cert_pem as string) ?? ''

  const [newItem, setNewItem] = React.useState('')

  // Strip legacy inline auth / device_id fields when an old config is loaded
  React.useEffect(() => {
    const hasLegacy = LEGACY_KEYS.some((k) => k in config)
    if (hasLegacy) {
      const next = { ...config }
      for (const k of LEGACY_KEYS) delete next[k]
      onChange(next)
    }
    // Run only on mount
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [])

  const isHttps = baseUrl.toLowerCase().startsWith('https://')

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  function addDataItem() {
    const trimmed = newItem.trim()
    if (trimmed && !dataItems.includes(trimmed)) {
      set('data_items', [...dataItems, trimmed])
      setNewItem('')
    }
  }

  function removeDataItem(index: number) {
    set('data_items', dataItems.filter((_, i) => i !== index))
  }

  return (
    <div className="space-y-5">
      <div className="space-y-1.5">
        <Label htmlFor="mtc-base-url">
          Agent Base URL <span className="text-destructive">*</span>
        </Label>
        <Input
          id="mtc-base-url"
          type="text"
          value={baseUrl}
          maxLength={256}
          placeholder="http://192.168.1.50:5000"
          onChange={(e) => set('base_url', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Base URL of the MTConnect agent. The plugin appends{' '}
          <code className="text-xs">/current</code> or{' '}
          <code className="text-xs">/sample</code> automatically.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="mtc-mode">Poll Mode</Label>
        <Select value={mode} onValueChange={(v) => set('mode', v)}>
          <SelectTrigger id="mtc-mode">
            <SelectValue />
          </SelectTrigger>
          <SelectContent>
            <SelectItem value="current">Current (latest values)</SelectItem>
            <SelectItem value="sample">Sample (sequence tracking)</SelectItem>
          </SelectContent>
        </Select>
        <p className="text-xs text-muted-foreground">
          <strong>Current</strong> fetches the latest snapshot each cycle.{' '}
          <strong>Sample</strong> tracks sequence numbers to retrieve only new
          data items since the last poll.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="mtc-interval">Polling Interval (ms)</Label>
        <Input
          id="mtc-interval"
          type="number"
          value={intervalMs}
          min={500}
          onChange={(e) => set('interval_ms', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">
          How often to poll the MTConnect agent.
        </p>
      </div>

      {/* Data items filter */}
      <div className="space-y-1.5">
        <Label>Data Items Filter</Label>
        <div className="flex gap-2">
          <Input
            type="text"
            value={newItem}
            maxLength={31}
            placeholder="e.g. SpindleSpeed"
            onChange={(e) => setNewItem(e.target.value)}
            onKeyDown={(e) => {
              if (e.key === 'Enter') {
                e.preventDefault()
                addDataItem()
              }
            }}
          />
          <Button
            type="button"
            variant="outline"
            size="sm"
            onClick={addDataItem}
            disabled={!newItem.trim()}
          >
            Add
          </Button>
        </div>
        {dataItems.length > 0 && (
          <div className="flex flex-wrap gap-1.5 pt-1">
            {dataItems.map((item, i) => (
              <span
                key={i}
                className="inline-flex items-center gap-1 rounded-md border bg-muted/40 px-2 py-0.5 text-xs font-mono"
              >
                {item}
                <button
                  type="button"
                  onClick={() => removeDataItem(i)}
                  className="text-muted-foreground hover:text-destructive"
                >
                  <X className="h-3 w-3" />
                </button>
              </span>
            ))}
          </div>
        )}
        <p className="text-xs text-muted-foreground">
          Only extract these XML element names (e.g. SpindleSpeed, Position,
          Execution). Leave empty to accept all data items.
        </p>
      </div>

      {mode === 'sample' && (
        <div className="space-y-1.5">
          <Label htmlFor="mtc-sample-count">Sample Count</Label>
          <Input
            id="mtc-sample-count"
            type="number"
            value={sampleCount}
            min={1}
            max={1000}
            onChange={(e) => set('sample_count', Number(e.target.value))}
          />
          <p className="text-xs text-muted-foreground">
            Maximum number of data items to request per{' '}
            <code className="text-xs">/sample</code> poll.
          </p>
        </div>
      )}

      {isHttps && (
        <div className="space-y-1.5">
          <Label htmlFor="mtc-ca-cert">CA Certificate PEM</Label>
          <Textarea
            id="mtc-ca-cert"
            value={caCertPem}
            maxLength={2048}
            rows={6}
            placeholder={'-----BEGIN CERTIFICATE-----\n...\n-----END CERTIFICATE-----'}
            className="font-mono text-xs"
            onChange={(e) => set('ca_cert_pem', e.target.value)}
          />
          <p className="text-xs text-muted-foreground">
            Custom CA certificate for TLS verification. If empty, the system CA
            bundle is used.
          </p>
        </div>
      )}

      {/* Info box */}
      <div className="rounded-md border border-border bg-muted/40 p-3">
        <p className="text-xs font-medium mb-1">Device &amp; Authentication</p>
        <p className="text-xs text-muted-foreground">
          Create a <strong>Device</strong> whose ID matches the MTConnect agent&apos;s{' '}
          <code className="text-xs">DeviceStream name</code> (e.g.{' '}
          <code className="text-xs">Haas-1</code>). The device ID is used both
          to filter the XML response and as the output topic prefix:{' '}
          <code className="text-xs">
            mtconnect/&#123;device_id&#125;/&#123;item_name&#125;
          </code>
          . Authentication credentials come from an <strong>Auth Profile</strong>.
          Both are assigned in a <strong>Configuration</strong>.
        </p>
      </div>
    </div>
  )
}
