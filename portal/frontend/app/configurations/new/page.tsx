// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useEffect, useState, useCallback } from 'react'
import { useRouter } from 'next/navigation'
import {
  ChevronRight,
  Loader2,
  GitBranch,
  Plus,
  Trash2,
  ShieldCheck,
  AlertTriangle,
  Cpu,
} from 'lucide-react'
import { Button } from '@/components/ui/button'
import { Input } from '@/components/ui/input'
import { Label } from '@/components/ui/label'
import { Textarea } from '@/components/ui/textarea'
import { toast } from '@/components/ui/toast'
import {
  Select,
  SelectContent,
  SelectItem,
  SelectTrigger,
  SelectValue,
} from '@/components/ui/select'
import {
  getDevices,
  getPipelines,
  getAuthProfiles,
  getVpnProfiles,
  createConfiguration,
} from '@/lib/api'
import { METHODS_BY_PROTOCOL } from '@/lib/validators'
import { QuickCreatePipeline } from '@/components/quick-create/QuickCreatePipeline'
import { QuickCreateSensor } from '@/components/quick-create/QuickCreateSensor'
import { QuickCreateAuthProfile } from '@/components/quick-create/QuickCreateAuthProfile'
import type {
  DeviceEntry,
  Pipeline,
  AuthProfile,
  PipelineMapping,
  VpnProfile,
} from '@/lib/types'

function egressSummary(pipeline: Pipeline): string {
  if (!pipeline.egress || pipeline.egress.length === 0) return 'no egress'
  return pipeline.egress.map((e) => e.type.replace('_', ' ')).join(', ')
}

function compatibleProfiles(
  pipeline: Pipeline,
  profiles: AuthProfile[]
): AuthProfile[] {
  const ingressType = pipeline.ingress?.type ?? ''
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
  if (!profile) return { compatible: true }
  if (allowed.has(profile.method)) return { compatible: true }
  return {
    compatible: false,
    message: `"${profile.method}" not supported by ${ingressType.replace('_', ' ')} (supported: ${[...allowed].join(', ')})`,
  }
}

export default function NewConfigurationPage() {
  const router = useRouter()

  const [allDevices, setAllDevices] = useState<DeviceEntry[]>([])
  const [allPipelines, setAllPipelines] = useState<Pipeline[]>([])
  const [allProfiles, setAllProfiles] = useState<AuthProfile[]>([])
  const [allVpnProfiles, setAllVpnProfiles] = useState<VpnProfile[]>([])
  const [loading, setLoading] = useState(true)
  const [loadError, setLoadError] = useState<string | null>(null)

  const [name, setName] = useState('')
  const [description, setDescription] = useState('')
  const [mappings, setMappings] = useState<PipelineMapping[]>([])
  const [vpnProfileId, setVpnProfileId] = useState<string | null>(null)

  const [saving, setSaving] = useState(false)
  const [nameError, setNameError] = useState<string | null>(null)
  const [showCreatePipeline, setShowCreatePipeline] = useState(false)
  const [showCreateSensor, setShowCreateSensor] = useState(false)
  const [showCreateAuthProfile, setShowCreateAuthProfile] = useState(false)

  useEffect(() => {
    Promise.all([getDevices(), getPipelines(), getAuthProfiles(), getVpnProfiles()])
      .then(([devs, pipes, profs, vpnProfs]) => {
        setAllDevices(devs)
        setAllPipelines(pipes)
        setAllProfiles(profs)
        setAllVpnProfiles(vpnProfs)
      })
      .catch((e: unknown) => {
        setLoadError(e instanceof Error ? e.message : 'Failed to load pool data.')
      })
      .finally(() => setLoading(false))
  }, [])

  // ── Mapping helpers ──────────────────────────────────────────────────────

  const usedPipelineIds = new Set(mappings.map((m) => m.pipeline_id))
  const profileById = new Map(allProfiles.map((p) => [p.id, p]))

  const addPipeline = useCallback(
    (pipelineId: string) => {
      if (usedPipelineIds.has(pipelineId)) return
      setMappings((prev) => [...prev, { pipeline_id: pipelineId, devices: [] }])
    },
    [usedPipelineIds]
  )

  const removePipeline = useCallback((pipelineId: string) => {
    setMappings((prev) => prev.filter((m) => m.pipeline_id !== pipelineId))
  }, [])

  const addDevice = useCallback(
    (pipelineId: string, deviceId: string) => {
      setMappings((prev) =>
        prev.map((m) => {
          if (m.pipeline_id !== pipelineId) return m
          if (m.devices.some((d) => d.device_id === deviceId)) return m
          return {
            ...m,
            devices: [...m.devices, { device_id: deviceId, auth_profile_id: null }],
          }
        })
      )
    },
    []
  )

  const removeDevice = useCallback(
    (pipelineId: string, deviceId: string) => {
      setMappings((prev) =>
        prev.map((m) => {
          if (m.pipeline_id !== pipelineId) return m
          return { ...m, devices: m.devices.filter((d) => d.device_id !== deviceId) }
        })
      )
    },
    []
  )

  const setAuthProfile = useCallback(
    (pipelineId: string, deviceId: string, authProfileId: string | null) => {
      setMappings((prev) =>
        prev.map((m) => {
          if (m.pipeline_id !== pipelineId) return m
          return {
            ...m,
            devices: m.devices.map((d) =>
              d.device_id === deviceId ? { ...d, auth_profile_id: authProfileId } : d
            ),
          }
        })
      )
    },
    []
  )

  // ── Create handler ────────────────────────────────────────────────────────

  async function handleCreate() {
    const trimmedName = name.trim()
    if (!trimmedName) {
      setNameError('Name is required.')
      return
    }
    setNameError(null)
    setSaving(true)
    try {
      const created = await createConfiguration({
        name: trimmedName,
        description: description.trim() || undefined,
        mappings,
        vpn_profile_id: vpnProfileId,
      })
      toast({ title: `Configuration "${created.name}" created`, variant: 'default' })
      router.push(`/configurations/${created.id}`)
    } catch (e: unknown) {
      toast({
        title: 'Create failed',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setSaving(false)
    }
  }

  // ── Render ────────────────────────────────────────────────────────────────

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
        <span className="text-foreground font-medium">New Configuration</span>
      </div>

      <div>
        <h1 className="text-2xl font-bold tracking-tight">New Configuration</h1>
        <p className="text-sm text-muted-foreground mt-1">
          Name this configuration and map sensors to pipelines with authentication profiles.
        </p>
      </div>

      {loading ? (
        <div className="flex items-center gap-2 text-sm text-muted-foreground py-8">
          <Loader2 className="h-4 w-4 animate-spin" />
          Loading pool data…
        </div>
      ) : loadError ? (
        <div className="rounded-lg border border-destructive/40 bg-destructive/10 px-5 py-4 text-sm text-destructive">
          {loadError}
        </div>
      ) : (
        <div className="flex flex-col gap-6 max-w-3xl">
          {/* Name */}
          <div className="flex flex-col gap-1.5">
            <Label htmlFor="cfg-name">
              Name <span className="text-destructive">*</span>
            </Label>
            <Input
              id="cfg-name"
              placeholder="e.g. Production EU"
              value={name}
              onChange={(e) => {
                setName(e.target.value)
                setNameError(null)
              }}
              className={nameError ? 'border-destructive' : ''}
            />
            {nameError && <p className="text-xs text-destructive">{nameError}</p>}
          </div>

          {/* Description */}
          <div className="flex flex-col gap-1.5">
            <Label htmlFor="cfg-desc">
              Description{' '}
              <span className="text-xs text-muted-foreground">(optional)</span>
            </Label>
            <Textarea
              id="cfg-desc"
              placeholder="Brief description of this configuration…"
              value={description}
              onChange={(e) => setDescription(e.target.value)}
              rows={2}
            />
          </div>

          {/* VPN Profile */}
          <div className="flex flex-col gap-2">
            <Label>VPN Profile <span className="text-xs text-muted-foreground">(optional)</span></Label>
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
                <div className="text-xs text-muted-foreground space-y-0.5 pl-1">
                  <p>Address: <span className="font-mono">{vp.address}</span></p>
                  <p>Peer: <span className="font-mono">{vp.peer_endpoint}</span></p>
                </div>
              )
            })()}
          </div>

          {/* Pipeline Mappings */}
          <div className="flex flex-col gap-3">
            <div className="flex items-center justify-between">
              <div className="flex items-center gap-2">
                <GitBranch className="h-4 w-4 text-muted-foreground" />
                <Label>Pipeline Mappings</Label>
                <span className="text-xs text-muted-foreground">
                  ({mappings.length} pipeline{mappings.length !== 1 ? 's' : ''})
                </span>
              </div>

              {/* Add pipeline dropdown + quick create */}
              <div className="flex items-center gap-2">
                {allPipelines.length > 0 && (
                  <select
                    className="text-xs border border-border rounded px-2 py-1.5 bg-background"
                    value=""
                    onChange={(e) => {
                      if (e.target.value) addPipeline(e.target.value)
                    }}
                  >
                    <option value="">+ Add Pipeline…</option>
                    {allPipelines
                      .filter((p) => !usedPipelineIds.has(p.id))
                      .map((p) => (
                        <option key={p.id} value={p.id}>
                          {p.id}
                        </option>
                      ))}
                  </select>
                )}
                <Button
                  variant="ghost"
                  size="sm"
                  className="h-7 w-7 p-0"
                  title="Quick create pipeline"
                  onClick={() => setShowCreatePipeline(true)}
                >
                  <Plus className="h-3.5 w-3.5" />
                </Button>
              </div>
            </div>

            {allPipelines.length === 0 ? (
              <p className="text-xs text-muted-foreground italic pl-6">
                No pipelines in pool yet.{' '}
                <button
                  className="underline hover:no-underline"
                  onClick={() => router.push('/pipelines/new')}
                >
                  Add one
                </button>
              </p>
            ) : mappings.length === 0 ? (
              <div className="rounded-lg border border-dashed border-border py-8 text-center">
                <p className="text-sm text-muted-foreground">
                  No pipelines added yet. Use the dropdown above to add pipelines.
                </p>
              </div>
            ) : (
              <div className="flex flex-col gap-3">
                {mappings.map((mapping) => {
                  const pipeline = allPipelines.find(
                    (p) => p.id === mapping.pipeline_id
                  )
                  const usedDeviceIds = new Set(
                    mapping.devices.map((d) => d.device_id)
                  )
                  const profiles = pipeline
                    ? compatibleProfiles(pipeline, allProfiles)
                    : allProfiles

                  return (
                    <div
                      key={mapping.pipeline_id}
                      className="rounded-lg border border-border bg-card"
                    >
                      {/* Pipeline header */}
                      <div className="flex items-center justify-between px-4 py-2.5 border-b border-border bg-muted/20">
                        <div className="flex items-center gap-2">
                          <GitBranch className="h-3.5 w-3.5 text-muted-foreground" />
                          <span className="font-mono text-sm font-semibold">
                            {mapping.pipeline_id}
                          </span>
                          {pipeline && (
                            <span className="text-xs text-muted-foreground">
                              {pipeline.ingress?.type?.replace('_', ' ') ?? ''} ·{' '}
                              {egressSummary(pipeline)}
                            </span>
                          )}
                        </div>
                        <Button
                          variant="ghost"
                          size="sm"
                          className="h-7 px-2 text-muted-foreground hover:text-destructive"
                          onClick={() => removePipeline(mapping.pipeline_id)}
                        >
                          <Trash2 className="h-3.5 w-3.5" />
                        </Button>
                      </div>

                      {/* Devices */}
                      <div className="px-4 py-3">
                        <div className="flex items-center justify-between mb-2">
                          <span className="text-xs text-muted-foreground font-medium">
                            Sensors ({mapping.devices.length})
                          </span>
                          <div className="flex items-center gap-1">
                            <select
                              className="text-xs border border-border rounded px-2 py-1 bg-background"
                              value=""
                              onChange={(e) => {
                                if (e.target.value)
                                  addDevice(mapping.pipeline_id, e.target.value)
                              }}
                            >
                              <option value="">+ Add Sensor…</option>
                              {allDevices
                                .filter((d) => !usedDeviceIds.has(d.id))
                                .map((d) => (
                                  <option key={d.id} value={d.id}>
                                    {d.id}
                                    {d.label ? ` (${d.label})` : ''}
                                  </option>
                                ))}
                            </select>
                            <Button
                              variant="ghost"
                              size="sm"
                              className="h-6 w-6 p-0"
                              title="Quick create sensor"
                              onClick={() => setShowCreateSensor(true)}
                            >
                              <Plus className="h-3 w-3" />
                            </Button>
                          </div>
                        </div>

                        {mapping.devices.length === 0 ? (
                          <p className="text-xs text-muted-foreground italic py-2">
                            No sensors assigned to this pipeline.
                          </p>
                        ) : (
                          <div className="rounded border border-border divide-y divide-border">
                            {mapping.devices.map((dm) => {
                              const device = allDevices.find(
                                (d) => d.id === dm.device_id
                              )
                              const ingressType = pipeline?.ingress?.type
                              const compat = isAuthProfileCompatible(
                                dm.auth_profile_id,
                                ingressType,
                                profileById,
                              )
                              return (
                                <div key={dm.device_id}>
                                  <div className="flex items-center justify-between px-3 py-2">
                                    <div className="flex items-center gap-2 min-w-0">
                                      <span className="font-mono text-xs font-medium truncate">
                                        {dm.device_id}
                                      </span>
                                      {device?.label && (
                                        <span className="text-xs text-muted-foreground truncate">
                                          {device.label}
                                        </span>
                                      )}
                                    </div>
                                    <div className="flex items-center gap-2 shrink-0">
                                      <ShieldCheck className="h-3 w-3 text-muted-foreground" />
                                      <select
                                        className={`text-xs border rounded px-1.5 py-0.5 bg-background max-w-[140px] ${!compat.compatible ? 'border-destructive' : 'border-border'}`}
                                        value={dm.auth_profile_id ?? ''}
                                        onChange={(e) =>
                                          setAuthProfile(
                                            mapping.pipeline_id,
                                            dm.device_id,
                                            e.target.value || null
                                          )
                                        }
                                      >
                                        <option value="">None</option>
                                        {profiles.map((p) => (
                                          <option key={p.id} value={p.id}>
                                            {p.name} ({p.method})
                                          </option>
                                        ))}
                                      </select>
                                      <Button
                                        variant="ghost"
                                        size="sm"
                                        className="h-5 w-5 p-0"
                                        title="Quick create auth profile"
                                        onClick={() => setShowCreateAuthProfile(true)}
                                      >
                                        <Plus className="h-2.5 w-2.5" />
                                      </Button>
                                      {!compat.compatible && (
                                        <AlertTriangle className="h-3.5 w-3.5 text-destructive shrink-0" />
                                      )}
                                      <Button
                                        variant="ghost"
                                        size="sm"
                                        className="h-6 w-6 p-0 text-muted-foreground hover:text-destructive"
                                      onClick={() =>
                                        removeDevice(
                                          mapping.pipeline_id,
                                          dm.device_id
                                        )
                                      }
                                    >
                                      <Trash2 className="h-3 w-3" />
                                    </Button>
                                    </div>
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
                      </div>
                    </div>
                  )
                })}
              </div>
            )}
          </div>

          {/* Actions */}
          <div className="flex items-center gap-3 pt-2">
            <Button onClick={handleCreate} disabled={saving}>
              {saving && <Loader2 className="h-4 w-4 mr-2 animate-spin" />}
              Create Configuration
            </Button>
            <Button
              variant="outline"
              onClick={() => router.push('/configurations')}
              disabled={saving}
            >
              Cancel
            </Button>
          </div>
        </div>
      )}

      {/* Quick-create dialogs */}
      <QuickCreatePipeline
        open={showCreatePipeline}
        onOpenChange={setShowCreatePipeline}
        existingIds={new Set(allPipelines.map((p) => p.id))}
        onCreated={(pipeline) => {
          setAllPipelines((prev) => [...prev, pipeline])
          addPipeline(pipeline.id)
        }}
      />
      <QuickCreateSensor
        open={showCreateSensor}
        onOpenChange={setShowCreateSensor}
        existingIds={new Set(allDevices.map((d) => d.id))}
        onCreated={(device) => {
          setAllDevices((prev) => [...prev, device])
        }}
      />
      <QuickCreateAuthProfile
        open={showCreateAuthProfile}
        onOpenChange={setShowCreateAuthProfile}
        onCreated={(profile) => {
          setAllProfiles((prev) => [...prev, profile])
        }}
      />
    </div>
  )
}
