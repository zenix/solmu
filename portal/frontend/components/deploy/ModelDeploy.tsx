// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useCallback, useEffect, useRef, useState } from 'react'
import Link from 'next/link'
import {
  Send,
  CheckCircle2,
  XCircle,
  Loader2,
  Info,
  Brain,
  Wifi,
  Globe,
  AlertTriangle,
} from 'lucide-react'
import { Button } from '@/components/ui/button'
import { Input } from '@/components/ui/input'
import { Label } from '@/components/ui/label'
import {
  Select,
  SelectContent,
  SelectItem,
  SelectTrigger,
  SelectValue,
} from '@/components/ui/select'
import { toast } from '@/components/ui/toast'
import { cn } from '@/lib/utils'
import { pushModel, pushModelDirect } from '@/lib/api'
import { formatBytes, WS_BASE } from './shared'
import type { EdgeDevice, MqttStatus, TfliteModel, ModelPushStatus } from '@/lib/types'

interface ModelOtaSectionProps {
  models: TfliteModel[]
  mqttStatus: MqttStatus | null
  edgeDeviceId: string
  edgeDevices: EdgeDevice[]
}

export function ModelOtaSection({ models, mqttStatus, edgeDeviceId, edgeDevices }: ModelOtaSectionProps) {
  const selectedDevice = edgeDevices.find((d) => d.id === edgeDeviceId) ?? null

  const [pushMethod, setPushMethod]           = useState<'mqtt' | 'http_push'>('mqtt')
  const [selectedModelId, setSelectedModelId] = useState<string>('')
  const [topicPrefix, setTopicPrefix]         = useState('config')
  const [hmacKey, setHmacKey]                 = useState('')
  const [pushing, setPushing]                 = useState(false)
  const [sessionId, setSessionId]             = useState<string | null>(null)
  const [acks, setAcks]                       = useState<ModelPushStatus[]>([])
  const [finalStatus, setFinalStatus]         = useState<'ok' | 'error' | null>(null)
  const [totalChunks, setTotalChunks]         = useState(0)
  const [httpResult, setHttpResult]           = useState<{ status: string; detail?: string } | null>(null)
  const wsRef = useRef<WebSocket | null>(null)

  const isConnected = mqttStatus?.connected === true
  const hasAnyHmacKey = Boolean(hmacKey.trim()) || Boolean(selectedDevice?.hmac_key_configured)

  const openAckSocket = useCallback((sid: string) => {
    if (wsRef.current) wsRef.current.close()
    const ws = new WebSocket(`${WS_BASE}/ws/model_ack`)
    wsRef.current = ws

    ws.onmessage = (event) => {
      try {
        const msg = JSON.parse(event.data)
        if (msg.type === 'ping') return

        const ack = msg.data as ModelPushStatus
        if (ack.session_id !== sid) return

        setAcks((prev) => [...prev, ack])

        if (ack.status === 'chunk_ok' && ack.total_chunks !== undefined) {
          setTotalChunks(ack.total_chunks)
        }
        if (ack.status === 'ok') {
          setFinalStatus('ok')
          setPushing(false)
          ws.close()
        } else if (
          ack.status === 'error' ||
          ack.status === 'sha256_failed' ||
          ack.status === 'hmac_failed'
        ) {
          setFinalStatus('error')
          setPushing(false)
          ws.close()
        }
      } catch { /* ignore parse error */ }
    }

    ws.onerror = () => {
      toast({
        title: 'WebSocket error',
        description: 'Lost connection to model ack stream.',
        variant: 'destructive',
      })
    }
  }, [])

  useEffect(() => () => { wsRef.current?.close() }, [])

  async function handleMqttPush() {
    if (!isConnected) {
      toast({ title: 'Not connected to MQTT broker', variant: 'destructive' })
      return
    }
    if (!selectedModelId) {
      toast({ title: 'Select a model to push', variant: 'destructive' })
      return
    }
    setAcks([])
    setFinalStatus(null)
    setTotalChunks(0)
    setPushing(true)
    try {
      const res = await pushModel(Number(selectedModelId), {
        topicPrefix:   topicPrefix || 'config',
        hmacKeyHex:    hmacKey.trim() || undefined,
        edgeDeviceId:  edgeDeviceId || undefined,
      })
      setSessionId(res.session_id)
      openAckSocket(res.session_id)
      toast({ title: `Model push started — session ${res.session_id.slice(0, 8)}…` })
    } catch (err: unknown) {
      toast({
        title: 'Push failed',
        description: err instanceof Error ? err.message : 'Push failed',
        variant: 'destructive',
      })
      setPushing(false)
    }
  }

  async function handleHttpPush() {
    if (!selectedModelId) {
      toast({ title: 'Select a model to push', variant: 'destructive' })
      return
    }
    if (!edgeDeviceId) {
      toast({ title: 'Select a target gateway first', variant: 'destructive' })
      return
    }
    setPushing(true)
    setHttpResult(null)
    try {
      const res = await pushModelDirect(Number(selectedModelId), edgeDeviceId)
      setHttpResult({
        status: 'ok',
        detail: `Delivered to ${res.target_url} — pipeline is reloading.`,
      })
      toast({ title: 'Model delivered — pipeline reloading', variant: 'success' })
    } catch (err: unknown) {
      const msg = err instanceof Error ? err.message : 'Push failed'
      setHttpResult({ status: 'error', detail: msg })
      toast({ title: 'HTTP push failed', description: msg, variant: 'destructive' })
    } finally {
      setPushing(false)
    }
  }

  const selectedModel = models.find((m) => m.id === Number(selectedModelId))
  const chunkOks      = acks.filter((a) => a.status === 'chunk_ok').length
  const progressPct   = totalChunks > 0 ? Math.round((chunkOks / totalChunks) * 100) : 0

  if (models.length === 0) {
    return (
      <div className="flex flex-col items-center gap-3 py-8 text-muted-foreground">
        <Brain className="h-10 w-10 opacity-30" />
        <p className="text-sm">No models uploaded yet.</p>
        <Button variant="outline" size="sm" asChild>
          <Link href="/models/new">Upload a model</Link>
        </Button>
      </div>
    )
  }

  return (
    <div className="flex flex-col gap-5">
      {/* ── Model selector ── */}
      <div className="flex flex-col gap-1.5">
        <Label>TFLite Model</Label>
        <Select
          value={selectedModelId}
          onValueChange={setSelectedModelId}
          disabled={pushing}
        >
          <SelectTrigger>
            <SelectValue placeholder="Select a model…" />
          </SelectTrigger>
          <SelectContent>
            {models.map((m) => (
              <SelectItem key={m.id} value={String(m.id)}>
                {m.filename} — {formatBytes(m.size_bytes)}
              </SelectItem>
            ))}
          </SelectContent>
        </Select>
        {selectedModel && (
          <p className="text-xs text-muted-foreground font-mono">
            SHA-256: {selectedModel.sha256.slice(0, 16)}…
          </p>
        )}
      </div>

      {/* ── Method tabs ── */}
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
                <Label>Topic Prefix</Label>
                <Input
                  value={topicPrefix}
                  placeholder="config"
                  onChange={(e) => setTopicPrefix(e.target.value)}
                  disabled={pushing}
                />
                <p className="text-xs text-muted-foreground">
                  Chunks will be published to{' '}
                  <code className="font-mono">{topicPrefix || 'config'}/model_chunk</code>
                </p>
              </div>

              <div className="flex flex-col gap-1.5">
                <Label>HMAC Signing Key</Label>
                <Input
                  type="password"
                  value={hmacKey}
                  onChange={(e) => setHmacKey(e.target.value)}
                  placeholder="64-character hex string (optional — falls back to Settings)"
                  maxLength={64}
                />
                <p className="text-xs text-muted-foreground">
                  {hmacKey.trim()
                    ? 'Using on-the-fly key for this push (not stored).'
                    : selectedDevice?.hmac_key_configured
                      ? <>Using key from <Link href={`/edge-devices/${encodeURIComponent(edgeDeviceId)}`} className="underline">{edgeDeviceId}</Link>.</>
                      : 'No key provided. Enter a key above or configure one on the target gateway.'
                  }
                </p>
              </div>

              <Button
                onClick={handleMqttPush}
                disabled={!isConnected || pushing || !selectedModelId || !hasAnyHmacKey}
                className="self-start"
              >
                {pushing ? (
                  <Loader2 className="h-4 w-4 mr-2 animate-spin" />
                ) : (
                  <Send className="h-4 w-4 mr-2" />
                )}
                Push Model via MQTT OTA
              </Button>

              {(sessionId || finalStatus) && (
                <div className="rounded-lg border border-border p-4 space-y-3">
                  <div className="flex items-center justify-between">
                    <h3 className="font-semibold text-sm">
                      OTA Progress
                      {sessionId && (
                        <span className="ml-2 font-mono text-xs text-muted-foreground">
                          {sessionId.slice(0, 12)}…
                        </span>
                      )}
                    </h3>
                    {finalStatus === 'ok' && (
                      <span className="flex items-center gap-1.5 text-xs font-medium text-green-600">
                        <CheckCircle2 className="h-4 w-4" /> Complete
                      </span>
                    )}
                    {finalStatus === 'error' && (
                      <span className="flex items-center gap-1.5 text-xs font-medium text-destructive">
                        <XCircle className="h-4 w-4" /> Failed
                      </span>
                    )}
                  </div>

                  {totalChunks > 0 && (
                    <div className="space-y-1">
                      <div className="flex justify-between text-xs text-muted-foreground">
                        <span>{chunkOks} / {totalChunks} chunks</span>
                        <span>{progressPct}%</span>
                      </div>
                      <div className="h-2 rounded-full bg-muted overflow-hidden">
                        <div
                          className={`h-full rounded-full transition-all duration-300 ${
                            finalStatus === 'error' ? 'bg-destructive' : 'bg-primary'
                          }`}
                          style={{ width: `${progressPct}%` }}
                        />
                      </div>
                    </div>
                  )}

                  <div className="max-h-40 overflow-y-auto space-y-1 rounded bg-muted/40 p-3">
                    {acks.length === 0 && (
                      <p className="text-xs text-muted-foreground italic">Waiting for device acks…</p>
                    )}
                    {acks.map((ack, i) => (
                      <p key={i} className="text-xs font-mono text-muted-foreground">
                        {ack.status === 'chunk_ok'
                          ? `✓ Chunk ${(ack.chunk_index ?? 0) + 1}${ack.total_chunks ? `/${ack.total_chunks}` : ''} written`
                          : ack.status === 'ok'
                          ? `✓ Model installed — ${ack.bytes_written?.toLocaleString() ?? '?'} bytes`
                          : `✗ ${ack.status}${ack.detail ? `: ${ack.detail}` : ''}`
                        }
                      </p>
                    ))}
                  </div>
                </div>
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

              {selectedDevice?.push_server_url && !selectedDevice?.hmac_key_configured && (
                <div className="flex items-start gap-2 rounded-md border border-amber-200 bg-amber-50 px-3 py-2">
                  <AlertTriangle className="h-3.5 w-3.5 text-amber-600 mt-0.5 shrink-0" />
                  <p className="text-xs text-amber-800">
                    No HMAC key configured for this device. HMAC-SHA256 signing is required for model push.
                  </p>
                </div>
              )}

              <p className="text-xs text-muted-foreground">
                The HMAC signing key is taken from the device record (ATECC slot 1). No manual key entry needed.
              </p>

              <Button
                onClick={handleHttpPush}
                disabled={
                  pushing ||
                  !selectedModelId ||
                  !selectedDevice?.push_server_url ||
                  !selectedDevice?.hmac_key_configured
                }
                className="self-start"
              >
                {pushing ? (
                  <Loader2 className="h-4 w-4 mr-2 animate-spin" />
                ) : (
                  <Globe className="h-4 w-4 mr-2" />
                )}
                Push Model (HTTP)
              </Button>

              {httpResult && (
                <div className="flex items-start gap-2 rounded-md border border-border bg-muted/20 px-3 py-2">
                  {httpResult.status === 'ok' ? (
                    <CheckCircle2 className="h-4 w-4 text-green-500 mt-0.5 shrink-0" />
                  ) : (
                    <XCircle className="h-4 w-4 text-destructive mt-0.5 shrink-0" />
                  )}
                  <p className="text-xs font-mono text-muted-foreground break-all">{httpResult.detail}</p>
                </div>
              )}
            </>
          )}
        </div>
      </div>

      <div className="flex items-start gap-3 rounded-lg border border-blue-200 bg-blue-50/60 px-4 py-3">
        <Info className="h-4 w-4 text-blue-500 mt-0.5 shrink-0" />
        <div className="text-xs text-blue-800">
          <p className="font-semibold">Flash partition OTA</p>
          <p className="mt-1">
            <strong>MQTT:</strong> device receives chunks, verifies SHA-256 + HMAC, erases{' '}
            <code className="font-mono">tflite_model</code> partition, writes binary, reloads pipeline.{' '}
            <strong>HTTP Push:</strong> backend POSTs binary directly to device push server; device verifies
            HMAC and reloads pipeline immediately.
          </p>
        </div>
      </div>
    </div>
  )
}
