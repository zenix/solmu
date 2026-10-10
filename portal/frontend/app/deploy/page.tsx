// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useEffect, useState } from 'react'
import Link from 'next/link'
import {
  Wifi,
  Usb,
  Upload,
  Loader2,
  Brain,
  HardDriveDownload,
  AlertTriangle,
} from 'lucide-react'
import { Button } from '@/components/ui/button'
import {
  Select,
  SelectContent,
  SelectItem,
  SelectTrigger,
  SelectValue,
} from '@/components/ui/select'
import { toast } from '@/components/ui/toast'
import { cn } from '@/lib/utils'
import {
  getSettings,
  getMqttStatus,
  connectMqtt,
  disconnectMqtt,
  getEdgeDevices,
  listModels,
  listFirmware,
  listConfigurations,
  getConfigurationCurrentConfig,
  getConfigurationPushHistory,
} from '@/lib/api'
import type {
  ConfigRecord,
  AppSettings,
  EdgeDevice,
  FirmwareImage,
  MqttStatus,
  PushEvent,
  TfliteModel,
  NamedConfiguration,
} from '@/lib/types'

import { EdgeDeviceSelector } from '@/components/deploy/EdgeDeviceSelector'
import { MqttConnectPanel } from '@/components/deploy/MqttConnectPanel'
import { ConfigMqttSection, SerialTab } from '@/components/deploy/ConfigDeploy'
import { ModelOtaSection } from '@/components/deploy/ModelDeploy'
import { FirmwareOtaSection } from '@/components/deploy/FirmwareDeploy'
import { PushHistory } from '@/components/deploy/PushHistory'

const LS_DEPLOY_CONFIG_KEY = 'iotgw:selectedDeployConfigId'

// ── Step indicator ───────────────────────────────────────────────────────────

function StepIndicator({ step }: { step: 'payload' | 'target' | 'push' }) {
  const steps = [
    { key: 'payload', label: 'Select payload' },
    { key: 'target', label: 'Choose target gateway' },
    { key: 'push', label: 'Connect & push' },
  ] as const

  const currentIdx = steps.findIndex((s) => s.key === step)

  return (
    <div className="flex items-center gap-2 text-xs text-muted-foreground">
      {steps.map((s, i) => (
        <React.Fragment key={s.key}>
          <span
            className={cn(
              'inline-flex items-center gap-1.5 rounded-full px-2.5 py-1 font-medium transition-colors',
              i <= currentIdx
                ? 'bg-primary/10 text-primary'
                : 'bg-muted text-muted-foreground'
            )}
          >
            <span className={cn(
              'flex h-4 w-4 items-center justify-center rounded-full text-[10px] font-bold',
              i <= currentIdx
                ? 'bg-primary text-primary-foreground'
                : 'bg-muted-foreground/30 text-muted-foreground'
            )}>
              {i + 1}
            </span>
            {s.label}
          </span>
          {i < steps.length - 1 && (
            <span className="text-muted-foreground/30">→</span>
          )}
        </React.Fragment>
      ))}
    </div>
  )
}

// ── Main Deploy Page ──────────────────────────────────────────────────────────

export default function DeployPage() {
  const [payloadType, setPayloadType] = useState<'config' | 'model' | 'firmware'>('config')
  const [tab, setTab]                 = useState<'mqtt' | 'serial'>('mqtt')
  const [config, setConfig]           = useState<ConfigRecord | null>(null)
  const [settings, setSettings]       = useState<AppSettings | null>(null)
  const [pushHistory, setPushHistory] = useState<PushEvent[]>([])
  const [edgeDevices, setEdgeDevices] = useState<EdgeDevice[]>([])
  const [models, setModels]           = useState<TfliteModel[]>([])
  const [fwImages, setFwImages]       = useState<FirmwareImage[]>([])
  const [edgeDeviceId, setEdgeDeviceId] = useState('')
  const [loading, setLoading]         = useState(true)
  const [namedConfigs, setNamedConfigs] = useState<NamedConfiguration[]>([])
  const [selectedConfigId, setSelectedConfigId] = useState<number | null>(null)

  // Shared MQTT connection state
  const [broker, setBroker]             = useState('')
  const [mqttStatus, setMqttStatus]     = useState<MqttStatus | null>(null)
  const [mqttConnecting, setMqttConnecting] = useState(false)

  useEffect(() => {
    Promise.allSettled([
      getSettings(),
      listConfigurations(),
      getEdgeDevices(),
      listModels(),
      listFirmware(),
      getMqttStatus(),
    ])
      .then(([sData, ncsData, devsData, mdlsData, fwData, mqData]) => {
        const s = sData.status === 'fulfilled' ? sData.value : null
        const ncs = ncsData.status === 'fulfilled' ? ncsData.value : []
        const devs = devsData.status === 'fulfilled' ? devsData.value : []
        const mdls = mdlsData.status === 'fulfilled' ? mdlsData.value : []
        const fws = fwData.status === 'fulfilled' ? fwData.value : []
        const mq = mqData.status === 'fulfilled' ? mqData.value : null

        setSettings(s)
        setEdgeDevices(devs)
        setModels(mdls)
        setFwImages(fws as FirmwareImage[])
        if (mq) setMqttStatus(mq)
        setBroker(s?.default_mqtt_broker ?? '')

        const ncList = ncs as NamedConfiguration[]
        setNamedConfigs(ncList)
        if (ncList.length > 0) {
          const saved = typeof window !== 'undefined' ? localStorage.getItem(LS_DEPLOY_CONFIG_KEY) : null
          const savedId = saved ? Number(saved) : null
          const initial = (savedId && ncList.find((c) => c.id === savedId)) ? savedId : ncList[0].id
          setSelectedConfigId(initial)
          Promise.allSettled([
            getConfigurationCurrentConfig(initial),
            getConfigurationPushHistory(initial, 10),
          ]).then(([ncCfg, ncHist]) => {
            if (ncCfg.status === 'fulfilled') setConfig(ncCfg.value as ConfigRecord)
            if (ncHist.status === 'fulfilled') setPushHistory(ncHist.value as PushEvent[])
          })
        }
      })
      .finally(() => setLoading(false))
  }, [])

  async function handleConfigSelect(value: string) {
    const id = Number(value)
    setSelectedConfigId(id)
    if (typeof window !== 'undefined') {
      localStorage.setItem(LS_DEPLOY_CONFIG_KEY, String(id))
    }
    try {
      const [ncCfg, ncHist] = await Promise.all([
        getConfigurationCurrentConfig(id),
        getConfigurationPushHistory(id, 10),
      ])
      setConfig(ncCfg)
      setPushHistory(ncHist)
    } catch { /* ignore */ }
  }

  async function handleMqttConnect() {
    if (mqttStatus?.connected) {
      setMqttConnecting(true)
      try {
        const status = await disconnectMqtt()
        setMqttStatus(status)
        toast({ title: 'MQTT disconnected' })
      } catch (e: unknown) {
        toast({
          title: 'Disconnect failed',
          description: e instanceof Error ? e.message : 'Unknown error',
          variant: 'destructive',
        })
      } finally {
        setMqttConnecting(false)
      }
    } else {
      if (!broker.trim()) {
        toast({ title: 'Broker URL is required', variant: 'destructive' })
        return
      }
      setMqttConnecting(true)
      try {
        const status = await connectMqtt(broker.trim())
        setMqttStatus(status)
        toast({ title: 'MQTT connected', variant: 'success' })
      } catch (e: unknown) {
        toast({
          title: 'Connection failed',
          description: e instanceof Error ? e.message : 'Unknown error',
          variant: 'destructive',
        })
      } finally {
        setMqttConnecting(false)
      }
    }
  }

  const selectedNc = namedConfigs.find((c) => c.id === selectedConfigId) ?? null

  // Determine current step for indicator
  const currentStep: 'payload' | 'target' | 'push' =
    payloadType === 'config' && !selectedConfigId ? 'payload'
    : !edgeDeviceId ? 'target'
    : 'push'

  return (
    <div className="flex flex-col gap-6">
      {/* Header */}
      <div>
        <h1 className="text-2xl font-bold tracking-tight">Deploy</h1>
        <p className="text-sm text-muted-foreground mt-1">
          Push configuration, TFLite models, or firmware updates to gateways via MQTT or Serial.
        </p>
      </div>

      {/* Settings incomplete warning */}
      {!loading && settings && !settings.ota_broker && (
        <div className="flex items-start gap-3 rounded-lg border border-amber-200 bg-amber-50 px-4 py-3">
          <AlertTriangle className="h-4 w-4 text-amber-600 mt-0.5 shrink-0" />
          <div className="text-sm text-amber-800">
            <p className="font-semibold">Settings incomplete</p>
            <p className="text-xs mt-1">
              OTA Broker URI is not configured. MQTT deployment will not work until this is set.{' '}
              <Link href="/settings" className="underline hover:no-underline font-medium">
                Go to Settings
              </Link>
            </p>
          </div>
        </div>
      )}

      {loading ? (
        <div className="flex items-center justify-center py-16 text-muted-foreground">
          <Loader2 className="h-6 w-6 animate-spin mr-3" />
          Loading deploy settings…
        </div>
      ) : (
        <>
          {/* Step indicator */}
          <StepIndicator step={currentStep} />

          {/* Payload type toggle */}
          <div className="inline-flex self-start rounded-lg border border-border bg-muted/30 p-1 gap-1">
            <button
              className={cn(
                'flex items-center gap-2 px-4 py-1.5 rounded-md text-sm font-medium transition-colors',
                payloadType === 'config'
                  ? 'bg-background shadow-sm text-foreground'
                  : 'text-muted-foreground hover:text-foreground'
              )}
              onClick={() => setPayloadType('config')}
            >
              <Upload className="h-3.5 w-3.5" />
              Config
            </button>
            <button
              className={cn(
                'flex items-center gap-2 px-4 py-1.5 rounded-md text-sm font-medium transition-colors',
                payloadType === 'model'
                  ? 'bg-background shadow-sm text-foreground'
                  : 'text-muted-foreground hover:text-foreground'
              )}
              onClick={() => setPayloadType('model')}
            >
              <Brain className="h-3.5 w-3.5" />
              TFLite Model
            </button>
            <button
              className={cn(
                'flex items-center gap-2 px-4 py-1.5 rounded-md text-sm font-medium transition-colors',
                payloadType === 'firmware'
                  ? 'bg-background shadow-sm text-foreground'
                  : 'text-muted-foreground hover:text-foreground'
              )}
              onClick={() => setPayloadType('firmware')}
            >
              <HardDriveDownload className="h-3.5 w-3.5" />
              Firmware
            </button>
          </div>

          {/* Main card */}
          <div className="rounded-xl border border-border bg-card overflow-hidden">

            {/* ── Config mode ── */}
            {payloadType === 'config' && (
              <>
                {/* Configuration selector */}
                <div className="flex flex-wrap items-center gap-4 border-b border-border px-5 py-3 bg-muted/20">
                  <div className="flex items-center gap-3">
                    <span className="text-sm font-medium text-muted-foreground shrink-0">Configuration</span>
                    {namedConfigs.length === 0 ? (
                      <span className="text-sm text-muted-foreground italic">
                        No configurations yet —{' '}
                        <Link href="/configurations/new" className="text-primary underline hover:no-underline">
                          create one
                        </Link>
                      </span>
                    ) : (
                      <Select
                        value={selectedConfigId !== null ? String(selectedConfigId) : ''}
                        onValueChange={handleConfigSelect}
                      >
                        <SelectTrigger className="w-52">
                          <SelectValue placeholder="Select configuration…" />
                        </SelectTrigger>
                        <SelectContent>
                          {namedConfigs.map((c) => (
                            <SelectItem key={c.id} value={String(c.id)}>
                              {c.name}
                            </SelectItem>
                          ))}
                        </SelectContent>
                      </Select>
                    )}
                  </div>
                  {selectedNc && (
                    <div className="flex items-center gap-3 text-xs text-muted-foreground">
                      <span>{selectedNc.device_count} sensor{selectedNc.device_count !== 1 ? 's' : ''}</span>
                      <span>·</span>
                      <span>{selectedNc.pipeline_count} pipeline{selectedNc.pipeline_count !== 1 ? 's' : ''}</span>
                      {selectedNc.latest_version != null && (
                        <>
                          <span>·</span>
                          <span className="font-mono">v{selectedNc.latest_version}</span>
                        </>
                      )}
                    </div>
                  )}
                </div>

                {namedConfigs.length === 0 ? (
                  <div className="p-8 flex flex-col items-center gap-3 text-center text-muted-foreground">
                    <Upload className="h-10 w-10 opacity-20" />
                    <p className="text-sm font-medium">No configurations to deploy</p>
                    <p className="text-xs">Create a configuration first, then come back to deploy it.</p>
                    <Link href="/configurations/new">
                      <Button variant="outline" size="sm" className="mt-1">Create Configuration</Button>
                    </Link>
                  </div>
                ) : (
                  <>
                    {/* Method tabs */}
                    <div className="flex border-b border-border">
                      <button
                        className={cn(
                          'flex items-center gap-2 px-5 py-3 text-sm font-medium border-b-2 transition-colors',
                          tab === 'mqtt'
                            ? 'border-primary text-foreground'
                            : 'border-transparent text-muted-foreground hover:text-foreground'
                        )}
                        onClick={() => setTab('mqtt')}
                      >
                        <Wifi className="h-4 w-4" />
                        MQTT Deploy
                      </button>
                      <button
                        className={cn(
                          'flex items-center gap-2 px-5 py-3 text-sm font-medium border-b-2 transition-colors',
                          tab === 'serial'
                            ? 'border-primary text-foreground'
                            : 'border-transparent text-muted-foreground hover:text-foreground'
                        )}
                        onClick={() => setTab('serial')}
                      >
                        <Usb className="h-4 w-4" />
                        Serial Deploy
                      </button>
                    </div>

                    <div className="p-6 flex flex-col gap-5">
                      <EdgeDeviceSelector
                        edgeDevices={edgeDevices}
                        edgeDeviceId={edgeDeviceId}
                        onChange={setEdgeDeviceId}
                      />

                      {tab === 'mqtt' ? (
                        <>
                          <MqttConnectPanel
                            broker={broker}
                            onBrokerChange={setBroker}
                            mqttStatus={mqttStatus}
                            connecting={mqttConnecting}
                            onConnect={handleMqttConnect}
                          />
                          <ConfigMqttSection
                            config={config}
                            mqttStatus={mqttStatus}
                            edgeDeviceId={edgeDeviceId}
                            edgeDevices={edgeDevices}
                            namedConfigId={selectedConfigId ?? undefined}
                          />
                        </>
                      ) : (
                        <SerialTab config={config} edgeDeviceId={edgeDeviceId} namedConfigId={selectedConfigId ?? undefined} />
                      )}
                    </div>
                  </>
                )}
              </>
            )}

            {/* ── Model OTA mode ── */}
            {payloadType === 'model' && (
              <div className="p-6 flex flex-col gap-5">
                <EdgeDeviceSelector
                  edgeDevices={edgeDevices}
                  edgeDeviceId={edgeDeviceId}
                  onChange={setEdgeDeviceId}
                />
                <MqttConnectPanel
                  broker={broker}
                  onBrokerChange={setBroker}
                  mqttStatus={mqttStatus}
                  connecting={mqttConnecting}
                  onConnect={handleMqttConnect}
                />
                <ModelOtaSection
                  models={models}
                  mqttStatus={mqttStatus}
                  edgeDeviceId={edgeDeviceId}
                  edgeDevices={edgeDevices}
                />
              </div>
            )}

            {/* ── Firmware OTA mode ── */}
            {payloadType === 'firmware' && (
              <div className="p-6 flex flex-col gap-5">
                <EdgeDeviceSelector
                  edgeDevices={edgeDevices}
                  edgeDeviceId={edgeDeviceId}
                  onChange={setEdgeDeviceId}
                />
                <MqttConnectPanel
                  broker={broker}
                  onBrokerChange={setBroker}
                  mqttStatus={mqttStatus}
                  connecting={mqttConnecting}
                  onConnect={handleMqttConnect}
                />
                <FirmwareOtaSection
                  firmwareImages={fwImages}
                  mqttStatus={mqttStatus}
                  edgeDeviceId={edgeDeviceId}
                  edgeDevices={edgeDevices}
                  onImagesChange={setFwImages}
                />
              </div>
            )}
          </div>

          {/* Push history */}
          <PushHistory pushHistory={pushHistory} />
        </>
      )}
    </div>
  )
}
