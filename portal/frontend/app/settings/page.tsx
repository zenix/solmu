// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { Suspense, useEffect, useState } from 'react'
import { useSearchParams, useRouter } from 'next/navigation'
import {
  Loader2,
  AlertTriangle,
  Plus,
  Pencil,
  Trash2,
  Shield,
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
import {
  Tabs,
  TabsContent,
  TabsList,
  TabsTrigger,
} from '@/components/ui/tabs'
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
  getSettings,
  updateSettings,
  getVpnProfiles,
  createVpnProfile,
  updateVpnProfile,
  deleteVpnProfile,
} from '@/lib/api'
import { VpnProfileForm } from '@/components/vpn-profile/VpnProfileForm'
import type { AppSettings, VpnProfile } from '@/lib/types'

const BAUD_RATES = ['9600', '19200', '38400', '57600', '115200', '230400']

const EMPTY_SETTINGS: AppSettings = {
  default_mqtt_broker: '',
  default_mqtt_topic_prefix: '',
  default_serial_port: '',
  default_serial_baud: '115200',
  ota_broker: '',
}

// ─── Defaults Tab ──────────────────────────────────────────────────────────

function DefaultsTab() {
  const [settings, setSettings] = useState<AppSettings>(EMPTY_SETTINGS)
  const [loading, setLoading] = useState(true)
  const [error, setError] = useState<string | null>(null)
  const [saving, setSaving] = useState(false)
  const [isDirty, setIsDirty] = useState(false)

  async function load() {
    setLoading(true)
    setError(null)
    try {
      const s = await getSettings()
      setSettings(s)
    } catch (e: unknown) {
      setError(e instanceof Error ? e.message : 'Failed to load settings.')
    } finally {
      setLoading(false)
    }
  }

  useEffect(() => {
    load()
  }, [])

  function update(patch: Partial<AppSettings>) {
    setSettings((prev) => ({ ...prev, ...patch }))
    setIsDirty(true)
  }

  async function handleSave(e: React.FormEvent) {
    e.preventDefault()
    setSaving(true)
    try {
      const saved = await updateSettings(settings)
      setSettings(saved)
      setIsDirty(false)
      toast({ title: 'Settings saved', variant: 'success' })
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

  if (loading) {
    return (
      <div className="flex items-center justify-center py-20 text-muted-foreground">
        <Loader2 className="h-6 w-6 animate-spin mr-3" />
        Loading settings…
      </div>
    )
  }

  if (error) {
    return (
      <div className="flex flex-col gap-4">
        <div className="rounded-lg border border-destructive/40 bg-destructive/10 px-5 py-4 text-sm text-destructive">
          {error}
          <button className="ml-4 underline hover:no-underline" onClick={load}>
            Retry
          </button>
        </div>
      </div>
    )
  }

  return (
    <div className="flex flex-col gap-6">
      {isDirty && (
        <span className="text-xs text-amber-600 bg-amber-50 border border-amber-200 rounded-full px-3 py-1 self-start">
          Unsaved changes
        </span>
      )}

      {/* OTA Broker warning */}
      {!settings.ota_broker && (
        <div className="flex items-start gap-3 rounded-lg border border-amber-200 bg-amber-50 px-4 py-3 max-w-xl">
          <AlertTriangle className="h-4 w-4 text-amber-600 mt-0.5 shrink-0" />
          <div className="text-sm text-amber-800">
            <p className="font-semibold">OTA Broker URI not configured</p>
            <p className="text-xs mt-1">
              An OTA Broker URI is required to deploy configurations and models to gateway devices over MQTT.
              Set it below to enable OTA deployment.
            </p>
          </div>
        </div>
      )}

      <form onSubmit={handleSave} className="flex flex-col gap-8 max-w-xl">
        {/* MQTT Defaults */}
        <section className="flex flex-col gap-4">
          <h2 className="text-sm font-semibold uppercase tracking-wider text-muted-foreground border-b border-border pb-2">
            MQTT Defaults
          </h2>

          <div className="flex flex-col gap-1.5">
            <Label htmlFor="mqtt-broker">Default MQTT Broker</Label>
            <Input
              id="mqtt-broker"
              value={settings.default_mqtt_broker}
              onChange={(e) => update({ default_mqtt_broker: e.target.value })}
              placeholder="mqtt://broker.local:1883"
            />
          </div>

          <div className="flex flex-col gap-1.5">
            <Label htmlFor="mqtt-topic-prefix">Default MQTT Topic Prefix</Label>
            <Input
              id="mqtt-topic-prefix"
              value={settings.default_mqtt_topic_prefix}
              onChange={(e) => update({ default_mqtt_topic_prefix: e.target.value })}
              placeholder="gateway/config"
            />
          </div>

          <div className="flex flex-col gap-1.5">
            <Label htmlFor="ota-broker">OTA Broker URI</Label>
            <Input
              id="ota-broker"
              value={settings.ota_broker}
              onChange={(e) => update({ ota_broker: e.target.value })}
              placeholder="mqtt://broker.local:1883"
              disabled={saving}
            />
            <p className="text-xs text-muted-foreground">
              MQTT broker URI for device OTA config and model updates. Leave empty to disable.
            </p>
          </div>
        </section>

        {/* Serial Defaults */}
        <section className="flex flex-col gap-4">
          <h2 className="text-sm font-semibold uppercase tracking-wider text-muted-foreground border-b border-border pb-2">
            Serial Defaults
          </h2>

          <div className="flex flex-col gap-1.5">
            <Label htmlFor="serial-port">Default Serial Port</Label>
            <Input
              id="serial-port"
              value={settings.default_serial_port}
              onChange={(e) => update({ default_serial_port: e.target.value })}
              placeholder="/dev/ttyUSB0 or COM3"
            />
          </div>

          <div className="flex flex-col gap-1.5">
            <Label htmlFor="serial-baud">Default Serial Baud Rate</Label>
            <Select
              value={settings.default_serial_baud}
              onValueChange={(v) => update({ default_serial_baud: v })}
            >
              <SelectTrigger id="serial-baud">
                <SelectValue />
              </SelectTrigger>
              <SelectContent>
                {BAUD_RATES.map((b) => (
                  <SelectItem key={b} value={b}>
                    {b}
                  </SelectItem>
                ))}
              </SelectContent>
            </Select>
          </div>
        </section>

        {/* Submit */}
        <div className="flex items-center gap-3">
          <Button type="submit" disabled={saving || !isDirty}>
            {saving && <Loader2 className="h-4 w-4 mr-2 animate-spin" />}
            Save Settings
          </Button>
          {!isDirty && !saving && (
            <span className="text-xs text-muted-foreground">All changes saved.</span>
          )}
        </div>
      </form>
    </div>
  )
}

// ─── VPN Tab ──────────────────────────────────────────────────────────────

function VpnTab() {
  const [profiles, setProfiles] = useState<VpnProfile[]>([])
  const [loading, setLoading] = useState(true)
  const [error, setError] = useState<string | null>(null)
  const [deleteTarget, setDeleteTarget] = useState<VpnProfile | null>(null)
  const [deleting, setDeleting] = useState(false)
  const [editTarget, setEditTarget] = useState<VpnProfile | null>(null)
  const [showCreate, setShowCreate] = useState(false)

  async function load() {
    setLoading(true)
    setError(null)
    try {
      setProfiles(await getVpnProfiles())
    } catch (e: unknown) {
      setError(e instanceof Error ? e.message : 'Failed to load VPN profiles.')
    } finally {
      setLoading(false)
    }
  }

  useEffect(() => {
    load()
  }, [])

  async function handleDelete() {
    if (!deleteTarget) return
    setDeleting(true)
    try {
      await deleteVpnProfile(deleteTarget.id)
      toast({ title: 'VPN profile deleted', variant: 'default' })
      setDeleteTarget(null)
      await load()
    } catch (e: unknown) {
      toast({
        title: 'Delete failed',
        description: e instanceof Error ? e.message : 'Unknown error',
        variant: 'destructive',
      })
    } finally {
      setDeleting(false)
    }
  }

  async function handleCreate(data: Omit<VpnProfile, 'created_at' | 'updated_at'>) {
    await createVpnProfile(data)
    toast({ title: 'VPN profile created', variant: 'default' })
    setShowCreate(false)
    await load()
  }

  async function handleEdit(data: Omit<VpnProfile, 'created_at' | 'updated_at'>) {
    if (!editTarget) return
    const { id: _id, ...updateData } = data
    await updateVpnProfile(editTarget.id, updateData)
    toast({ title: 'VPN profile updated', variant: 'default' })
    setEditTarget(null)
    await load()
  }

  // Show create form
  if (showCreate) {
    return (
      <div className="flex flex-col gap-6">
        <div className="flex items-center justify-between">
          <h2 className="text-lg font-semibold">New VPN Profile</h2>
          <Button variant="outline" size="sm" onClick={() => setShowCreate(false)}>
            Cancel
          </Button>
        </div>
        <VpnProfileForm onSubmit={handleCreate} submitLabel="Create Profile" idEditable />
      </div>
    )
  }

  // Show edit form
  if (editTarget) {
    return (
      <div className="flex flex-col gap-6">
        <div className="flex items-center justify-between">
          <h2 className="text-lg font-semibold">
            Edit: <span className="font-mono">{editTarget.id}</span>
          </h2>
          <Button variant="outline" size="sm" onClick={() => setEditTarget(null)}>
            Cancel
          </Button>
        </div>
        <VpnProfileForm
          initial={editTarget}
          onSubmit={handleEdit}
          submitLabel="Save Changes"
          idEditable={false}
        />
      </div>
    )
  }

  return (
    <div className="flex flex-col gap-6">
      {/* Header row */}
      <div className="flex items-center justify-between">
        <p className="text-sm text-muted-foreground">
          WireGuard VPN configurations — attach to a Configuration for encrypted tunneling.
        </p>
        <Button size="sm" onClick={() => setShowCreate(true)}>
          <Plus className="h-4 w-4 mr-2" />
          New Profile
        </Button>
      </div>

      {/* Content */}
      {loading ? (
        <div className="flex items-center justify-center py-16 text-muted-foreground">
          <Loader2 className="h-6 w-6 animate-spin mr-3" />
          Loading VPN profiles…
        </div>
      ) : error ? (
        <div className="rounded-lg border border-destructive/40 bg-destructive/10 px-5 py-4 text-sm text-destructive">
          {error}
          <button className="ml-4 underline hover:no-underline" onClick={load}>
            Retry
          </button>
        </div>
      ) : profiles.length === 0 ? (
        <div className="flex flex-col items-center justify-center gap-4 rounded-lg border border-dashed border-border py-16 text-center">
          <Shield className="h-10 w-10 text-muted-foreground/40" />
          <div>
            <p className="text-sm font-medium text-muted-foreground">No VPN profiles yet</p>
            <p className="text-xs text-muted-foreground/70 mt-1">
              Create a WireGuard VPN configuration for your edge devices.
            </p>
          </div>
          <Button variant="outline" size="sm" onClick={() => setShowCreate(true)}>
            <Plus className="h-4 w-4 mr-2" />
            New Profile
          </Button>
        </div>
      ) : (
        <div className="rounded-lg border border-border overflow-hidden">
          <table className="w-full text-sm">
            <thead className="bg-muted/50 border-b border-border">
              <tr>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">ID</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Name</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Peer Endpoint</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Address</th>
                <th className="text-left px-4 py-3 font-medium text-muted-foreground">Description</th>
                <th className="text-right px-4 py-3 font-medium text-muted-foreground">Actions</th>
              </tr>
            </thead>
            <tbody>
              {profiles.map((p, i) => (
                <tr
                  key={p.id}
                  className={`border-b border-border last:border-0 hover:bg-muted/30 transition-colors ${
                    i % 2 === 0 ? '' : 'bg-muted/10'
                  }`}
                >
                  <td className="px-4 py-3">
                    <span className="font-mono font-semibold">{p.id}</span>
                  </td>
                  <td className="px-4 py-3">{p.name}</td>
                  <td className="px-4 py-3 font-mono text-xs">{p.peer_endpoint}</td>
                  <td className="px-4 py-3 font-mono text-xs">{p.address}</td>
                  <td className="px-4 py-3 text-muted-foreground">
                    {p.description ?? <span className="italic text-muted-foreground/50">&mdash;</span>}
                  </td>
                  <td className="px-4 py-3">
                    <div className="flex items-center justify-end gap-1">
                      <Button
                        variant="ghost"
                        size="sm"
                        className="h-8 px-2"
                        onClick={() => setEditTarget(p)}
                      >
                        <Pencil className="h-3.5 w-3.5" />
                        <span className="ml-1.5 hidden sm:inline">Edit</span>
                      </Button>
                      <Button
                        variant="ghost"
                        size="sm"
                        className="h-8 px-2 text-muted-foreground hover:text-destructive"
                        onClick={() => setDeleteTarget(p)}
                      >
                        <Trash2 className="h-3.5 w-3.5" />
                        <span className="ml-1.5 hidden sm:inline">Delete</span>
                      </Button>
                    </div>
                  </td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>
      )}

      {/* Delete confirmation dialog */}
      <Dialog open={!!deleteTarget} onOpenChange={(open) => !open && setDeleteTarget(null)}>
        <DialogContent>
          <DialogHeader>
            <DialogTitle>Delete VPN Profile</DialogTitle>
            <DialogDescription>
              Are you sure you want to delete VPN profile{' '}
              <span className="font-mono font-semibold">{deleteTarget?.id}</span>? This action
              cannot be undone. Profiles referenced by configurations cannot be deleted.
            </DialogDescription>
          </DialogHeader>
          <DialogFooter>
            <Button variant="outline" onClick={() => setDeleteTarget(null)} disabled={deleting}>
              Cancel
            </Button>
            <Button variant="destructive" onClick={handleDelete} disabled={deleting}>
              {deleting && <Loader2 className="h-4 w-4 mr-2 animate-spin" />}
              Delete
            </Button>
          </DialogFooter>
        </DialogContent>
      </Dialog>
    </div>
  )
}

// ─── Settings Page (inner, uses useSearchParams) ──────────────────────────

function SettingsPageInner() {
  const searchParams = useSearchParams()
  const router = useRouter()
  const tab = searchParams.get('tab') ?? 'defaults'

  return (
    <div className="flex flex-col gap-6">
      {/* Header */}
      <div>
        <h1 className="text-2xl font-bold tracking-tight">Settings</h1>
        <p className="text-sm text-muted-foreground mt-1">
          Configure defaults for MQTT, Serial, and VPN connections.
          Per-device security keys are managed in{' '}
          <a href="/edge-devices" className="underline hover:no-underline">Gateways</a>.
        </p>
      </div>

      <Tabs
        value={tab}
        onValueChange={(v) => router.replace(`/settings?tab=${v}`)}
      >
        <TabsList>
          <TabsTrigger value="defaults">Defaults</TabsTrigger>
          <TabsTrigger value="vpn">VPN Profiles</TabsTrigger>
        </TabsList>

        <TabsContent value="defaults" forceMount className="data-[state=inactive]:hidden">
          <DefaultsTab />
        </TabsContent>

        <TabsContent value="vpn" forceMount className="data-[state=inactive]:hidden">
          <VpnTab />
        </TabsContent>
      </Tabs>
    </div>
  )
}

// ─── Settings Page (export with Suspense for useSearchParams) ─────────────

export default function SettingsPage() {
  return (
    <Suspense fallback={
      <div className="flex items-center justify-center py-20 text-muted-foreground">
        <Loader2 className="h-6 w-6 animate-spin mr-3" />
        Loading settings…
      </div>
    }>
      <SettingsPageInner />
    </Suspense>
  )
}
