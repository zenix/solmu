// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'
import { Textarea } from '@/components/ui/textarea'
import { EncryptableInput } from '@/components/ui/EncryptableInput'
import {
  Select,
  SelectContent,
  SelectItem,
  SelectTrigger,
  SelectValue,
} from '@/components/ui/select'
import type { DeviceEntry } from '@/lib/types'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  devices?: DeviceEntry[]
}

type MqttCredentials = 'none' | 'userpass'

function deriveMqttCredentials(config: Record<string, unknown>): MqttCredentials {
  if ('username' in config) return 'userpass'
  return 'none'
}

export function MqttPubForm({ config, onChange }: FormProps) {
  const broker = (config.broker as string) ?? ''
  const topic = (config.topic as string) ?? ''
  const qos = (config.qos as number) ?? 0
  const username = (config.username as string) ?? ''
  const password = (config.password as string) ?? ''
  const caCertPem = (config.ca_cert_pem as string) ?? ''
  const clientCertPem = (config.client_cert_pem as string) ?? ''
  const clientKeyPem = (config.client_key_pem as string) ?? ''

  const mqttCredentials = deriveMqttCredentials(config)
  const isMqtts = broker.toLowerCase().startsWith('mqtts://')

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  function setMqttCredentials(m: MqttCredentials) {
    const next = { ...config }
    delete next.username
    delete next.password
    if (m === 'userpass') { next.username = ''; next.password = '' }
    onChange(next)
  }

  return (
    <div className="space-y-5">
      <div className="space-y-1.5">
        <Label htmlFor="mqtt-pub-broker">
          Broker <span className="text-destructive">*</span>
        </Label>
        <Input
          id="mqtt-pub-broker"
          type="text"
          value={broker}
          maxLength={128}
          placeholder="mqtt://192.168.1.10:1883"
          onChange={(e) => set('broker', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          MQTT broker URI (mqtt:// or mqtts://).
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="mqtt-pub-topic">
          Topic <span className="text-destructive">*</span>
        </Label>
        <Input
          id="mqtt-pub-topic"
          type="text"
          value={topic}
          maxLength={64}
          placeholder="out/{device_id}/data"
          onChange={(e) => set('topic', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Topic to publish to. {'{device_id}'} is replaced at runtime.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="mqtt-pub-qos">QoS</Label>
        <Select
          value={String(qos)}
          onValueChange={(v) => set('qos', Number(v))}
        >
          <SelectTrigger id="mqtt-pub-qos" className="w-40">
            <SelectValue />
          </SelectTrigger>
          <SelectContent>
            <SelectItem value="0">0 - At most once</SelectItem>
            <SelectItem value="1">1 - At least once</SelectItem>
          </SelectContent>
        </Select>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="mqtt-pub-credentials">Broker credentials</Label>
        <Select
          value={mqttCredentials}
          onValueChange={(v) => setMqttCredentials(v as MqttCredentials)}
        >
          <SelectTrigger id="mqtt-pub-credentials" className="w-48">
            <SelectValue />
          </SelectTrigger>
          <SelectContent>
            <SelectItem value="none">None</SelectItem>
            <SelectItem value="userpass">Username / Password</SelectItem>
          </SelectContent>
        </Select>
      </div>

      {mqttCredentials === 'userpass' && (
        <>
          <div className="space-y-1.5">
            <Label htmlFor="mqtt-pub-username">Username</Label>
            <Input
              id="mqtt-pub-username"
              type="text"
              value={username}
              maxLength={64}
              placeholder="mqtt-user"
              onChange={(e) => set('username', e.target.value)}
            />
          </div>

          <div className="space-y-1.5">
            <Label htmlFor="mqtt-pub-password">Password</Label>
            <EncryptableInput
              id="mqtt-pub-password"
              value={password}
              onChange={(v) => set('password', v)}
              maxLength={128}
              placeholder="broker-password"
            />
          </div>
        </>
      )}

      {isMqtts && (
        <>
          <div className="space-y-1.5">
            <Label htmlFor="mqtt-pub-ca-cert-pem">CA cert PEM</Label>
            <Textarea
              id="mqtt-pub-ca-cert-pem"
              value={caCertPem}
              maxLength={2048}
              rows={6}
              placeholder={"-----BEGIN CERTIFICATE-----\n...\n-----END CERTIFICATE-----"}
              className="font-mono text-xs"
              onChange={(e) => set('ca_cert_pem', e.target.value)}
            />
            <p className="text-xs text-muted-foreground">
              Custom CA certificate PEM for broker TLS verification. If empty,
              system CA bundle is used.
            </p>
          </div>

          <div className="space-y-1.5">
            <Label htmlFor="mqtt-pub-client-cert-pem">Client cert PEM</Label>
            <Textarea
              id="mqtt-pub-client-cert-pem"
              value={clientCertPem}
              maxLength={2048}
              rows={6}
              placeholder={"-----BEGIN CERTIFICATE-----\n...\n-----END CERTIFICATE-----"}
              className="font-mono text-xs"
              onChange={(e) => set('client_cert_pem', e.target.value)}
            />
            <p className="text-xs text-muted-foreground">
              Client certificate PEM for mTLS authentication (optional).
            </p>
          </div>

          <div className="space-y-1.5">
            <Label htmlFor="mqtt-pub-client-key-pem">Client key PEM</Label>
            <EncryptableInput
              id="mqtt-pub-client-key-pem"
              value={clientKeyPem}
              onChange={(v) => set('client_key_pem', v)}
              maxLength={2048}
              placeholder={"-----BEGIN EC PRIVATE KEY-----\\n..."}
              multiline
              rows={6}
              className="font-mono text-xs"
            />
            <p className="text-xs text-muted-foreground">
              Client private key PEM for mTLS authentication (optional).
            </p>
          </div>
        </>
      )}
    </div>
  )
}
