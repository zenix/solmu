// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useState } from 'react'
import { Input } from '@/components/ui/input'
import { Label } from '@/components/ui/label'
import { Button } from '@/components/ui/button'
import { EncryptableInput } from '@/components/ui/EncryptableInput'
import { Switch } from '@/components/ui/switch'
import { Loader2 } from 'lucide-react'
import type { VpnProfile } from '@/lib/types'

interface VpnProfileFormProps {
  initial?: VpnProfile
  onSubmit: (data: Omit<VpnProfile, 'created_at' | 'updated_at'>) => Promise<void>
  submitLabel: string
  idEditable?: boolean
}

export function VpnProfileForm({
  initial,
  onSubmit,
  submitLabel,
  idEditable = true,
}: VpnProfileFormProps) {
  const [id, setId] = useState(initial?.id ?? '')
  const [name, setName] = useState(initial?.name ?? '')
  const [description, setDescription] = useState(initial?.description ?? '')
  const [enabled, setEnabled] = useState(initial?.enabled ?? true)
  const [privateKey, setPrivateKey] = useState(initial?.private_key ?? '')
  const [address, setAddress] = useState(initial?.address ?? '')
  const [netmask, setNetmask] = useState(initial?.netmask ?? '')
  const [dns, setDns] = useState(initial?.dns ?? '')
  const [listenPort, setListenPort] = useState<string>(initial?.listen_port?.toString() ?? '')
  const [peerPublicKey, setPeerPublicKey] = useState(initial?.peer_public_key ?? '')
  const [peerPresharedKey, setPeerPresharedKey] = useState(initial?.peer_preshared_key ?? '')
  const [peerEndpoint, setPeerEndpoint] = useState(initial?.peer_endpoint ?? '')
  const [peerAllowedIps, setPeerAllowedIps] = useState(initial?.peer_allowed_ips ?? '')
  const [peerPersistentKeepalive, setPeerPersistentKeepalive] = useState<string>(
    initial?.peer_persistent_keepalive?.toString() ?? ''
  )
  const [reconnectIntervalSec, setReconnectIntervalSec] = useState<string>(
    initial?.reconnect_interval_sec?.toString() ?? ''
  )
  const [connectTimeoutSec, setConnectTimeoutSec] = useState<string>(
    initial?.connect_timeout_sec?.toString() ?? ''
  )

  const [saving, setSaving] = useState(false)
  const [error, setError] = useState<string | null>(null)

  const idValid = /^[A-Za-z0-9_-]+$/.test(id) && id.length <= 64

  async function handleSubmit(e: React.FormEvent) {
    e.preventDefault()
    setError(null)
    setSaving(true)

    try {
      const data: Omit<VpnProfile, 'created_at' | 'updated_at'> = {
        id,
        name,
        description: description || undefined,
        enabled,
        private_key: privateKey,
        address,
        netmask: netmask || undefined,
        dns: dns || undefined,
        listen_port: listenPort ? parseInt(listenPort, 10) : undefined,
        peer_public_key: peerPublicKey,
        peer_preshared_key: peerPresharedKey || undefined,
        peer_endpoint: peerEndpoint,
        peer_allowed_ips: peerAllowedIps,
        peer_persistent_keepalive: peerPersistentKeepalive
          ? parseInt(peerPersistentKeepalive, 10)
          : undefined,
        reconnect_interval_sec: reconnectIntervalSec
          ? parseInt(reconnectIntervalSec, 10)
          : undefined,
        connect_timeout_sec: connectTimeoutSec
          ? parseInt(connectTimeoutSec, 10)
          : undefined,
      }

      await onSubmit(data)
    } catch (err: unknown) {
      setError(err instanceof Error ? err.message : 'Unknown error')
    } finally {
      setSaving(false)
    }
  }

  const canSubmit = id && name && idValid && privateKey && address && peerPublicKey && peerEndpoint && peerAllowedIps

  return (
    <form onSubmit={handleSubmit} className="space-y-6 max-w-xl">
      {error && (
        <div className="rounded-lg border border-destructive/40 bg-destructive/10 px-4 py-3 text-sm text-destructive">
          {error}
        </div>
      )}

      {/* ID */}
      <div className="space-y-1.5">
        <Label htmlFor="vpn-id">
          Profile ID <span className="text-destructive">*</span>
        </Label>
        <Input
          id="vpn-id"
          value={id}
          onChange={(e) => setId(e.target.value)}
          placeholder="e.g. vpn_office"
          maxLength={64}
          disabled={!idEditable}
          required
        />
        {id && !idValid && (
          <p className="text-xs text-destructive">
            Only letters, digits, underscores, and hyphens allowed (max 64 chars).
          </p>
        )}
      </div>

      {/* Name */}
      <div className="space-y-1.5">
        <Label htmlFor="vpn-name">
          Display Name <span className="text-destructive">*</span>
        </Label>
        <Input
          id="vpn-name"
          value={name}
          onChange={(e) => setName(e.target.value)}
          placeholder="e.g. Office VPN"
          maxLength={100}
          required
        />
      </div>

      {/* Description */}
      <div className="space-y-1.5">
        <Label htmlFor="vpn-desc">Description</Label>
        <Input
          id="vpn-desc"
          value={description}
          onChange={(e) => setDescription(e.target.value)}
          placeholder="Optional description"
        />
      </div>

      {/* Enabled */}
      <div className="flex items-center gap-3">
        <Switch id="vpn-enabled" checked={enabled} onCheckedChange={setEnabled} />
        <Label htmlFor="vpn-enabled">Enabled</Label>
      </div>

      {/* Interface section */}
      <div className="space-y-4 rounded-md border border-border p-4">
        <h3 className="text-sm font-semibold text-muted-foreground uppercase tracking-wide">Interface</h3>

        <div className="space-y-1.5">
          <Label htmlFor="vpn-privkey">
            Private Key <span className="text-destructive">*</span>
          </Label>
          <EncryptableInput
            id="vpn-privkey"
            value={privateKey}
            placeholder="WireGuard private key (base64)"
            onChange={setPrivateKey}
          />
          <p className="text-xs text-muted-foreground">Encrypted at rest on the server.</p>
        </div>

        <div className="grid grid-cols-2 gap-4">
          <div className="space-y-1.5">
            <Label htmlFor="vpn-address">
              Address <span className="text-destructive">*</span>
            </Label>
            <Input
              id="vpn-address"
              value={address}
              onChange={(e) => setAddress(e.target.value)}
              placeholder="e.g. 10.99.0.2"
              required
            />
          </div>
          <div className="space-y-1.5">
            <Label htmlFor="vpn-netmask">Netmask</Label>
            <Input
              id="vpn-netmask"
              value={netmask}
              onChange={(e) => setNetmask(e.target.value)}
              placeholder="255.255.255.0"
            />
          </div>
        </div>

        <div className="grid grid-cols-2 gap-4">
          <div className="space-y-1.5">
            <Label htmlFor="vpn-dns">DNS</Label>
            <Input
              id="vpn-dns"
              value={dns}
              onChange={(e) => setDns(e.target.value)}
              placeholder="e.g. 1.1.1.1"
            />
          </div>
          <div className="space-y-1.5">
            <Label htmlFor="vpn-listen-port">Listen Port</Label>
            <Input
              id="vpn-listen-port"
              type="number"
              value={listenPort}
              onChange={(e) => setListenPort(e.target.value)}
              placeholder="Random"
            />
          </div>
        </div>
      </div>

      {/* Peer section */}
      <div className="space-y-4 rounded-md border border-border p-4">
        <h3 className="text-sm font-semibold text-muted-foreground uppercase tracking-wide">Peer</h3>

        <div className="space-y-1.5">
          <Label htmlFor="vpn-peer-pubkey">
            Public Key <span className="text-destructive">*</span>
          </Label>
          <Input
            id="vpn-peer-pubkey"
            value={peerPublicKey}
            onChange={(e) => setPeerPublicKey(e.target.value)}
            placeholder="Peer's WireGuard public key (base64)"
            required
          />
        </div>

        <div className="space-y-1.5">
          <Label htmlFor="vpn-peer-psk">Preshared Key</Label>
          <EncryptableInput
            id="vpn-peer-psk"
            value={peerPresharedKey}
            placeholder="Optional preshared key (base64)"
            onChange={setPeerPresharedKey}
          />
          <p className="text-xs text-muted-foreground">Encrypted at rest on the server.</p>
        </div>

        <div className="space-y-1.5">
          <Label htmlFor="vpn-peer-endpoint">
            Endpoint <span className="text-destructive">*</span>
          </Label>
          <Input
            id="vpn-peer-endpoint"
            value={peerEndpoint}
            onChange={(e) => setPeerEndpoint(e.target.value)}
            placeholder="e.g. vpn.example.com:51820"
            required
          />
        </div>

        <div className="space-y-1.5">
          <Label htmlFor="vpn-peer-allowed-ips">
            Allowed IPs <span className="text-destructive">*</span>
          </Label>
          <Input
            id="vpn-peer-allowed-ips"
            value={peerAllowedIps}
            onChange={(e) => setPeerAllowedIps(e.target.value)}
            placeholder="e.g. 10.99.0.0/24"
            required
          />
        </div>

        <div className="space-y-1.5">
          <Label htmlFor="vpn-peer-keepalive">Persistent Keepalive (seconds)</Label>
          <Input
            id="vpn-peer-keepalive"
            type="number"
            value={peerPersistentKeepalive}
            onChange={(e) => setPeerPersistentKeepalive(e.target.value)}
            placeholder="e.g. 25"
          />
        </div>
      </div>

      {/* Reconnect settings */}
      <div className="space-y-4 rounded-md border border-border p-4">
        <h3 className="text-sm font-semibold text-muted-foreground uppercase tracking-wide">Reconnect</h3>
        <div className="grid grid-cols-2 gap-4">
          <div className="space-y-1.5">
            <Label htmlFor="vpn-reconnect">Reconnect Interval (seconds)</Label>
            <Input
              id="vpn-reconnect"
              type="number"
              value={reconnectIntervalSec}
              onChange={(e) => setReconnectIntervalSec(e.target.value)}
              placeholder="30"
            />
          </div>
          <div className="space-y-1.5">
            <Label htmlFor="vpn-timeout">Connect Timeout (seconds)</Label>
            <Input
              id="vpn-timeout"
              type="number"
              value={connectTimeoutSec}
              onChange={(e) => setConnectTimeoutSec(e.target.value)}
              placeholder="60"
            />
          </div>
        </div>
      </div>

      {/* Submit */}
      <Button type="submit" disabled={saving || !canSubmit}>
        {saving && <Loader2 className="h-4 w-4 mr-2 animate-spin" />}
        {submitLabel}
      </Button>
    </form>
  )
}
