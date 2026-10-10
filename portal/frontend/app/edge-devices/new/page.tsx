// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useState } from 'react'
import { useRouter } from 'next/navigation'
import { Loader2, Server } from 'lucide-react'
import { Button } from '@/components/ui/button'
import { Input } from '@/components/ui/input'
import { Label } from '@/components/ui/label'
import { toast } from '@/components/ui/toast'
import { addEdgeDevice } from '@/lib/api'

export default function NewEdgeDevicePage() {
  const router = useRouter()
  const [id, setId] = useState('')
  const [label, setLabel] = useState('')
  const [description, setDescription] = useState('')
  const [hmacKeyHex, setHmacKeyHex] = useState('')
  const [topicPrefix, setTopicPrefix] = useState('')
  const [pushServerUrl, setPushServerUrl] = useState('')
  const [wifiProvKeyHex, setWifiProvKeyHex] = useState('')
  const [hmacError, setHmacError] = useState<string | null>(null)
  const [wifiProvKeyError, setWifiProvKeyError] = useState<string | null>(null)
  const [saving, setSaving] = useState(false)

  function validateHexKey(value: string): string | null {
    if (!value) return null
    if (value.length !== 64) return 'Key must be exactly 64 hex characters (32 bytes).'
    if (!/^[0-9a-fA-F]+$/.test(value)) return 'Key must be a valid hexadecimal string.'
    return null
  }

  async function handleSubmit(e: React.FormEvent) {
    e.preventDefault()
    if (!id.trim()) {
      toast({ title: 'Device ID is required', variant: 'destructive' })
      return
    }
    const err = validateHexKey(hmacKeyHex)
    if (err) { setHmacError(err); return }
    const wifiErr = validateHexKey(wifiProvKeyHex)
    if (wifiErr) { setWifiProvKeyError(wifiErr); return }
    setSaving(true)
    try {
      await addEdgeDevice({
        id: id.trim(),
        label: label.trim() || undefined,
        description: description.trim() || undefined,
        hmac_key_hex: hmacKeyHex || undefined,
        topic_prefix: topicPrefix.trim() || undefined,
        push_server_url: pushServerUrl.trim() || undefined,
        wifi_prov_hmac_key_hex: wifiProvKeyHex || undefined,
      })
      toast({ title: `Edge device "${id.trim()}" created`, variant: 'success' })
      router.push('/edge-devices')
    } catch (e: unknown) {
      toast({
        title: 'Failed to create edge device',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setSaving(false)
    }
  }

  return (
    <div className="flex flex-col gap-6 max-w-lg">
      {/* Header */}
      <div className="flex items-center gap-3">
        <div className="flex h-9 w-9 items-center justify-center rounded-md bg-primary/10">
          <Server className="h-5 w-5 text-primary" />
        </div>
        <div>
          <h1 className="text-2xl font-bold tracking-tight">Add Gateway</h1>
          <p className="text-sm text-muted-foreground mt-0.5">
            Register a new ESP32 / IoT gateway device.
          </p>
        </div>
      </div>

      <form onSubmit={handleSubmit} className="flex flex-col gap-5">
        <div className="rounded-lg border border-border bg-card p-5 flex flex-col gap-4">
          <div className="flex flex-col gap-1.5">
            <Label htmlFor="device-id">
              Device ID <span className="text-destructive">*</span>
            </Label>
            <Input
              id="device-id"
              value={id}
              onChange={(e) => setId(e.target.value)}
              placeholder="esp32-office-1 or AA:BB:CC:DD:EE:FF"
              required
              autoFocus
            />
            <p className="text-xs text-muted-foreground">
              Unique identifier — MAC address, serial number, or a friendly slug.
            </p>
          </div>

          <div className="flex flex-col gap-1.5">
            <Label htmlFor="device-label">Label</Label>
            <Input
              id="device-label"
              value={label}
              onChange={(e) => setLabel(e.target.value)}
              placeholder="Office Sensor Gateway"
            />
          </div>

          <div className="flex flex-col gap-1.5">
            <Label htmlFor="device-description">Description</Label>
            <Input
              id="device-description"
              value={description}
              onChange={(e) => setDescription(e.target.value)}
              placeholder="Rack unit 3, floor 2"
            />
          </div>
        </div>

        <div className="rounded-lg border border-border bg-card p-5 flex flex-col gap-4">
          <h3 className="text-sm font-semibold text-muted-foreground uppercase tracking-wider">Security (Optional)</h3>

          <div className="flex flex-col gap-1.5">
            <Label htmlFor="device-topic-prefix">MQTT Topic Prefix</Label>
            <Input
              id="device-topic-prefix"
              value={topicPrefix}
              onChange={(e) => setTopicPrefix(e.target.value)}
              placeholder="config"
              className="font-mono text-sm"
            />
            <p className="text-xs text-muted-foreground">
              MQTT topic prefix for OTA pushes to this device.
            </p>
          </div>

          <div className="flex flex-col gap-1.5">
            <Label htmlFor="device-push-server-url">HTTP Push Server URL</Label>
            <Input
              id="device-push-server-url"
              value={pushServerUrl}
              onChange={(e) => setPushServerUrl(e.target.value)}
              placeholder="http://192.168.1.100:8444"
              className="font-mono text-sm"
            />
            <p className="text-xs text-muted-foreground">
              Device OTA push server for direct firmware and model delivery (port 8444 by default).
            </p>
          </div>

          <div className="flex flex-col gap-1.5">
            <Label htmlFor="device-hmac-key">HMAC Signing Key (ATECC Slot 1)</Label>
            <Input
              id="device-hmac-key"
              type="password"
              value={hmacKeyHex}
              onChange={(e) => { setHmacKeyHex(e.target.value); setHmacError(validateHexKey(e.target.value)) }}
              placeholder="64-character hex string"
              maxLength={64}
              className={`font-mono text-sm ${hmacError ? 'border-destructive' : ''}`}
            />
            {hmacError ? (
              <p className="text-xs text-destructive">{hmacError}</p>
            ) : (
              <p className="text-xs text-muted-foreground">
                HMAC key matching this device&apos;s ATECC608B slot 1. Can also be set later or provided on-the-fly during deploy.
              </p>
            )}
          </div>

          <div className="flex flex-col gap-1.5">
            <Label htmlFor="device-wifi-prov-key">WiFi Provisioning Key (ATECC Slot 15)</Label>
            <Input
              id="device-wifi-prov-key"
              type="password"
              value={wifiProvKeyHex}
              onChange={(e) => { setWifiProvKeyHex(e.target.value); setWifiProvKeyError(validateHexKey(e.target.value)) }}
              placeholder="64-character hex string"
              maxLength={64}
              className={`font-mono text-sm ${wifiProvKeyError ? 'border-destructive' : ''}`}
            />
            {wifiProvKeyError ? (
              <p className="text-xs text-destructive">{wifiProvKeyError}</p>
            ) : (
              <p className="text-xs text-muted-foreground">
                Pre-shared key matching ATECC608B slot 15 for WiFi credential provisioning.
              </p>
            )}
          </div>
        </div>

        <div className="flex gap-3">
          <Button type="submit" disabled={saving || !id.trim()}>
            {saving && <Loader2 className="h-4 w-4 mr-2 animate-spin" />}
            Create Gateway
          </Button>
          <Button
            type="button"
            variant="outline"
            onClick={() => router.push('/edge-devices')}
            disabled={saving}
          >
            Cancel
          </Button>
        </div>
      </form>
    </div>
  )
}
