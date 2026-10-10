// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'
import { Textarea } from '@/components/ui/textarea'
import { Switch } from '@/components/ui/switch'
import { EncryptableInput } from '@/components/ui/EncryptableInput'
import { Alert, AlertTitle, AlertDescription } from '@/components/ui/alert'
import type { DeviceEntry } from '@/lib/types'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  devices?: DeviceEntry[]
}

export function AwsIotForm({ config, onChange }: FormProps) {
  const endpoint = (config.endpoint as string) ?? ''
  const thingName = (config.thing_name as string) ?? ''
  const topicPrefix = (config.topic_prefix as string) ?? ''
  const includeDeviceId = (config.include_device_id as boolean) ?? false
  const clientKeyPem = (config.client_key_pem as string) ?? ''
  const caCertPem = (config.ca_cert_pem as string) ?? ''

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  const keyEmpty = clientKeyPem.trim() === ''

  return (
    <div className="space-y-5">
      <div className="space-y-1.5">
        <Label htmlFor="aws-endpoint">
          Endpoint <span className="text-destructive">*</span>
        </Label>
        <Input
          id="aws-endpoint"
          type="text"
          value={endpoint}
          maxLength={128}
          placeholder="abcdef-ats.iot.us-east-1.amazonaws.com"
          onChange={(e) => set('endpoint', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          AWS IoT custom endpoint hostname (e.g.
          abcdef-ats.iot.us-east-1.amazonaws.com).
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="aws-thing-name">
          Thing name <span className="text-destructive">*</span>
        </Label>
        <Input
          id="aws-thing-name"
          type="text"
          value={thingName}
          maxLength={64}
          placeholder="my-iot-device"
          onChange={(e) => set('thing_name', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">AWS IoT Thing name.</p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="aws-topic-prefix">Topic prefix</Label>
        <Input
          id="aws-topic-prefix"
          type="text"
          value={topicPrefix}
          maxLength={64}
          placeholder="dt/factory"
          onChange={(e) => set('topic_prefix', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Prefix prepended to published topics.
        </p>
      </div>

      <div className="flex items-start gap-3">
        <Switch
          id="aws-include-device-id"
          checked={includeDeviceId}
          onCheckedChange={(v) => set('include_device_id', v)}
        />
        <div className="space-y-1">
          <Label htmlFor="aws-include-device-id" className="leading-none">
            Include device ID in topic
          </Label>
          <p className="text-xs text-muted-foreground">
            Append device_id to topic path.
          </p>
        </div>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="aws-client-key-pem">Client key PEM</Label>
        <EncryptableInput
          multiline
          id="aws-client-key-pem"
          value={clientKeyPem}
          onChange={(v) => set('client_key_pem', v)}
          maxLength={2048}
          rows={6}
          placeholder="-----BEGIN EC PRIVATE KEY-----..."
          className="font-mono text-xs"
        />
        <p className="text-xs text-muted-foreground">
          EC P-256 private key PEM for mTLS. If empty, ATECC608C slot 0 is used
          for opaque signing.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="aws-ca-cert-pem">CA cert PEM</Label>
        <Textarea
          id="aws-ca-cert-pem"
          value={caCertPem}
          maxLength={2048}
          rows={6}
          placeholder="-----BEGIN CERTIFICATE-----&#10;...&#10;-----END CERTIFICATE-----"
          className="font-mono text-xs"
          onChange={(e) => set('ca_cert_pem', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Custom CA certificate PEM. If empty, system CA bundle is used.
        </p>
      </div>

      {keyEmpty && (
        <Alert variant="warning">
          <AlertTitle>Secure element required</AlertTitle>
          <AlertDescription>
            ATECC608C secure element (slot 8 for cert, slot 0 for key) is
            required when client_key_pem is empty.
          </AlertDescription>
        </Alert>
      )}
    </div>
  )
}
