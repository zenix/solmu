// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useState } from 'react'
import { Input } from '@/components/ui/input'
import { Label } from '@/components/ui/label'
import { Button } from '@/components/ui/button'
import { EncryptableInput } from '@/components/ui/EncryptableInput'
import {
  Select,
  SelectContent,
  SelectItem,
  SelectTrigger,
  SelectValue,
} from '@/components/ui/select'
import { Loader2 } from 'lucide-react'
import type { AuthMethod, AuthProfile } from '@/lib/types'

const METHOD_LABELS: Record<AuthMethod, string> = {
  none: 'None (open access)',
  psk: 'Pre-Shared Key (PSK)',
  token: 'Token',
  userpass: 'Username / Password',
  cert: 'Certificate (mTLS)',
}

const ALL_METHODS: AuthMethod[] = ['none', 'psk', 'token', 'userpass', 'cert']

interface AuthProfileFormProps {
  initial?: AuthProfile
  onSubmit: (data: Omit<AuthProfile, 'created_at' | 'updated_at'>) => Promise<void>
  submitLabel: string
  idEditable?: boolean
}

export function AuthProfileForm({
  initial,
  onSubmit,
  submitLabel,
  idEditable = true,
}: AuthProfileFormProps) {
  const [id, setId] = useState(initial?.id ?? '')
  const [name, setName] = useState(initial?.name ?? '')
  const [description, setDescription] = useState(initial?.description ?? '')
  const [method, setMethod] = useState<AuthMethod>(initial?.method ?? 'none')
  const [psk, setPsk] = useState(initial?.psk ?? '')
  const [pskHex, setPskHex] = useState(initial?.psk_hex ?? '')
  const [ateccSlot, setAteccSlot] = useState<number | undefined>(initial?.atecc_slot)
  const [token, setToken] = useState(initial?.token ?? '')
  const [username, setUsername] = useState(initial?.username ?? '')
  const [password, setPassword] = useState(initial?.password ?? '')

  const [pskMode, setPskMode] = useState<'text' | 'hex' | 'atecc'>(
    initial?.atecc_slot !== undefined ? 'atecc' : initial?.psk_hex ? 'hex' : 'text'
  )

  const [saving, setSaving] = useState(false)
  const [error, setError] = useState<string | null>(null)

  function handleMethodChange(m: AuthMethod) {
    setMethod(m)
    // Reset all credential fields on method change
    setPsk('')
    setPskHex('')
    setAteccSlot(undefined)
    setToken('')
    setUsername('')
    setPassword('')
    setPskMode('text')
  }

  async function handleSubmit(e: React.FormEvent) {
    e.preventDefault()
    setError(null)
    setSaving(true)

    try {
      const data: Omit<AuthProfile, 'created_at' | 'updated_at'> = {
        id,
        name,
        description: description || undefined,
        method,
      }

      if (method === 'psk') {
        if (pskMode === 'atecc') {
          data.atecc_slot = ateccSlot ?? 4
        } else if (pskMode === 'hex') {
          data.psk_hex = pskHex
        } else {
          data.psk = psk
        }
      } else if (method === 'token') {
        data.token = token
      } else if (method === 'userpass') {
        data.username = username
        data.password = password
      }

      await onSubmit(data)
    } catch (err: unknown) {
      setError(err instanceof Error ? err.message : 'Unknown error')
    } finally {
      setSaving(false)
    }
  }

  const idValid = /^[A-Za-z0-9_-]+$/.test(id) && id.length <= 64

  return (
    <form onSubmit={handleSubmit} className="space-y-6 max-w-xl">
      {error && (
        <div className="rounded-lg border border-destructive/40 bg-destructive/10 px-4 py-3 text-sm text-destructive">
          {error}
        </div>
      )}

      {/* ID */}
      <div className="space-y-1.5">
        <Label htmlFor="ap-id">
          Profile ID <span className="text-destructive">*</span>
        </Label>
        <Input
          id="ap-id"
          value={id}
          onChange={(e) => setId(e.target.value)}
          placeholder="e.g. warehouse_psk"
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
        <Label htmlFor="ap-name">
          Display Name <span className="text-destructive">*</span>
        </Label>
        <Input
          id="ap-name"
          value={name}
          onChange={(e) => setName(e.target.value)}
          placeholder="e.g. Warehouse PSK Auth"
          maxLength={100}
          required
        />
      </div>

      {/* Description */}
      <div className="space-y-1.5">
        <Label htmlFor="ap-desc">Description</Label>
        <Input
          id="ap-desc"
          value={description}
          onChange={(e) => setDescription(e.target.value)}
          placeholder="Optional description"
        />
      </div>

      {/* Method */}
      <div className="space-y-1.5">
        <Label>
          Authentication Method <span className="text-destructive">*</span>
        </Label>
        <Select value={method} onValueChange={(v) => handleMethodChange(v as AuthMethod)}>
          <SelectTrigger className="w-64">
            <SelectValue />
          </SelectTrigger>
          <SelectContent>
            {ALL_METHODS.map((m) => (
              <SelectItem key={m} value={m}>
                {METHOD_LABELS[m]}
              </SelectItem>
            ))}
          </SelectContent>
        </Select>
      </div>

      {/* PSK fields */}
      {method === 'psk' && (
        <div className="space-y-4 rounded-md border border-border p-4">
          <div className="space-y-1.5">
            <Label className="text-xs">Key Source</Label>
            <Select
              value={pskMode}
              onValueChange={(v) => {
                setPskMode(v as 'text' | 'hex' | 'atecc')
                if (v === 'atecc') {
                  setAteccSlot(4)
                  setPsk('')
                  setPskHex('')
                } else {
                  setAteccSlot(undefined)
                }
              }}
            >
              <SelectTrigger className="w-56">
                <SelectValue />
              </SelectTrigger>
              <SelectContent>
                <SelectItem value="text">Software key (text)</SelectItem>
                <SelectItem value="hex">Software key (hex)</SelectItem>
                <SelectItem value="atecc">ATECC608B slot</SelectItem>
              </SelectContent>
            </Select>
          </div>

          {pskMode === 'atecc' ? (
            <div className="space-y-1.5">
              <Label className="text-xs">ATECC Slot</Label>
              <Select
                value={String(ateccSlot ?? 4)}
                onValueChange={(v) => setAteccSlot(Number(v))}
              >
                <SelectTrigger className="w-40">
                  <SelectValue />
                </SelectTrigger>
                <SelectContent>
                  <SelectItem value="4">Slot 4 (primary)</SelectItem>
                  <SelectItem value="5">Slot 5 (backup)</SelectItem>
                </SelectContent>
              </Select>
              <p className="text-xs text-muted-foreground">
                Hardware HMAC using the ATECC608B chip. The key never leaves the chip.
              </p>
            </div>
          ) : pskMode === 'hex' ? (
            <div className="space-y-1.5">
              <Label className="text-xs" htmlFor="ap-psk-hex">
                PSK (hex) <span className="text-destructive">*</span>
              </Label>
              <EncryptableInput
                id="ap-psk-hex"
                value={pskHex}
                placeholder="64 hex chars (32 bytes)"
                onChange={setPskHex}
              />
              <p className="text-xs text-muted-foreground">
                Hex-encoded raw bytes (32 bytes = 64 hex chars).
              </p>
            </div>
          ) : (
            <div className="space-y-1.5">
              <Label className="text-xs" htmlFor="ap-psk">
                PSK (text) <span className="text-destructive">*</span>
              </Label>
              <EncryptableInput
                id="ap-psk"
                value={psk}
                placeholder="Enter PSK string"
                onChange={setPsk}
              />
            </div>
          )}
        </div>
      )}

      {/* Token field */}
      {method === 'token' && (
        <div className="space-y-1.5 rounded-md border border-border p-4">
          <Label className="text-xs" htmlFor="ap-token">
            Token <span className="text-destructive">*</span>
          </Label>
          <EncryptableInput
            id="ap-token"
            value={token}
            placeholder="e.g. Bearer xyz..."
            onChange={setToken}
          />
        </div>
      )}

      {/* Userpass fields */}
      {method === 'userpass' && (
        <div className="space-y-4 rounded-md border border-border p-4">
          <div className="space-y-1.5">
            <Label className="text-xs" htmlFor="ap-user">
              Username <span className="text-destructive">*</span>
            </Label>
            <Input
              id="ap-user"
              value={username}
              onChange={(e) => setUsername(e.target.value)}
              placeholder="username"
              maxLength={64}
            />
          </div>
          <div className="space-y-1.5">
            <Label className="text-xs" htmlFor="ap-pass">
              Password <span className="text-destructive">*</span>
            </Label>
            <EncryptableInput
              id="ap-pass"
              value={password}
              placeholder="password"
              onChange={setPassword}
            />
          </div>
        </div>
      )}

      {/* Cert info */}
      {method === 'cert' && (
        <div className="rounded-md border border-border p-4">
          <p className="text-sm text-muted-foreground">
            Certificate-based auth: the device certificate is provisioned on-device via ATECC608B.
            Enable mTLS on an HTTPS Listen ingress to enforce mutual TLS. No additional configuration needed here.
          </p>
        </div>
      )}

      {/* Submit */}
      <Button type="submit" disabled={saving || !id || !name || !idValid}>
        {saving && <Loader2 className="h-4 w-4 mr-2 animate-spin" />}
        {submitLabel}
      </Button>
    </form>
  )
}
