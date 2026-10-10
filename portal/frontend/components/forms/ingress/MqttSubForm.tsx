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

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
}

export function MqttSubForm({ config, onChange }: FormProps) {
  const broker = (config.broker as string) ?? ''
  const topic = (config.topic as string) ?? ''
  const qos = (config.qos as number) ?? 0
  const mqttVersion = (config.mqtt_version as string) ?? '3.1.1'
  const caCertPem = (config.ca_cert_pem as string) ?? ''
  const clientCertPem = (config.client_cert_pem as string) ?? ''
  const clientKeyPem = (config.client_key_pem as string) ?? ''

  const isMqtts = broker.toLowerCase().startsWith('mqtts://')

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  return (
    <div className="space-y-5">
      <div className="space-y-1.5">
        <Label htmlFor="mqtt-broker">
          Broker <span className="text-destructive">*</span>
        </Label>
        <Input
          id="mqtt-broker"
          type="text"
          value={broker}
          maxLength={128}
          placeholder="mqtt://192.168.1.10:1883"
          onChange={(e) => set('broker', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          URI: mqtt:// (plain TCP) or mqtts:// (TLS)
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="mqtt-topic">
          Topic <span className="text-destructive">*</span>
        </Label>
        <Input
          id="mqtt-topic"
          type="text"
          value={topic}
          maxLength={64}
          placeholder="sensors/#"
          onChange={(e) => set('topic', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          MQTT topic filter. Use + for one level, # for remaining levels.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="mqtt-qos">QoS</Label>
        <Select
          value={String(qos)}
          onValueChange={(v) => set('qos', Number(v))}
        >
          <SelectTrigger id="mqtt-qos" className="w-40">
            <SelectValue />
          </SelectTrigger>
          <SelectContent>
            <SelectItem value="0">0 - At most once</SelectItem>
            <SelectItem value="1">1 - At least once</SelectItem>
          </SelectContent>
        </Select>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="mqtt-version">MQTT version</Label>
        <Select
          value={mqttVersion}
          onValueChange={(v) => set('mqtt_version', v)}
        >
          <SelectTrigger id="mqtt-version" className="w-40">
            <SelectValue />
          </SelectTrigger>
          <SelectContent>
            <SelectItem value="3.1.1">3.1.1</SelectItem>
            <SelectItem value="5">5.0</SelectItem>
          </SelectContent>
        </Select>
      </div>

      {isMqtts && (
        <>
          <div className="space-y-1.5">
            <Label htmlFor="mqtt-sub-ca-cert-pem">CA cert PEM</Label>
            <Textarea
              id="mqtt-sub-ca-cert-pem"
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
            <Label htmlFor="mqtt-sub-client-cert-pem">Client cert PEM</Label>
            <Textarea
              id="mqtt-sub-client-cert-pem"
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
            <Label htmlFor="mqtt-sub-client-key-pem">Client key PEM</Label>
            <EncryptableInput
              id="mqtt-sub-client-key-pem"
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
