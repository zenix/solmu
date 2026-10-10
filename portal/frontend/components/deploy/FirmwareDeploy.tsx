// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useEffect, useRef, useState } from 'react'
import {
  Upload,
  Send,
  CheckCircle2,
  XCircle,
  Loader2,
  Clock,
  Info,
  Trash2,
  Wifi,
  Globe,
  AlertTriangle,
  Pencil,
  X,
} from 'lucide-react'
import { Button } from '@/components/ui/button'
import { Input } from '@/components/ui/input'
import { Label } from '@/components/ui/label'
import { toast } from '@/components/ui/toast'
import { cn } from '@/lib/utils'
import {
  uploadFirmware,
  deleteFirmware,
  pushFirmware,
  pushFirmwareDirect,
  updateFirmwareSignature,
} from '@/lib/api'
import { formatBytes, formatDate, WS_BASE } from './shared'
import type { EdgeDevice, FirmwareImage, FirmwareAckStatus, MqttStatus } from '@/lib/types'

interface FirmwareOtaSectionProps {
  firmwareImages: FirmwareImage[]
  mqttStatus: MqttStatus | null
  edgeDeviceId: string
  edgeDevices: EdgeDevice[]
  onImagesChange: (images: FirmwareImage[]) => void
}

export function FirmwareOtaSection({
  firmwareImages,
  mqttStatus,
  edgeDeviceId,
  edgeDevices,
  onImagesChange,
}: FirmwareOtaSectionProps) {
  const selectedDevice = edgeDevices.find((d) => d.id === edgeDeviceId) ?? null

  const [pushMethod, setPushMethod]     = useState<'mqtt' | 'http_push'>('mqtt')
  const [uploading, setUploading]       = useState(false)
  const [pushing, setPushing]           = useState(false)
  const [selectedFwId, setSelectedFwId] = useState<number | null>(null)
  // MQTT push: per-push signature (pre-populated from stored if available)
  const [signatureB64, setSignatureB64]       = useState('')
  // Upload form fields
  const [uploadLabel, setUploadLabel]         = useState('')
  const [uploadVersion, setUploadVersion]     = useState('')
  const [uploadSignatureB64, setUploadSignatureB64] = useState('')
  const [lastPushResult, setLastPushResult]   = useState<{ status: string; detail?: string } | null>(null)
  const [acks, setAcks]                       = useState<FirmwareAckStatus[]>([])
  // Inline signature editing
  const [editingSigId, setEditingSigId]       = useState<number | null>(null)
  const [editingSigValue, setEditingSigValue] = useState('')
  const [savingSig, setSavingSig]             = useState(false)
  const wsRef  = useRef<WebSocket | null>(null)
  const fileRef = useRef<HTMLInputElement>(null)

  useEffect(() => {
    const ws = new WebSocket(`${WS_BASE}/ws/firmware_ack`)
    wsRef.current = ws
    ws.onmessage = (ev) => {
      try {
        const msg = JSON.parse(ev.data)
        if (msg.type === 'ack' && msg.data) {
          setAcks((prev) => [...prev, msg.data as FirmwareAckStatus])
        }
      } catch { /* ignore */ }
    }
    return () => { ws.close() }
  }, [])

  // Pre-populate MQTT signature from stored value when selection changes
  useEffect(() => {
    const fw = firmwareImages.find((f) => f.id === selectedFwId)
    if (fw?.signature_b64) setSignatureB64(fw.signature_b64)
    else setSignatureB64('')
  }, [selectedFwId, firmwareImages])

  async function handleUpload() {
    const file = fileRef.current?.files?.[0]
    if (!file) {
      toast({ title: 'Select a .bin file first', variant: 'destructive' })
      return
    }
    setUploading(true)
    try {
      const fw = await uploadFirmware(
        file,
        uploadLabel,
        uploadVersion,
        undefined,
        uploadSignatureB64 || undefined,
      )
      onImagesChange([fw, ...firmwareImages])
      setSelectedFwId(fw.id)
      setUploadLabel('')
      setUploadVersion('')
      setUploadSignatureB64('')
      if (fileRef.current) fileRef.current.value = ''
      toast({ title: 'Firmware uploaded', variant: 'success' })
    } catch (e: unknown) {
      toast({
        title: 'Upload failed',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setUploading(false)
    }
  }

  async function handleSaveSignature(id: number) {
    setSavingSig(true)
    try {
      const updated = await updateFirmwareSignature(id, editingSigValue)
      onImagesChange(firmwareImages.map((fw) => fw.id === id ? updated : fw))
      setEditingSigId(null)
      toast({ title: 'Signature saved', variant: 'success' })
    } catch (e: unknown) {
      toast({
        title: 'Failed to save signature',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setSavingSig(false)
    }
  }

  async function handleDelete(id: number) {
    try {
      await deleteFirmware(id)
      const updated = firmwareImages.filter((fw) => fw.id !== id)
      onImagesChange(updated)
      if (selectedFwId === id) setSelectedFwId(null)
      toast({ title: 'Firmware deleted' })
    } catch (e: unknown) {
      toast({
        title: 'Delete failed',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    }
  }

  async function handleMqttPush() {
    if (!selectedFwId) {
      toast({ title: 'Select a firmware image first', variant: 'destructive' })
      return
    }
    setPushing(true)
    setAcks([])
    setLastPushResult(null)
    try {
      const result = await pushFirmware(selectedFwId, {
        signatureB64: signatureB64 || undefined,
        edgeDeviceId: edgeDeviceId || undefined,
      })
      setLastPushResult({ status: 'sent', detail: `URL: ${result.download_url}` })
      toast({ title: 'Firmware OTA trigger sent', variant: 'success' })
    } catch (e: unknown) {
      const msg = e instanceof Error ? e.message : 'Unknown error'
      setLastPushResult({ status: 'error', detail: msg })
      toast({ title: 'Push failed', description: msg, variant: 'destructive' })
    } finally {
      setPushing(false)
    }
  }

  async function handleHttpPush() {
    if (!selectedFwId) {
      toast({ title: 'Select a firmware image first', variant: 'destructive' })
      return
    }
    if (!edgeDeviceId) {
      toast({ title: 'Select a target gateway first', variant: 'destructive' })
      return
    }
    setPushing(true)
    setLastPushResult(null)
    try {
      const result = await pushFirmwareDirect(selectedFwId, edgeDeviceId)
      setLastPushResult({
        status: 'ok',
        detail: `Delivered to ${result.target_url} — device is rebooting.`,
      })
      toast({ title: 'Firmware delivered — device is rebooting', variant: 'success' })
    } catch (e: unknown) {
      const msg = e instanceof Error ? e.message : 'Unknown error'
      setLastPushResult({ status: 'error', detail: msg })
      toast({ title: 'HTTP push failed', description: msg, variant: 'destructive' })
    } finally {
      setPushing(false)
    }
  }

  const selectedFw = firmwareImages.find((fw) => fw.id === selectedFwId) ?? null

  return (
    <div className="flex flex-col gap-5">
      {/* ── Upload section ── */}
      <div className="flex flex-col gap-3">
        <Label className="text-sm font-semibold">Upload Firmware Binary</Label>
        <div className="flex flex-wrap items-end gap-3">
          <div className="flex flex-col gap-1.5">
            <Label className="text-xs text-muted-foreground">File (.bin)</Label>
            <input
              ref={fileRef}
              type="file"
              accept=".bin"
              className="text-sm file:mr-3 file:rounded-md file:border file:border-border file:bg-muted file:px-3 file:py-1.5 file:text-sm file:font-medium hover:file:bg-accent"
            />
          </div>
          <div className="flex flex-col gap-1.5">
            <Label className="text-xs text-muted-foreground">Label</Label>
            <Input
              value={uploadLabel}
              onChange={(e) => setUploadLabel(e.target.value)}
              placeholder="e.g. Release v1.2.3"
              className="w-40"
            />
          </div>
          <div className="flex flex-col gap-1.5">
            <Label className="text-xs text-muted-foreground">Version</Label>
            <Input
              value={uploadVersion}
              onChange={(e) => setUploadVersion(e.target.value)}
              placeholder="e.g. 1.2.3"
              className="w-28"
            />
          </div>
          <Button onClick={handleUpload} disabled={uploading} size="sm">
            {uploading ? <Loader2 className="h-4 w-4 animate-spin mr-1" /> : <Upload className="h-4 w-4 mr-1" />}
            Upload
          </Button>
        </div>
        <div className="flex flex-col gap-1.5">
          <Label className="text-xs text-muted-foreground">ECDSA Signature (base64, optional)</Label>
          <Input
            value={uploadSignatureB64}
            onChange={(e) => setUploadSignatureB64(e.target.value)}
            placeholder="Store signature at upload time for reuse across push methods"
            className="font-mono text-xs"
          />
          <p className="text-xs text-muted-foreground">
            Required for HTTP Push. 64-byte ECDSA P-256 over SHA-256 of the binary, base64-encoded.
          </p>
        </div>
      </div>

      {/* ── Firmware list ── */}
      {firmwareImages.length > 0 && (
        <div className="flex flex-col gap-2">
          <Label className="text-sm font-semibold">Select Firmware Image</Label>
          <div className="rounded-lg border border-border divide-y divide-border">
            {firmwareImages.map((fw) => (
              <div
                key={fw.id}
                className={cn(
                  'flex flex-col px-4 py-2.5 cursor-pointer transition-colors',
                  selectedFwId === fw.id ? 'bg-primary/5 border-l-2 border-l-primary' : 'hover:bg-muted/30'
                )}
                onClick={() => { if (editingSigId !== fw.id) setSelectedFwId(fw.id) }}
              >
                <div className="flex items-center gap-3">
                  <div className="flex-1 min-w-0">
                    <p className="text-sm font-medium truncate">
                      {fw.label || fw.filename}
                      {fw.signature_b64 ? (
                        <span className="ml-2 inline-flex items-center rounded-full bg-green-100 px-1.5 py-0.5 text-[10px] font-medium text-green-700">
                          signed
                        </span>
                      ) : (
                        <span className="ml-2 inline-flex items-center rounded-full bg-amber-100 px-1.5 py-0.5 text-[10px] font-medium text-amber-700">
                          no signature
                        </span>
                      )}
                    </p>
                    <p className="text-xs text-muted-foreground">
                      {fw.version && <span className="font-mono mr-2">v{fw.version}</span>}
                      {formatBytes(fw.size_bytes)} · sha256:{fw.sha256.slice(0, 12)}… · {formatDate(fw.uploaded_at)}
                    </p>
                  </div>
                  <button
                    onClick={(e) => {
                      e.stopPropagation()
                      setEditingSigId(fw.id)
                      setEditingSigValue(fw.signature_b64 ?? '')
                    }}
                    className="text-muted-foreground hover:text-primary p-1"
                    title="Edit signature"
                  >
                    <Pencil className="h-3.5 w-3.5" />
                  </button>
                  <button
                    onClick={(e) => { e.stopPropagation(); handleDelete(fw.id) }}
                    className="text-muted-foreground hover:text-destructive p-1"
                    title="Delete"
                  >
                    <Trash2 className="h-3.5 w-3.5" />
                  </button>
                </div>
                {editingSigId === fw.id && (
                  <div
                    className="mt-2 flex flex-col gap-1.5"
                    onClick={(e) => e.stopPropagation()}
                  >
                    <Input
                      value={editingSigValue}
                      onChange={(e) => setEditingSigValue(e.target.value)}
                      placeholder="ECDSA P-256 base64 signature"
                      className="font-mono text-xs"
                      autoFocus
                    />
                    <div className="flex gap-2">
                      <Button
                        size="sm"
                        onClick={() => handleSaveSignature(fw.id)}
                        disabled={savingSig}
                      >
                        {savingSig && <Loader2 className="h-3 w-3 mr-1 animate-spin" />}
                        Save
                      </Button>
                      <Button
                        size="sm"
                        variant="ghost"
                        onClick={() => setEditingSigId(null)}
                        disabled={savingSig}
                      >
                        <X className="h-3 w-3 mr-1" />
                        Cancel
                      </Button>
                    </div>
                  </div>
                )}
              </div>
            ))}
          </div>
        </div>
      )}

      {firmwareImages.length === 0 && (
        <p className="text-sm text-muted-foreground italic">No firmware images uploaded yet.</p>
      )}

      {/* ── Method tabs ── */}
      {selectedFw && (
        <div className="flex flex-col gap-0 border border-border rounded-lg overflow-hidden">
          <div className="flex border-b border-border bg-muted/20">
            <button
              className={cn(
                'flex items-center gap-2 px-5 py-2.5 text-sm font-medium border-b-2 transition-colors',
                pushMethod === 'mqtt'
                  ? 'border-primary text-foreground bg-background'
                  : 'border-transparent text-muted-foreground hover:text-foreground'
              )}
              onClick={() => setPushMethod('mqtt')}
            >
              <Wifi className="h-4 w-4" />
              MQTT
            </button>
            <button
              className={cn(
                'flex items-center gap-2 px-5 py-2.5 text-sm font-medium border-b-2 transition-colors',
                pushMethod === 'http_push'
                  ? 'border-primary text-foreground bg-background'
                  : 'border-transparent text-muted-foreground hover:text-foreground'
              )}
              onClick={() => setPushMethod('http_push')}
            >
              <Globe className="h-4 w-4" />
              HTTP Push
            </button>
          </div>

          <div className="p-4 flex flex-col gap-3">
            {/* ── MQTT tab ── */}
            {pushMethod === 'mqtt' && (
              <>
                <div className="flex flex-col gap-1.5">
                  <Label>ECDSA Signature (base64)</Label>
                  <Input
                    type="text"
                    value={signatureB64}
                    onChange={(e) => setSignatureB64(e.target.value)}
                    placeholder="Leave empty for eFuse-only verification"
                    className="font-mono text-xs"
                  />
                  <p className="text-xs text-muted-foreground">
                    {selectedFw.signature_b64
                      ? 'Pre-populated from stored signature. Override if needed.'
                      : '64-byte ECDSA P-256 signature over SHA-256, base64-encoded. Required when ATECC608B is present.'}
                  </p>
                </div>

                <Button
                  onClick={handleMqttPush}
                  disabled={pushing || !mqttStatus?.connected}
                  className="self-start"
                >
                  {pushing ? (
                    <Loader2 className="h-4 w-4 animate-spin mr-2" />
                  ) : (
                    <Send className="h-4 w-4 mr-2" />
                  )}
                  Push Firmware OTA
                </Button>

                {!mqttStatus?.connected && (
                  <p className="text-xs text-amber-600">Connect to MQTT broker first to push firmware.</p>
                )}
              </>
            )}

            {/* ── HTTP Push tab ── */}
            {pushMethod === 'http_push' && (
              <>
                <div className="text-xs text-muted-foreground">
                  <span className="font-medium">Push server: </span>
                  {selectedDevice?.push_server_url
                    ? <span className="font-mono">{selectedDevice.push_server_url}</span>
                    : <span className="text-amber-600">not configured</span>}
                </div>

                {!selectedDevice?.push_server_url && (
                  <div className="flex items-start gap-2 rounded-md border border-amber-200 bg-amber-50 px-3 py-2">
                    <AlertTriangle className="h-3.5 w-3.5 text-amber-600 mt-0.5 shrink-0" />
                    <p className="text-xs text-amber-800">
                      Device has no push server URL. Configure it on the Gateway settings page.
                    </p>
                  </div>
                )}

                {selectedDevice?.push_server_url && !selectedFw.signature_b64 && (
                  <div className="flex items-start gap-2 rounded-md border border-amber-200 bg-amber-50 px-3 py-2">
                    <AlertTriangle className="h-3.5 w-3.5 text-amber-600 mt-0.5 shrink-0" />
                    <p className="text-xs text-amber-800">
                      No ECDSA signature stored for this firmware. Re-upload with a signature or use MQTT push.
                    </p>
                  </div>
                )}

                <Button
                  onClick={handleHttpPush}
                  disabled={pushing || !selectedDevice?.push_server_url || !selectedFw.signature_b64}
                  className="self-start"
                >
                  {pushing ? (
                    <Loader2 className="h-4 w-4 animate-spin mr-2" />
                  ) : (
                    <Globe className="h-4 w-4 mr-2" />
                  )}
                  Push Firmware (HTTP)
                </Button>
              </>
            )}
          </div>
        </div>
      )}

      {/* ── Push result ── */}
      {lastPushResult && (
        <div className="flex flex-col gap-2 rounded-lg border border-border bg-muted/20 px-4 py-3">
          <div className="flex items-center gap-2">
            {lastPushResult.status === 'error' ? (
              <XCircle className="h-4 w-4 text-destructive shrink-0" />
            ) : lastPushResult.status === 'ok' ? (
              <CheckCircle2 className="h-4 w-4 text-green-500 shrink-0" />
            ) : lastPushResult.status === 'sent' ? (
              <CheckCircle2 className="h-4 w-4 text-blue-500 shrink-0" />
            ) : (
              <Clock className="h-4 w-4 text-muted-foreground shrink-0" />
            )}
            <span className="text-sm font-medium">
              {lastPushResult.status === 'sent'
                ? 'OTA trigger sent'
                : lastPushResult.status === 'ok'
                ? 'Firmware delivered'
                : lastPushResult.status}
            </span>
          </div>
          {lastPushResult.detail && (
            <p className="text-xs text-muted-foreground font-mono break-all">{lastPushResult.detail}</p>
          )}
          {acks.length > 0 && (
            <div className="flex flex-col gap-1 pt-1 border-t border-border">
              <p className="text-xs font-semibold text-muted-foreground">Device ACKs:</p>
              {acks.map((ack, i) => (
                <p key={i} className="text-xs font-mono text-muted-foreground">
                  {ack.status === 'ok' || ack.status === 'downloading'
                    ? `✓ ${ack.status}${ack.detail ? ` — ${ack.detail}` : ''}`
                    : `✗ ${ack.status}${ack.detail ? `: ${ack.detail}` : ''}`
                  }
                </p>
              ))}
            </div>
          )}
        </div>
      )}

      <div className="flex items-start gap-3 rounded-lg border border-blue-200 bg-blue-50/60 px-4 py-3">
        <Info className="h-4 w-4 text-blue-500 mt-0.5 shrink-0" />
        <div className="text-xs text-blue-800">
          <p className="font-semibold">Firmware OTA (A/B partition)</p>
          <p className="mt-1">
            <strong>MQTT:</strong> device downloads firmware from this server, verifies ECDSA signature,
            writes to inactive OTA partition, and reboots.{' '}
            <strong>HTTP Push:</strong> backend POSTs binary directly to the device&apos;s push server
            (port 8444); device verifies and reboots immediately.
          </p>
        </div>
      </div>
    </div>
  )
}
