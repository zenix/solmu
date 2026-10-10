// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useEffect, useState } from 'react'
import { useParams, useRouter } from 'next/navigation'
import {
  Loader2,
  ChevronRight,
  CheckCircle2,
  Wifi,
  Usb,
  Globe,
  Save,
  ShieldCheck,
  ShieldAlert,
} from 'lucide-react'
import { Button } from '@/components/ui/button'
import { Input } from '@/components/ui/input'
import { Label } from '@/components/ui/label'
import { toast } from '@/components/ui/toast'
import { getEdgeDevice, updateEdgeDevice, computeWifiProvHmac } from '@/lib/api'
import type { EdgeDevice, PushEvent } from '@/lib/types'

function StatusBadge({ status }: { status: PushEvent['status'] }) {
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

function formatDate(iso: string | null | undefined): string {
  if (!iso) return '\u2014'
  try { return new Date(iso).toLocaleString() } catch { return iso }
}

export default function EdgeDeviceDetailPage() {
  const params = useParams()
  const router = useRouter()
  const deviceId = decodeURIComponent(params.id as string)

  const [device, setDevice] = useState<EdgeDevice | null>(null)
  const [pushHistory, setPushHistory] = useState<PushEvent[]>([])
  const [loading, setLoading] = useState(true)
  const [error, setError] = useState<string | null>(null)

  // Device info fields
  const [label, setLabel] = useState('')
  const [description, setDescription] = useState('')
  const [topicPrefix, setTopicPrefix] = useState('')
  const [pushServerUrl, setPushServerUrl] = useState('')
  const [hmacKeyHex, setHmacKeyHex] = useState('')
  const [hmacError, setHmacError] = useState<string | null>(null)
  const [wifiProvKeyHex, setWifiProvKeyHex] = useState('')
  const [wifiProvKeyError, setWifiProvKeyError] = useState<string | null>(null)
  const [saving, setSaving] = useState(false)
  const [isDirty, setIsDirty] = useState(false)

  // WiFi provisioning tool
  const [wifiProvNonce, setWifiProvNonce] = useState('')
  const [wifiProvSsid, setWifiProvSsid] = useState('')
  const [wifiProvPassword, setWifiProvPassword] = useState('')
  const [wifiProvHmac, setWifiProvHmac] = useState('')
  const [wifiProvLoading, setWifiProvLoading] = useState(false)

  async function load() {
    setLoading(true)
    setError(null)
    try {
      const data = await getEdgeDevice(deviceId)
      setDevice(data)
      setPushHistory(data.push_history)
      setLabel(data.label ?? '')
      setDescription(data.description ?? '')
      setTopicPrefix(data.topic_prefix ?? '')
      setPushServerUrl(data.push_server_url ?? '')
    } catch (e: unknown) {
      setError(e instanceof Error ? e.message : 'Failed to load gateway.')
    } finally {
      setLoading(false)
    }
  }

  useEffect(() => { load() }, [deviceId])

  function validateHexKey(value: string): string | null {
    if (!value) return null
    if (value.length !== 64) return 'Key must be exactly 64 hex characters (32 bytes).'
    if (!/^[0-9a-fA-F]+$/.test(value)) return 'Key must be a valid hexadecimal string.'
    return null
  }

  async function handleSave() {
    if (!device) return
    const hmacErr = validateHexKey(hmacKeyHex)
    if (hmacErr) { setHmacError(hmacErr); return }
    const wifiErr = validateHexKey(wifiProvKeyHex)
    if (wifiErr) { setWifiProvKeyError(wifiErr); return }
    setSaving(true)
    try {
      const patch: Record<string, string | undefined> = {
        label: label.trim() || undefined,
        description: description.trim() || undefined,
        topic_prefix: topicPrefix.trim() || undefined,
        push_server_url: pushServerUrl.trim() || undefined,
      }
      if (hmacKeyHex) patch.hmac_key_hex = hmacKeyHex
      if (wifiProvKeyHex) patch.wifi_prov_hmac_key_hex = wifiProvKeyHex
      const updated = await updateEdgeDevice(deviceId, patch)
      setDevice(updated)
      setHmacKeyHex('')
      setWifiProvKeyHex('')
      setIsDirty(false)
      toast({ title: 'Edge device updated', variant: 'success' })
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

  async function handleComputeWifiHmac() {
    if (!wifiProvNonce || !wifiProvSsid) {
      toast({ title: 'Nonce and SSID are required', variant: 'destructive' })
      return
    }
    setWifiProvLoading(true)
    setWifiProvHmac('')
    try {
      const res = await computeWifiProvHmac(deviceId, wifiProvNonce, wifiProvSsid, wifiProvPassword)
      setWifiProvHmac(res.hmac)
    } catch (e: unknown) {
      toast({
        title: 'HMAC computation failed',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setWifiProvLoading(false)
    }
  }

  const installedPush = pushHistory.find((p) => p.status === 'ack_ok')

  if (loading) {
    return (
      <div className="flex items-center justify-center py-20 text-muted-foreground">
        <Loader2 className="h-6 w-6 animate-spin mr-3" />
        Loading gateway…
      </div>
    )
  }

  if (error || !device) {
    return (
      <div className="flex flex-col gap-4 py-10">
        <div className="rounded-lg border border-destructive/40 bg-destructive/10 px-5 py-4 text-sm text-destructive">
          {error ?? 'Edge device not found.'}
        </div>
        <Button variant="outline" size="sm" onClick={() => router.push('/edge-devices')} className="w-fit">
          Back to Gateways
        </Button>
      </div>
    )
  }

  return (
    <div className="flex flex-col gap-6 max-w-3xl">
      {/* Breadcrumb */}
      <div className="flex items-center gap-2 text-sm">
        <button
          className="text-muted-foreground hover:text-foreground transition-colors"
          onClick={() => router.push('/edge-devices')}
        >
          Gateways
        </button>
        <ChevronRight className="h-4 w-4 text-muted-foreground/50" />
        <span className="font-mono font-semibold">{device.id}</span>
      </div>

      {/* Device info form */}
      <div className="rounded-lg border border-border bg-card p-5 flex flex-col gap-4">
        <div className="flex items-center justify-between">
          <div>
            <h2 className="text-base font-semibold">Device Info</h2>
            {installedPush && (
              <div className="flex items-center gap-1.5 mt-1">
                <CheckCircle2 className="h-3.5 w-3.5 text-green-500" />
                <span className="text-xs text-muted-foreground">
                  Config <span className="font-mono font-semibold">v{installedPush.config_version}</span> installed
                  {installedPush.config_label ? ` — ${installedPush.config_label}` : ''}
                </span>
              </div>
            )}
          </div>
          {isDirty && (
            <Button size="sm" onClick={handleSave} disabled={saving}>
              {saving ? <Loader2 className="h-4 w-4 mr-2 animate-spin" /> : <Save className="h-4 w-4 mr-2" />}
              Save
            </Button>
          )}
        </div>

        <div className="grid grid-cols-1 sm:grid-cols-2 gap-4">
          <div className="flex flex-col gap-1.5">
            <Label>Device ID</Label>
            <Input value={device.id} disabled className="font-mono bg-muted/30" />
          </div>
          <div className="flex flex-col gap-1.5">
            <Label>Added</Label>
            <Input
              value={device.created_at ? formatDate(device.created_at) : '—'}
              disabled
              className="bg-muted/30"
            />
          </div>
          <div className="flex flex-col gap-1.5">
            <Label htmlFor="ed-label">Label</Label>
            <Input
              id="ed-label"
              value={label}
              onChange={(e) => { setLabel(e.target.value); setIsDirty(true) }}
              placeholder="Office Sensor Gateway"
            />
          </div>
          <div className="flex flex-col gap-1.5">
            <Label htmlFor="ed-description">Description</Label>
            <Input
              id="ed-description"
              value={description}
              onChange={(e) => { setDescription(e.target.value); setIsDirty(true) }}
              placeholder="Rack unit 3, floor 2"
            />
          </div>
        </div>
      </div>

      {/* Per-device security */}
      <div className="rounded-lg border border-border bg-card p-5 flex flex-col gap-4">
        <h2 className="text-base font-semibold">Device Security</h2>

        <div className="flex flex-col gap-1.5">
          <Label htmlFor="ed-topic-prefix">MQTT Topic Prefix</Label>
          <Input
            id="ed-topic-prefix"
            value={topicPrefix}
            onChange={(e) => { setTopicPrefix(e.target.value); setIsDirty(true) }}
            placeholder="config"
            className="font-mono text-sm"
          />
          <p className="text-xs text-muted-foreground">
            MQTT topic prefix for OTA pushes to this device.
          </p>
        </div>

        <div className="flex flex-col gap-1.5">
          <Label htmlFor="ed-push-server-url">HTTP Push Server URL</Label>
          <Input
            id="ed-push-server-url"
            value={pushServerUrl}
            onChange={(e) => { setPushServerUrl(e.target.value); setIsDirty(true) }}
            placeholder="http://192.168.1.100:8444"
            className="font-mono text-sm"
          />
          <p className="text-xs text-muted-foreground">
            Device OTA push server for direct firmware and model delivery (port 8444 by default).
            Accepts self-signed TLS — leave blank if not using HTTP push.
          </p>
        </div>

        {/* HMAC signing key (ATECC slot 1) */}
        <div className="flex flex-col gap-1.5">
          <Label htmlFor="ed-hmac-key">HMAC Signing Key (ATECC Slot 1)</Label>
          <Input
            id="ed-hmac-key"
            type="password"
            value={hmacKeyHex}
            onChange={(e) => { setHmacKeyHex(e.target.value); setHmacError(validateHexKey(e.target.value)); setIsDirty(true) }}
            placeholder={device.hmac_key_configured ? 'Key configured — type new to replace' : '64-character hex string'}
            maxLength={64}
            className={`font-mono text-sm ${hmacError ? 'border-destructive' : ''}`}
          />
          {hmacError ? (
            <p className="text-xs text-destructive">{hmacError}</p>
          ) : (
            <p className="text-xs text-muted-foreground">
              Write-only. Used to sign config and model OTA pushes (HMAC-SHA256).
            </p>
          )}
        </div>

        {device.hmac_key_configured ? (
          <div className="flex items-start gap-3 rounded-lg border border-green-200 bg-green-50 px-4 py-3">
            <ShieldCheck className="h-4 w-4 text-green-600 mt-0.5 shrink-0" />
            <p className="text-xs text-green-800">
              HMAC signing key is configured. Config and model OTA pushes to this device will be
              signed with HMAC-SHA256.
            </p>
          </div>
        ) : (
          <div className="flex items-start gap-3 rounded-lg border border-amber-200 bg-amber-50 px-4 py-3">
            <ShieldAlert className="h-4 w-4 text-amber-600 mt-0.5 shrink-0" />
            <div className="text-xs text-amber-800">
              <p className="font-semibold">No HMAC key configured</p>
              <p className="mt-1">
                OTA pushes to this device will require an on-the-fly key on the Deploy page.
                Set a key matching this device&apos;s ATECC608B slot 1.
              </p>
            </div>
          </div>
        )}

        {/* WiFi provisioning HMAC key (ATECC slot 15) */}
        <div className="flex flex-col gap-1.5 pt-2 border-t border-border">
          <Label htmlFor="ed-wifi-prov-key">WiFi Provisioning Key (ATECC Slot 15)</Label>
          <Input
            id="ed-wifi-prov-key"
            type="password"
            value={wifiProvKeyHex}
            onChange={(e) => { setWifiProvKeyHex(e.target.value); setWifiProvKeyError(validateHexKey(e.target.value)); setIsDirty(true) }}
            placeholder={device.wifi_prov_hmac_key_configured ? 'Key configured — type new to replace' : '64-character hex string'}
            maxLength={64}
            className={`font-mono text-sm ${wifiProvKeyError ? 'border-destructive' : ''}`}
          />
          {wifiProvKeyError ? (
            <p className="text-xs text-destructive">{wifiProvKeyError}</p>
          ) : (
            <p className="text-xs text-muted-foreground">
              Write-only. Pre-shared key matching ATECC608B slot 15 for WiFi credential provisioning.
            </p>
          )}
        </div>
      </div>

      {/* WiFi Provisioning Tool */}
      {device.wifi_prov_hmac_key_configured && (
        <div className="rounded-lg border border-border bg-card p-5 flex flex-col gap-4">
          <h2 className="text-base font-semibold">WiFi Provisioning</h2>
          <p className="text-xs text-muted-foreground">
            Compute the HMAC response for a <code className="bg-muted px-1 rounded">wifi set</code> challenge
            on this device. Copy the challenge nonce from the serial terminal, enter the SSID and password,
            then paste the computed HMAC back into the serial terminal.
          </p>

          <div className="flex flex-col gap-1.5">
            <Label htmlFor="wifi-prov-nonce">Challenge Nonce</Label>
            <Input
              id="wifi-prov-nonce"
              value={wifiProvNonce}
              onChange={(e) => setWifiProvNonce(e.target.value)}
              placeholder="64-character hex from device serial output"
              maxLength={64}
              className="font-mono text-sm"
            />
          </div>

          <div className="grid grid-cols-1 sm:grid-cols-2 gap-4">
            <div className="flex flex-col gap-1.5">
              <Label htmlFor="wifi-prov-ssid">SSID</Label>
              <Input
                id="wifi-prov-ssid"
                value={wifiProvSsid}
                onChange={(e) => setWifiProvSsid(e.target.value)}
                placeholder="Network name"
              />
            </div>
            <div className="flex flex-col gap-1.5">
              <Label htmlFor="wifi-prov-password">Password</Label>
              <Input
                id="wifi-prov-password"
                type="password"
                value={wifiProvPassword}
                onChange={(e) => setWifiProvPassword(e.target.value)}
                placeholder="Network password"
              />
            </div>
          </div>

          <Button
            type="button"
            variant="outline"
            onClick={handleComputeWifiHmac}
            disabled={wifiProvLoading || !wifiProvNonce || !wifiProvSsid}
          >
            {wifiProvLoading && <Loader2 className="h-4 w-4 mr-2 animate-spin" />}
            Compute HMAC
          </Button>

          {wifiProvHmac && (
            <div className="flex flex-col gap-1.5">
              <Label>HMAC Response</Label>
              <div className="flex items-center gap-2">
                <Input
                  readOnly
                  value={wifiProvHmac}
                  className="font-mono text-sm"
                  onClick={(e) => (e.target as HTMLInputElement).select()}
                />
                <Button
                  type="button"
                  variant="outline"
                  size="sm"
                  onClick={() => {
                    navigator.clipboard.writeText(wifiProvHmac)
                    toast({ title: 'Copied to clipboard', variant: 'success' })
                  }}
                >
                  Copy
                </Button>
              </div>
              <p className="text-xs text-muted-foreground">
                Paste this into the serial terminal when prompted for HMAC.
              </p>
            </div>
          )}
        </div>
      )}

      {/* Push history */}
      <div className="flex flex-col gap-3">
        <h2 className="text-base font-semibold">Deployment History</h2>
        {pushHistory.length === 0 ? (
          <div className="flex flex-col items-center justify-center rounded-lg border border-dashed border-border py-10 text-muted-foreground gap-2">
            <p className="text-sm">No deployments to this device yet.</p>
            <Button asChild variant="outline" size="sm">
              <a href="/deploy">Go to Deploy →</a>
            </Button>
          </div>
        ) : (
          <div className="rounded-lg border border-border overflow-hidden">
            <table className="w-full text-sm">
              <thead className="bg-muted/50 border-b border-border">
                <tr>
                  <th className="text-left px-4 py-3 font-medium text-muted-foreground">Config</th>
                  <th className="text-left px-4 py-3 font-medium text-muted-foreground">Method</th>
                  <th className="text-left px-4 py-3 font-medium text-muted-foreground">Target</th>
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
                    <td className="px-4 py-3 font-mono">
                      v{ev.config_version}
                      {ev.config_label && (
                        <span className="ml-1.5 text-xs text-muted-foreground">{ev.config_label}</span>
                      )}
                    </td>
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
                    <td className="px-4 py-3 font-mono text-xs text-muted-foreground max-w-[160px] truncate">
                      {ev.target}
                    </td>
                    <td className="px-4 py-3">
                      <span className="rounded-full bg-secondary px-2 py-0.5 text-xs">{ev.layer}</span>
                    </td>
                    <td className="px-4 py-3">
                      <StatusBadge status={ev.status} />
                    </td>
                    <td className="px-4 py-3 text-xs text-muted-foreground whitespace-nowrap">
                      {formatDate(ev.pushed_at)}
                    </td>
                  </tr>
                ))}
              </tbody>
            </table>
          </div>
        )}
      </div>
    </div>
  )
}
