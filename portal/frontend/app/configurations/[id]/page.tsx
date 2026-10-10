// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useEffect, useState } from 'react'
import { useRouter, useParams } from 'next/navigation'
import {
  ChevronRight,
  Loader2,
  Plus,
  X,
  Save,
  Download,
  RotateCcw,
  CheckCircle2,
  AlertTriangle,
  FileCode2,
  ShieldCheck,
  GitBranch,
} from 'lucide-react'
import { Button } from '@/components/ui/button'
import { Input } from '@/components/ui/input'
import { Label } from '@/components/ui/label'
import { Textarea } from '@/components/ui/textarea'
import {
  Select,
  SelectContent,
  SelectItem,
  SelectTrigger,
  SelectValue,
} from '@/components/ui/select'
import { LimitsBar } from '@/components/LimitsBar'
import { JsonPreview } from '@/components/JsonPreview'
import {
  Dialog,
  DialogContent,
  DialogHeader,
  DialogTitle,
  DialogDescription,
  DialogFooter,
} from '@/components/ui/dialog'
import { toast } from '@/components/ui/toast'
import {
  getConfiguration,
  updateConfiguration,
  getDevices,
  getPipelines,
  getAuthProfiles,
  getVpnProfiles,
  getConfigurationCurrentConfig,
  saveConfigurationVersion,
  getConfigurationHistory,
  exportConfiguration,
  validateConfiguration,
} from '@/lib/api'
import type {
  NamedConfiguration,
  DeviceEntry,
  Pipeline,
  AuthProfile,
  AuthMethod,
  PipelineMapping,
  DeviceMapping,
  ConfigRecord,
  IngressType,
  VpnProfile,
} from '@/lib/types'

import { METHODS_BY_PROTOCOL } from '@/lib/validators'

function formatDate(iso: string | null | undefined): string {
  if (!iso) return '\u2014'
  try { return new Date(iso).toLocaleString() } catch { return iso }
}

function egressSummary(pipeline: Pipeline): string {
  if (!pipeline.egress || pipeline.egress.length === 0) return 'no egress'
  return pipeline.egress.map((e) => e.type.replace('_', ' ')).join(', ')
}

function getCompatibleProfiles(
  profiles: AuthProfile[],
  ingressType?: string
): AuthProfile[] {
  if (!ingressType) return profiles
  const allowed = METHODS_BY_PROTOCOL[ingressType]
  if (!allowed) return profiles
  return profiles.filter((p) => allowed.has(p.method))
}

function isAuthProfileCompatible(
  profileId: string | null,
  ingressType: string | undefined,
  profilesMap: Map<string, AuthProfile>,
): { compatible: boolean; message?: string } {
  if (!profileId || !ingressType) return { compatible: true }
  const allowed = METHODS_BY_PROTOCOL[ingressType]
  if (!allowed) return { compatible: true }
  const profile = profilesMap.get(profileId)
  if (!profile) return { compatible: true } // profile not found — different error
  if (allowed.has(profile.method)) return { compatible: true }
  return {
    compatible: false,
    message: `"${profile.method}" not supported by ${ingressType.replace('_', ' ')} (supported: ${[...allowed].join(', ')})`,
  }
}

export default function ConfigurationDetailPage() {
  const router = useRouter()
  const params = useParams()
  const configId = Number(params.id)

  // Pool data
  const [allDevices, setAllDevices]         = useState<DeviceEntry[]>([])
  const [allPipelines, setAllPipelines]     = useState<Pipeline[]>([])
  const [allAuthProfiles, setAllAuthProfiles] = useState<AuthProfile[]>([])
  const [allVpnProfiles, setAllVpnProfiles] = useState<VpnProfile[]>([])

  // Named config state
  const [nc, setNc]                 = useState<NamedConfiguration | null>(null)
  const [loading, setLoading]       = useState(true)
  const [loadError, setLoadError]   = useState<string | null>(null)

  // Editable fields
  const [name, setName]               = useState('')
  const [description, setDescription] = useState('')
  const [mappings, setMappings]       = useState<PipelineMapping[]>([])
  const [vpnProfileId, setVpnProfileId] = useState<string | null>(null)

  // Save meta inputs
  const [versionLabel, setVersionLabel]             = useState('')
  const [versionDescription, setVersionDescription] = useState('')

  // Version history
  const [currentConfig, setCurrentConfig] = useState<ConfigRecord | null>(null)
  const [history, setHistory]             = useState<ConfigRecord[]>([])
  const [historyLoading, setHistoryLoading] = useState(true)

  // Action states
  const [savingMeta, setSavingMeta]       = useState(false)
  const [savingVersion, setSavingVersion] = useState(false)
  const [exporting, setExporting]         = useState(false)
  const [restoreTarget, setRestoreTarget] = useState<ConfigRecord | null>(null)
  const [restoring, setRestoring]         = useState(false)
  const [validating, setValidating]       = useState(false)
  const [validationErrors, setValidationErrors] = useState<string[] | null>(null)

  // Pipeline add dropdown
  const [addPipelineOpen, setAddPipelineOpen] = useState(false)

  async function loadAll() {
    setLoading(true)
    setLoadError(null)
    try {
      const [ncData, devs, pipes, profiles, vpnProfiles] = await Promise.all([
        getConfiguration(configId),
        getDevices(),
        getPipelines(),
        getAuthProfiles(),
        getVpnProfiles(),
      ])
      setNc(ncData)
      setName(ncData.name)
      setDescription(ncData.description ?? '')
      setMappings(ncData.mappings ?? [])
      setVpnProfileId(ncData.vpn_profile_id ?? null)
      setAllDevices(devs)
      setAllPipelines(pipes)
      setAllAuthProfiles(profiles)
      setAllVpnProfiles(vpnProfiles)
    } catch (e: unknown) {
      setLoadError(e instanceof Error ? e.message : 'Failed to load configuration.')
    } finally {
      setLoading(false)
    }
  }

  async function loadHistory() {
    setHistoryLoading(true)
    try {
      const [cfg, hist] = await Promise.all([
        getConfigurationCurrentConfig(configId).catch(() => null),
        getConfigurationHistory(configId, 20),
      ])
      setCurrentConfig(cfg)
      setHistory(hist)
    } catch {
      // Non-fatal
    } finally {
      setHistoryLoading(false)
    }
  }

  useEffect(() => {
    loadAll()
    loadHistory()
  }, [configId])

  // Count unique devices across all mappings
  const uniqueDeviceIds = new Set<string>()
  for (const pm of mappings) {
    for (const dm of pm.devices) {
      uniqueDeviceIds.add(dm.device_id)
    }
  }

  // Pipelines already in mappings
  const mappedPipelineIds = new Set(mappings.map((m) => m.pipeline_id))
  const availablePipelines = allPipelines.filter((p) => !mappedPipelineIds.has(p.id))

  // Lookup maps
  const pipelineById = new Map(allPipelines.map((p) => [p.id, p]))
  const profileById = new Map(allAuthProfiles.map((p) => [p.id, p]))

  function addPipeline(pipelineId: string) {
    setMappings((prev) => [...prev, { pipeline_id: pipelineId, devices: [] }])
    setAddPipelineOpen(false)
  }

  function removePipeline(pipelineId: string) {
    setMappings((prev) => prev.filter((m) => m.pipeline_id !== pipelineId))
  }

  function addDeviceToPipeline(pipelineId: string, deviceId: string) {
    setMappings((prev) =>
      prev.map((pm) =>
        pm.pipeline_id === pipelineId
          ? { ...pm, devices: [...pm.devices, { device_id: deviceId, auth_profile_id: null }] }
          : pm
      )
    )
  }

  function removeDeviceFromPipeline(pipelineId: string, deviceId: string) {
    setMappings((prev) =>
      prev.map((pm) =>
        pm.pipeline_id === pipelineId
          ? { ...pm, devices: pm.devices.filter((dm) => dm.device_id !== deviceId) }
          : pm
      )
    )
  }

  function setDeviceAuthProfile(pipelineId: string, deviceId: string, authProfileId: string | null) {
    setMappings((prev) =>
      prev.map((pm) =>
        pm.pipeline_id === pipelineId
          ? {
              ...pm,
              devices: pm.devices.map((dm) =>
                dm.device_id === deviceId ? { ...dm, auth_profile_id: authProfileId } : dm
              ),
            }
          : pm
      )
    )
  }

  async function handleSaveMeta() {
    setSavingMeta(true)
    try {
      const updated = await updateConfiguration(configId, {
        name: name.trim() || nc?.name,
        description: description.trim() || undefined,
        mappings,
        vpn_profile_id: vpnProfileId ?? '',
      })
      setNc(updated)
      toast({ title: 'Configuration updated', variant: 'default' })
      await loadHistory()
    } catch (e: unknown) {
      toast({
        title: 'Update failed',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setSavingMeta(false)
    }
  }

  async function handleSaveVersion() {
    setSavingVersion(true)
    try {
      // Persist metadata (including VPN profile selection) before assembling
      await updateConfiguration(configId, {
        name: name.trim() || nc?.name,
        description: description.trim() || undefined,
        mappings,
        vpn_profile_id: vpnProfileId ?? '',
      })
      const result = await saveConfigurationVersion(
        configId,
        mappings,
        versionLabel.trim() || undefined,
        versionDescription.trim() || undefined,
      )
      toast({ title: `Version v${result.version} saved`, variant: 'default' })
      setVersionLabel('')
      setVersionDescription('')
      const updated = await getConfiguration(configId)
      setNc(updated)
      setMappings(updated.mappings ?? [])
      await loadHistory()
    } catch (e: unknown) {
      toast({
        title: 'Save version failed',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setSavingVersion(false)
    }
  }

  async function handleExport() {
    setExporting(true)
    try {
      const text = await exportConfiguration(configId, nc?.name ?? 'config', currentConfig?.version ?? 0)
      const blob = new Blob([text], { type: 'application/json' })
      const url = URL.createObjectURL(blob)
      const a = document.createElement('a')
      a.href = url
      a.download = `${(nc?.name ?? 'config').replace(/\s+/g, '-').toLowerCase()}-v${currentConfig?.version ?? 'latest'}.json`
      a.click()
      URL.revokeObjectURL(url)
      toast({ title: 'Config exported', variant: 'default' })
    } catch (e: unknown) {
      toast({
        title: 'Export failed',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setExporting(false)
    }
  }

  async function handleRestore(record: ConfigRecord) {
    setRestoring(true)
    try {
      // Build mappings from historic config: each pipeline gets its devices with null auth profiles
      const restoredMappings: PipelineMapping[] = record.config_json.pipelines.map((p) => {
        const authMap = (p.ingress?.config as Record<string, unknown>)?.auth as Record<string, unknown> | undefined
        const deviceIds = authMap ? Object.keys(authMap) : []
        return {
          pipeline_id: p.id,
          devices: deviceIds.map((did) => ({ device_id: did, auth_profile_id: null })),
        }
      })
      await saveConfigurationVersion(
        configId,
        restoredMappings,
        `Restored from v${record.version}`,
      )
      toast({ title: `Restored to version ${record.version}`, variant: 'default' })
      setRestoreTarget(null)
      const updated = await getConfiguration(configId)
      setNc(updated)
      setMappings(updated.mappings ?? [])
      await loadHistory()
    } catch (e: unknown) {
      toast({
        title: 'Restore failed',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setRestoring(false)
    }
  }

  async function handleValidate() {
    setValidating(true)
    setValidationErrors(null)
    try {
      const result = await validateConfiguration(configId)
      setValidationErrors(result.errors)
      if (result.valid) {
        toast({ title: 'Configuration is valid', variant: 'default' })
      }
    } catch (e: unknown) {
      toast({
        title: 'Validation failed',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setValidating(false)
    }
  }

  if (loading) {
    return (
      <div className="flex items-center justify-center py-24 text-muted-foreground">
        <Loader2 className="h-6 w-6 animate-spin mr-3" />
        Loading configuration…
      </div>
    )
  }

  if (loadError) {
    return (
      <div className="flex flex-col gap-4">
        <div className="rounded-lg border border-destructive/40 bg-destructive/10 px-5 py-4 text-sm text-destructive">
          {loadError}
        </div>
        <Button variant="outline" onClick={() => router.push('/configurations')}>
          Back to Configurations
        </Button>
      </div>
    )
  }

  return (
    <div className="flex flex-col gap-6">
      {/* Breadcrumb */}
      <div className="flex items-center gap-2 text-sm text-muted-foreground">
        <button
          className="hover:text-foreground transition-colors"
          onClick={() => router.push('/configurations')}
        >
          Configurations
        </button>
        <ChevronRight className="h-4 w-4 opacity-50" />
        <span className="text-foreground font-medium">{nc?.name}</span>
      </div>

      {/* Header */}
      <div className="flex items-start justify-between gap-4">
        <div>
          <h1 className="text-2xl font-bold tracking-tight">{nc?.name}</h1>
          {nc?.description && (
            <p className="text-sm text-muted-foreground mt-1">{nc.description}</p>
          )}
        </div>
        <div className="flex items-center gap-2 shrink-0">
          {currentConfig && (
            <Button variant="outline" onClick={handleExport} disabled={exporting}>
              {exporting ? <Loader2 className="h-4 w-4 mr-2 animate-spin" /> : <Download className="h-4 w-4 mr-2" />}
              Export JSON
            </Button>
          )}
        </div>
      </div>

      {/* Limits bar */}
      <LimitsBar
        deviceCount={uniqueDeviceIds.size}
        pipelineCount={mappings.length}
      />

      {/* Metadata */}
      <div className="rounded-lg border border-border p-4 flex flex-col gap-4 max-w-2xl">
        <h2 className="text-sm font-semibold">Metadata</h2>
        <div className="flex flex-col gap-1.5">
          <Label htmlFor="cfg-name">Name</Label>
          <Input id="cfg-name" value={name} onChange={(e) => setName(e.target.value)} />
        </div>
        <div className="flex flex-col gap-1.5">
          <Label htmlFor="cfg-desc">Description <span className="text-xs text-muted-foreground">(optional)</span></Label>
          <Textarea id="cfg-desc" value={description} onChange={(e) => setDescription(e.target.value)} rows={2} />
        </div>
        <Button onClick={handleSaveMeta} disabled={savingMeta} className="w-fit">
          {savingMeta && <Loader2 className="h-4 w-4 mr-2 animate-spin" />}
          Save Metadata
        </Button>
      </div>

      {/* VPN Profile */}
      <div className="rounded-lg border border-border p-4 flex flex-col gap-4 max-w-2xl">
        <h2 className="text-sm font-semibold">VPN Profile</h2>
        <p className="text-xs text-muted-foreground">
          Optionally attach a WireGuard VPN profile. The selected profile is injected as the
          top-level <code className="font-mono">wireguard</code> object in the assembled config.
        </p>
        <Select
          value={vpnProfileId ?? '__none__'}
          onValueChange={(v) => setVpnProfileId(v === '__none__' ? null : v)}
        >
          <SelectTrigger className="w-72">
            <SelectValue placeholder="No VPN" />
          </SelectTrigger>
          <SelectContent>
            <SelectItem value="__none__">None</SelectItem>
            {allVpnProfiles.map((vp) => (
              <SelectItem key={vp.id} value={vp.id}>
                {vp.name} ({vp.peer_endpoint})
              </SelectItem>
            ))}
          </SelectContent>
        </Select>
        {vpnProfileId && (() => {
          const vp = allVpnProfiles.find((p) => p.id === vpnProfileId)
          if (!vp) return null
          return (
            <div className="text-xs text-muted-foreground space-y-0.5">
              <p>Address: <span className="font-mono">{vp.address}</span></p>
              <p>Peer: <span className="font-mono">{vp.peer_endpoint}</span></p>
              <p>Allowed IPs: <span className="font-mono">{vp.peer_allowed_ips}</span></p>
            </div>
          )
        })()}
      </div>

      {/* Pipeline Mappings */}
      <div className="flex flex-col gap-4">
        <div className="flex items-center justify-between">
          <h2 className="text-base font-semibold flex items-center gap-2">
            <GitBranch className="h-4 w-4 text-muted-foreground" />
            Pipeline Mappings
          </h2>
          {availablePipelines.length > 0 && (
            <div className="relative">
              <Button
                variant="outline"
                size="sm"
                onClick={() => setAddPipelineOpen(!addPipelineOpen)}
              >
                <Plus className="h-4 w-4 mr-1" />
                Add Pipeline
              </Button>
              {addPipelineOpen && (
                <>
                  <div className="fixed inset-0 z-40" onClick={() => setAddPipelineOpen(false)} />
                  <div className="absolute right-0 top-full mt-1 z-50 w-64 rounded-md border border-border bg-popover shadow-md max-h-60 overflow-y-auto">
                    {availablePipelines.map((p) => (
                      <button
                        key={p.id}
                        className="w-full text-left px-3 py-2 hover:bg-muted/50 transition-colors text-sm"
                        onClick={() => addPipeline(p.id)}
                      >
                        <span className="font-mono font-semibold">{p.id}</span>
                        <span className="block text-xs text-muted-foreground">{egressSummary(p)}</span>
                      </button>
                    ))}
                  </div>
                </>
              )}
            </div>
          )}
        </div>

        {mappings.length === 0 ? (
          <div className="rounded-lg border border-dashed border-border py-10 text-center">
            <p className="text-sm text-muted-foreground">
              No pipelines added yet. Add a pipeline to start mapping devices.
            </p>
          </div>
        ) : (
          <div className="space-y-4">
            {mappings.map((pm) => {
              const pipeline = pipelineById.get(pm.pipeline_id)
              const ingressType = pipeline?.ingress?.type as IngressType | undefined
              const compatibleProfiles = getCompatibleProfiles(allAuthProfiles, ingressType)
              const assignedDeviceIds = new Set(pm.devices.map((d) => d.device_id))
              const unassignedDevices = allDevices.filter((d) => !assignedDeviceIds.has(d.id))

              return (
                <div key={pm.pipeline_id} className="rounded-lg border border-border">
                  {/* Pipeline header */}
                  <div className="flex items-center justify-between px-4 py-3 bg-muted/30 border-b border-border">
                    <div className="flex items-center gap-3">
                      <GitBranch className="h-4 w-4 text-muted-foreground" />
                      <div>
                        <span className="font-mono font-semibold text-sm">{pm.pipeline_id}</span>
                        {pipeline && (
                          <span className="ml-2 text-xs text-muted-foreground">
                            {ingressType ?? 'no ingress'} &rarr; {egressSummary(pipeline)}
                          </span>
                        )}
                      </div>
                    </div>
                    <Button
                      variant="ghost"
                      size="sm"
                      className="h-7 px-2 text-muted-foreground hover:text-destructive"
                      onClick={() => removePipeline(pm.pipeline_id)}
                    >
                      <X className="h-3.5 w-3.5" />
                    </Button>
                  </div>

                  {/* Device assignments */}
                  <div className="px-4 py-3">
                    {pm.devices.length === 0 ? (
                      <p className="text-xs text-muted-foreground italic mb-2">
                        No sensors assigned to this pipeline.
                      </p>
                    ) : (
                      <div className="rounded border border-border divide-y divide-border mb-3">
                        {pm.devices.map((dm) => {
                          const device = allDevices.find((d) => d.id === dm.device_id)
                          const compat = isAuthProfileCompatible(dm.auth_profile_id, ingressType, profileById)
                          return (
                            <div key={dm.device_id}>
                              <div className="flex items-center gap-3 px-3 py-2">
                                <div className="flex-1 min-w-0">
                                  <span className="font-mono text-sm font-semibold">{dm.device_id}</span>
                                  {device?.label && (
                                    <span className="ml-2 text-xs text-muted-foreground">{device.label}</span>
                                  )}
                                </div>

                                {/* Auth profile selector */}
                                <Select
                                  value={dm.auth_profile_id ?? '__none__'}
                                  onValueChange={(v) =>
                                    setDeviceAuthProfile(pm.pipeline_id, dm.device_id, v === '__none__' ? null : v)
                                  }
                                >
                                  <SelectTrigger className={`w-48 h-8 text-xs ${!compat.compatible ? 'border-destructive' : ''}`}>
                                    <SelectValue placeholder="No auth" />
                                  </SelectTrigger>
                                  <SelectContent>
                                    <SelectItem value="__none__">
                                      No auth (open)
                                    </SelectItem>
                                    {compatibleProfiles.map((ap) => (
                                      <SelectItem key={ap.id} value={ap.id}>
                                        {ap.name} ({ap.method})
                                      </SelectItem>
                                    ))}
                                  </SelectContent>
                                </Select>

                                {!compat.compatible && (
                                  <AlertTriangle className="h-4 w-4 text-destructive shrink-0" />
                                )}

                                <Button
                                  variant="ghost"
                                  size="sm"
                                  className="h-7 px-1.5 text-muted-foreground hover:text-destructive"
                                  onClick={() => removeDeviceFromPipeline(pm.pipeline_id, dm.device_id)}
                                >
                                  <X className="h-3 w-3" />
                                </Button>
                              </div>
                              {!compat.compatible && (
                                <div className="px-3 pb-2">
                                  <p className="text-xs text-destructive flex items-center gap-1.5">
                                    <AlertTriangle className="h-3 w-3 shrink-0" />
                                    {compat.message}
                                  </p>
                                </div>
                              )}
                            </div>
                          )
                        })}
                      </div>
                    )}

                    {/* Add device selector */}
                    {unassignedDevices.length > 0 && (
                      <Select
                        value=""
                        onValueChange={(v) => {
                          if (v) addDeviceToPipeline(pm.pipeline_id, v)
                        }}
                      >
                        <SelectTrigger className="w-56 h-8 text-xs">
                          <SelectValue placeholder="+ Assign device..." />
                        </SelectTrigger>
                        <SelectContent>
                          {unassignedDevices.map((d) => (
                            <SelectItem key={d.id} value={d.id}>
                              {d.id}{d.label ? ` — ${d.label}` : ''}
                            </SelectItem>
                          ))}
                        </SelectContent>
                      </Select>
                    )}
                  </div>
                </div>
              )
            })}
          </div>
        )}
      </div>

      {/* Save version */}
      <div className="rounded-lg border border-border p-4 flex flex-col gap-4 max-w-2xl">
        <h2 className="text-sm font-semibold">Save Version</h2>
        <p className="text-xs text-muted-foreground">
          Snapshot the current pipeline mappings as a new version.
        </p>
        <div className="grid grid-cols-2 gap-3">
          <div className="flex flex-col gap-1.5">
            <Label htmlFor="ver-label">Version Label <span className="text-xs text-muted-foreground">(optional)</span></Label>
            <Input
              id="ver-label"
              placeholder="e.g. Production deploy"
              value={versionLabel}
              onChange={(e) => setVersionLabel(e.target.value)}
            />
          </div>
          <div className="flex flex-col gap-1.5">
            <Label htmlFor="ver-desc">Description <span className="text-xs text-muted-foreground">(optional)</span></Label>
            <Input
              id="ver-desc"
              placeholder="Optional notes"
              value={versionDescription}
              onChange={(e) => setVersionDescription(e.target.value)}
            />
          </div>
        </div>
        <Button onClick={handleSaveVersion} disabled={savingVersion} className="w-fit">
          {savingVersion ? <Loader2 className="h-4 w-4 mr-2 animate-spin" /> : <Save className="h-4 w-4 mr-2" />}
          Save Version
        </Button>
      </div>

      {/* Current config JSON preview */}
      {!historyLoading && currentConfig && (
        <div className="flex flex-col gap-2">
          <div className="flex items-center gap-3 text-sm">
            <FileCode2 className="h-4 w-4 text-muted-foreground" />
            <span className="font-medium">Current Config</span>
            <span className="rounded-full bg-secondary px-2 py-0.5 text-xs">v{currentConfig.version}</span>
            {currentConfig.label && (
              <span className="text-muted-foreground">{currentConfig.label}</span>
            )}
            <span className="text-xs text-muted-foreground ml-auto">{formatDate(currentConfig.created_at)}</span>
            {currentConfig.is_valid ? (
              <span className="flex items-center gap-1 text-xs text-green-600">
                <CheckCircle2 className="h-3.5 w-3.5" />
                Valid
              </span>
            ) : (
              <span className="flex items-center gap-1 text-xs text-destructive">
                <AlertTriangle className="h-3.5 w-3.5" />
                Invalid
              </span>
            )}
            <Button
              variant="outline"
              size="sm"
              onClick={handleValidate}
              disabled={validating}
              className="h-7 text-xs"
            >
              {validating ? <Loader2 className="h-3 w-3 mr-1 animate-spin" /> : <ShieldCheck className="h-3 w-3 mr-1" />}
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
          <JsonPreview value={currentConfig.config_json} title="Current Config JSON" maxHeight="400px" />
        </div>
      )}

      {/* Version history */}
      {historyLoading ? (
        <div className="flex items-center gap-2 text-sm text-muted-foreground py-4">
          <Loader2 className="h-4 w-4 animate-spin" />
          Loading history…
        </div>
      ) : history.length > 0 ? (
        <div className="flex flex-col gap-3">
          <h2 className="text-base font-semibold">Version History</h2>
          <div className="rounded-lg border border-border overflow-hidden">
            <table className="w-full text-sm">
              <thead className="bg-muted/50 border-b border-border">
                <tr>
                  <th className="text-left px-4 py-3 font-medium text-muted-foreground">Version</th>
                  <th className="text-left px-4 py-3 font-medium text-muted-foreground">Label</th>
                  <th className="text-left px-4 py-3 font-medium text-muted-foreground">Created</th>
                  <th className="text-left px-4 py-3 font-medium text-muted-foreground">Valid</th>
                  <th className="text-right px-4 py-3 font-medium text-muted-foreground">Actions</th>
                </tr>
              </thead>
              <tbody>
                {history.map((rec, i) => {
                  const isCurrent = currentConfig && rec.id === currentConfig.id
                  return (
                    <tr
                      key={rec.id}
                      className={`border-b border-border last:border-0 hover:bg-muted/30 transition-colors ${
                        i % 2 === 0 ? '' : 'bg-muted/10'
                      } ${isCurrent ? 'bg-primary/5' : ''}`}
                    >
                      <td className="px-4 py-3">
                        <div className="flex items-center gap-2">
                          <span className="font-mono font-semibold">v{rec.version}</span>
                          {isCurrent && (
                            <span className="rounded-full bg-primary/10 text-primary px-2 py-0.5 text-[10px] font-semibold">
                              Current
                            </span>
                          )}
                        </div>
                      </td>
                      <td className="px-4 py-3 text-muted-foreground">
                        {rec.label ?? <span className="italic text-muted-foreground/50">&mdash;</span>}
                      </td>
                      <td className="px-4 py-3 text-muted-foreground text-xs">
                        {formatDate(rec.created_at)}
                      </td>
                      <td className="px-4 py-3">
                        {rec.is_valid ? (
                          <span className="flex items-center gap-1 text-xs text-green-600">
                            <CheckCircle2 className="h-3.5 w-3.5" />
                            Valid
                          </span>
                        ) : (
                          <span className="flex items-center gap-1 text-xs text-destructive">
                            <AlertTriangle className="h-3.5 w-3.5" />
                            Invalid
                          </span>
                        )}
                      </td>
                      <td className="px-4 py-3">
                        <div className="flex justify-end">
                          {!isCurrent && (
                            <Button
                              variant="ghost"
                              size="sm"
                              className="h-8 px-2"
                              onClick={() => setRestoreTarget(rec)}
                            >
                              <RotateCcw className="h-3.5 w-3.5 mr-1.5" />
                              Restore
                            </Button>
                          )}
                        </div>
                      </td>
                    </tr>
                  )
                })}
              </tbody>
            </table>
          </div>
        </div>
      ) : null}

      {/* Restore confirmation */}
      <Dialog open={!!restoreTarget} onOpenChange={(open) => !open && setRestoreTarget(null)}>
        <DialogContent>
          <DialogHeader>
            <DialogTitle>Restore Version</DialogTitle>
            <DialogDescription>
              This will restore the mappings to version{' '}
              <span className="font-mono font-semibold">v{restoreTarget?.version}</span>
              {restoreTarget?.label ? ` (${restoreTarget.label})` : ''} and save it as a new version.
              Note: auth profile assignments will be reset.
            </DialogDescription>
          </DialogHeader>
          <DialogFooter>
            <Button variant="outline" onClick={() => setRestoreTarget(null)} disabled={restoring}>
              Cancel
            </Button>
            <Button onClick={() => restoreTarget && handleRestore(restoreTarget)} disabled={restoring}>
              {restoring && <Loader2 className="h-4 w-4 mr-2 animate-spin" />}
              Restore
            </Button>
          </DialogFooter>
        </DialogContent>
      </Dialog>
    </div>
  )
}
