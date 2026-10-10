// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useEffect, useRef, useState } from 'react'
import Link from 'next/link'
import {
  Upload,
  AlertTriangle,
  CheckCircle2,
  XCircle,
  Loader2,
  Clock,
  Info,
  ShieldCheck,
  Usb,
  Unplug,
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
import {
  pushConfigMqtt,
  getSerialPorts,
  getSerialStatus,
  connectSerial,
  disconnectSerial,
  pushConfigSerial,
  pushConfigurationMqtt,
  pushConfigurationSerial,
  validateConfiguration,
  validateConfig,
} from '@/lib/api'
import { cn } from '@/lib/utils'
import { configHasAtecc, StatusBadge } from './shared'
import type {
  ConfigRecord,
  EdgeDevice,
  MqttStatus,
  PushEvent,
  SerialPort,
  SerialStatus,
} from '@/lib/types'

// ── Config Push via MQTT ──────────────────────────────────────────────────────

interface ConfigMqttSectionProps {
  config: ConfigRecord | null
  mqttStatus: MqttStatus | null
  edgeDeviceId: string
  edgeDevices: EdgeDevice[]
  namedConfigId?: number
}

export function ConfigMqttSection({
  config,
  mqttStatus,
  edgeDeviceId,
  edgeDevices,
  namedConfigId,
}: ConfigMqttSectionProps) {
  const selectedDevice = edgeDevices.find((d) => d.id === edgeDeviceId)
  const [signingKey, setSigningKey] = useState('')
  const [pushing, setPushing]       = useState(false)
  const [lastPush, setLastPush]     = useState<PushEvent | null>(null)
  const [validating, setValidating] = useState(false)
  const [validationErrors, setValidationErrors] = useState<string[] | null>(null)

  const isConnected = mqttStatus?.connected === true
  const showAtecc   = config ? configHasAtecc(config) : false

  async function doValidate(): Promise<string[]> {
    try {
      const result = namedConfigId
        ? await validateConfiguration(namedConfigId)
        : config ? await validateConfig(config.config_json) : { errors: [] }
      setValidationErrors(result.errors)
      return result.errors
    } catch {
      return []
    }
  }

  async function handleValidate() {
    setValidating(true)
    setValidationErrors(null)
    try {
      const errors = await doValidate()
      if (errors.length === 0) {
        toast({ title: 'Configuration is valid', variant: 'default' })
      }
    } finally {
      setValidating(false)
    }
  }

  async function handlePush() {
    if (!isConnected) {
      toast({ title: 'Not connected to MQTT broker', variant: 'destructive' })
      return
    }
    setPushing(true)
    setLastPush(null)

    if (config) {
      await doValidate()
    }

    try {
      const hmac = signingKey.trim() || undefined
      const event = namedConfigId
        ? await pushConfigurationMqtt(namedConfigId, undefined, edgeDeviceId || undefined, hmac)
        : await pushConfigMqtt(config?.version, undefined, edgeDeviceId || undefined, hmac)
      setLastPush(event)
      toast({ title: 'Config pushed via MQTT', variant: 'success' })
    } catch (e: unknown) {
      toast({
        title: 'Push failed',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setPushing(false)
    }
  }

  return (
    <div className="flex flex-col gap-5">
      {showAtecc && (
        <div className="flex items-start gap-3 rounded-lg border border-amber-200 bg-amber-50 px-4 py-3">
          <AlertTriangle className="h-4 w-4 text-amber-600 mt-0.5 shrink-0" />
          <div className="text-sm text-amber-800">
            <p className="font-semibold">ATECC608C Required</p>
            <p className="text-xs mt-1">
              This configuration includes modules (aws_iot, azure_iot, gcp_wif, or sign_payload)
              that require an ATECC608C secure element on the device.
            </p>
          </div>
        </div>
      )}

      {config && (
        <div className="rounded-lg border border-border bg-muted/20 px-4 py-3 flex flex-wrap gap-4 text-sm">
          <div>
            <span className="text-muted-foreground text-xs">Config Version</span>
            <p className="font-mono font-semibold">v{config.version}</p>
          </div>
          {config.label && (
            <div>
              <span className="text-muted-foreground text-xs">Label</span>
              <p className="font-medium">{config.label}</p>
            </div>
          )}
          <div>
            <span className="text-muted-foreground text-xs">Pipelines</span>
            <p className="font-semibold">{config.config_json.pipelines?.length ?? 0}</p>
          </div>
          <div>
            <span className="text-muted-foreground text-xs">Sensors</span>
            <p className="font-semibold">{config.config_json.devices?.length ?? 0}</p>
          </div>
        </div>
      )}

      <div className="flex flex-col gap-1.5">
        <Label>HMAC Signing Key</Label>
        <Input
          type="password"
          value={signingKey}
          onChange={(e) => setSigningKey(e.target.value)}
          placeholder="64-character hex string (optional — falls back to Settings)"
          maxLength={64}
        />
        <p className="text-xs text-muted-foreground">
          {signingKey.trim()
            ? 'Using on-the-fly key for this push (not stored).'
            : selectedDevice?.hmac_key_configured
              ? <>Using key from <Link href={`/edge-devices/${encodeURIComponent(edgeDeviceId)}`} className="underline">{edgeDeviceId}</Link>.</>
              : 'No key provided. Enter a key above or configure one on the target gateway.'
          }
        </p>
      </div>

      <div className="flex flex-col gap-3">
        <div className="flex items-center gap-2">
          <Button
            variant="outline"
            onClick={handleValidate}
            disabled={validating || !config}
            size="sm"
          >
            {validating ? <Loader2 className="h-4 w-4 mr-1 animate-spin" /> : <ShieldCheck className="h-4 w-4 mr-1" />}
            Validate
          </Button>
        </div>

        {validationErrors !== null && (
          <div className={`rounded-lg border px-4 py-3 ${validationErrors.length === 0 ? 'border-green-200 bg-green-50' : 'border-amber-200 bg-amber-50'}`}>
            {validationErrors.length === 0 ? (
              <div className="flex items-center gap-2 text-sm text-green-700">
                <CheckCircle2 className="h-4 w-4" />
                Configuration is valid
              </div>
            ) : (
              <div className="space-y-2">
                <div className="flex items-center gap-2 text-sm font-medium text-amber-800">
                  <AlertTriangle className="h-4 w-4" />
                  {validationErrors.length} validation error{validationErrors.length > 1 ? 's' : ''}
                </div>
                <ul className="list-disc pl-5 text-xs text-amber-700 space-y-1">
                  {validationErrors.map((e, i) => <li key={i}>{e}</li>)}
                </ul>
              </div>
            )}
          </div>
        )}

        <Button onClick={handlePush} disabled={!isConnected || pushing || !config || (!signingKey.trim() && !selectedDevice?.hmac_key_configured)} size="lg">
          {pushing ? (
            <Loader2 className="h-4 w-4 mr-2 animate-spin" />
          ) : (
            <Upload className="h-4 w-4 mr-2" />
          )}
          Push Config via MQTT
        </Button>

        {lastPush && (
          <div className="rounded-lg border border-border bg-muted/20 px-4 py-3 flex flex-col gap-2">
            <div className="flex items-center gap-2">
              {lastPush.status === 'ack_ok' ? (
                <CheckCircle2 className="h-4 w-4 text-green-500" />
              ) : lastPush.status === 'error' || lastPush.status === 'ack_failed' ? (
                <XCircle className="h-4 w-4 text-destructive" />
              ) : (
                <Clock className="h-4 w-4 text-muted-foreground" />
              )}
              <span className="text-sm font-medium">Push {lastPush.status.replace('_', ' ')}</span>
              <StatusBadge status={lastPush.status} />
            </div>
            {lastPush.error_message && (
              <p className="text-xs text-destructive">{lastPush.error_message}</p>
            )}
            {lastPush.ack_payload && (
              <pre className="text-xs font-mono bg-muted rounded px-2 py-1 overflow-x-auto">
                {JSON.stringify(lastPush.ack_payload, null, 2)}
              </pre>
            )}
          </div>
        )}

        <div className="flex items-start gap-3 rounded-lg border border-blue-200 bg-blue-50/60 px-4 py-3">
          <Info className="h-4 w-4 text-blue-500 mt-0.5 shrink-0" />
          <div className="text-xs text-blue-800">
            <p className="font-semibold">Writes OTA layer (MQTT OTA)</p>
            <p className="mt-1">
              Changes are applied without rebooting the device. The device will continue running
              with the new configuration immediately after acknowledgment.
            </p>
          </div>
        </div>
      </div>
    </div>
  )
}

// ── Config Push via Serial ────────────────────────────────────────────────────

interface SerialTabProps {
  config: ConfigRecord | null
  edgeDeviceId: string
  namedConfigId?: number
}

export function SerialTab({ config, edgeDeviceId, namedConfigId }: SerialTabProps) {
  const [ports, setPorts]               = useState<SerialPort[]>([])
  const [selectedPort, setSelectedPort] = useState('')
  const [baud, setBaud]                 = useState('115200')
  const [serialStatus, setSerialStatus] = useState<SerialStatus | null>(null)
  const [connecting, setConnecting]     = useState(false)
  const [pushing, setPushing]           = useState(false)
  const [output, setOutput]             = useState<string[]>([])
  const [loadingPorts, setLoadingPorts] = useState(true)
  const [validating, setValidating]     = useState(false)
  const [validationErrors, setValidationErrors] = useState<string[] | null>(null)
  const terminalRef = useRef<HTMLDivElement>(null)

  useEffect(() => {
    Promise.all([getSerialPorts(), getSerialStatus()])
      .then(([p, s]) => {
        setPorts(p)
        setSerialStatus(s)
        if (p.length > 0) setSelectedPort(p[0].device)
      })
      .catch(() => {})
      .finally(() => setLoadingPorts(false))
  }, [])

  useEffect(() => {
    if (terminalRef.current) {
      terminalRef.current.scrollTop = terminalRef.current.scrollHeight
    }
  }, [output])

  const isConnected = serialStatus?.connected === true

  function appendOutput(line: string) {
    setOutput((prev) => [...prev.slice(-200), line])
  }

  async function handleConnect() {
    if (isConnected) {
      setConnecting(true)
      try {
        const status = await disconnectSerial()
        setSerialStatus(status)
        appendOutput('[Disconnected]')
        toast({ title: 'Serial disconnected' })
      } catch (e: unknown) {
        toast({
          title: 'Disconnect failed',
          description: e instanceof Error ? e.message : 'Unknown error',
          variant: 'destructive',
        })
      } finally {
        setConnecting(false)
      }
    } else {
      if (!selectedPort) {
        toast({ title: 'Select a serial port', variant: 'destructive' })
        return
      }
      setConnecting(true)
      try {
        const status = await connectSerial(selectedPort, parseInt(baud, 10))
        setSerialStatus(status)
        appendOutput(`[Connected to ${selectedPort} @ ${baud}]`)
        toast({ title: 'Serial connected', variant: 'success' })
      } catch (e: unknown) {
        toast({
          title: 'Connection failed',
          description: e instanceof Error ? e.message : 'Unknown error',
          variant: 'destructive',
        })
      } finally {
        setConnecting(false)
      }
    }
  }

  async function doValidate(): Promise<string[]> {
    try {
      const result = namedConfigId
        ? await validateConfiguration(namedConfigId)
        : config ? await validateConfig(config.config_json) : { errors: [] }
      setValidationErrors(result.errors)
      return result.errors
    } catch {
      return []
    }
  }

  async function handleValidate() {
    setValidating(true)
    setValidationErrors(null)
    try {
      const errors = await doValidate()
      if (errors.length === 0) {
        toast({ title: 'Configuration is valid', variant: 'default' })
      }
    } finally {
      setValidating(false)
    }
  }

  async function handlePush() {
    if (!isConnected) {
      toast({ title: 'Not connected to serial port', variant: 'destructive' })
      return
    }
    setPushing(true)
    appendOutput('[Pushing config via serial…]')

    if (config) {
      await doValidate()
    }

    try {
      const event = namedConfigId
        ? await pushConfigurationSerial(namedConfigId, edgeDeviceId || undefined)
        : await pushConfigSerial(config?.version, selectedPort, edgeDeviceId || undefined)
      appendOutput(`[Push ${event.status}: ${event.error_message ?? 'OK'}]`)
      toast({ title: 'Config pushed via serial', variant: 'success' })
    } catch (e: unknown) {
      const msg = e instanceof Error ? e.message : 'Unknown error'
      appendOutput(`[Push failed: ${msg}]`)
      toast({ title: 'Push failed', description: msg, variant: 'destructive' })
    } finally {
      setPushing(false)
    }
  }

  return (
    <div className="flex flex-col gap-5">
      <div className="flex flex-col gap-3">
        <div className="flex flex-wrap gap-3">
          <div className="flex flex-col gap-1.5 flex-1 min-w-[180px]">
            <Label>Serial Port</Label>
            {loadingPorts ? (
              <div className="flex items-center gap-2 h-10 text-sm text-muted-foreground">
                <Loader2 className="h-4 w-4 animate-spin" />
                Detecting ports…
              </div>
            ) : ports.length === 0 ? (
              <p className="text-sm text-muted-foreground italic">No serial ports detected.</p>
            ) : (
              <Select
                value={selectedPort}
                onValueChange={setSelectedPort}
                disabled={isConnected || connecting}
              >
                <SelectTrigger>
                  <SelectValue placeholder="Select port…" />
                </SelectTrigger>
                <SelectContent>
                  {ports.map((p) => (
                    <SelectItem key={p.device} value={p.device}>
                      {p.device}{p.description ? ` — ${p.description}` : ''}
                    </SelectItem>
                  ))}
                </SelectContent>
              </Select>
            )}
          </div>
          <div className="flex flex-col gap-1.5 w-36">
            <Label>Baud Rate</Label>
            <Select value={baud} onValueChange={setBaud} disabled={isConnected || connecting}>
              <SelectTrigger>
                <SelectValue />
              </SelectTrigger>
              <SelectContent>
                {['9600', '19200', '38400', '57600', '115200', '230400'].map((b) => (
                  <SelectItem key={b} value={b}>{b}</SelectItem>
                ))}
              </SelectContent>
            </Select>
          </div>
          <div className="flex flex-col justify-end gap-1.5">
            <Label className="invisible">Connect</Label>
            <Button
              onClick={handleConnect}
              disabled={connecting || (!isConnected && !selectedPort)}
              variant={isConnected ? 'outline' : 'default'}
              className={isConnected ? 'border-green-300 text-green-700 hover:bg-green-50' : ''}
            >
              {connecting ? (
                <Loader2 className="h-4 w-4 mr-2 animate-spin" />
              ) : isConnected ? (
                <Unplug className="h-4 w-4 mr-2" />
              ) : (
                <Usb className="h-4 w-4 mr-2" />
              )}
              {isConnected ? 'Disconnect' : 'Connect'}
            </Button>
          </div>
        </div>

        <div className="flex items-center gap-2">
          <div
            className={cn(
              'h-2 w-2 rounded-full',
              isConnected
                ? 'bg-green-500'
                : serialStatus?.error
                ? 'bg-destructive'
                : 'bg-muted-foreground/40'
            )}
          />
          <span className="text-xs text-muted-foreground">
            {isConnected
              ? `Connected to ${serialStatus?.port ?? selectedPort} @ ${serialStatus?.baud_rate ?? baud}`
              : serialStatus?.error
              ? `Error: ${serialStatus.error}`
              : 'Disconnected'}
          </span>
        </div>
      </div>

      <div className="flex items-center gap-2">
        <Button
          variant="outline"
          onClick={handleValidate}
          disabled={validating || !config}
          size="sm"
        >
          {validating ? <Loader2 className="h-4 w-4 mr-1 animate-spin" /> : <ShieldCheck className="h-4 w-4 mr-1" />}
          Validate
        </Button>
      </div>

      {validationErrors !== null && (
        <div className={`rounded-lg border px-4 py-3 ${validationErrors.length === 0 ? 'border-green-200 bg-green-50' : 'border-amber-200 bg-amber-50'}`}>
          {validationErrors.length === 0 ? (
            <div className="flex items-center gap-2 text-sm text-green-700">
              <CheckCircle2 className="h-4 w-4" />
              Configuration is valid
            </div>
          ) : (
            <div className="space-y-2">
              <div className="flex items-center gap-2 text-sm font-medium text-amber-800">
                <AlertTriangle className="h-4 w-4" />
                {validationErrors.length} validation error{validationErrors.length > 1 ? 's' : ''}
              </div>
              <ul className="list-disc pl-5 text-xs text-amber-700 space-y-1">
                {validationErrors.map((e, i) => <li key={i}>{e}</li>)}
              </ul>
            </div>
          )}
        </div>
      )}

      <Button onClick={handlePush} disabled={!isConnected || pushing || !config} size="lg">
        {pushing ? (
          <Loader2 className="h-4 w-4 mr-2 animate-spin" />
        ) : (
          <Upload className="h-4 w-4 mr-2" />
        )}
        Push Config via Serial
      </Button>

      <div className="flex flex-col gap-1.5">
        <div className="flex items-center justify-between">
          <Label className="text-xs">Serial Output</Label>
          <button
            className="text-xs text-muted-foreground hover:text-foreground"
            onClick={() => setOutput([])}
          >
            Clear
          </button>
        </div>
        <div
          ref={terminalRef}
          className="h-48 rounded-lg border border-zinc-700 bg-zinc-950 text-zinc-200 font-mono text-xs p-3 overflow-y-auto"
        >
          {output.length === 0 ? (
            <span className="text-zinc-600">No output yet…</span>
          ) : (
            output.map((line, i) => (
              <div key={i} className="leading-relaxed whitespace-pre-wrap">{line}</div>
            ))
          )}
        </div>
      </div>

      <div className="flex items-start gap-3 rounded-lg border border-blue-200 bg-blue-50/60 px-4 py-3">
        <Info className="h-4 w-4 text-blue-500 mt-0.5 shrink-0" />
        <div className="text-xs text-blue-800">
          <p className="font-semibold">Writes user NVS layer (Serial CLI)</p>
          <p className="mt-1">
            Config is written to the device&apos;s user NVS partition over the serial CLI.
            A reboot may be required for all changes to take effect.
          </p>
        </div>
      </div>
    </div>
  )
}
