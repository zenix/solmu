// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'
import { Textarea } from '@/components/ui/textarea'
import { Switch } from '@/components/ui/switch'
import { Alert, AlertTitle, AlertDescription } from '@/components/ui/alert'
import type { DeviceEntry } from '@/lib/types'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  devices?: DeviceEntry[]
}

export function AzureIotForm({ config, onChange }: FormProps) {
  const hubHostname = (config.hub_hostname as string) ?? ''
  const deviceId = (config.device_id as string) ?? ''
  const sasTtlS = (config.sas_ttl_s as number) ?? 3600
  const includeDeviceId = (config.include_device_id as boolean) ?? false
  const caCertPem = (config.ca_cert_pem as string) ?? ''

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  return (
    <div className="space-y-5">
      <Alert variant="warning">
        <AlertTitle>Secure element required</AlertTitle>
        <AlertDescription>
          Requires ATECC608C secure element (slot 1) for SAS token HMAC
          generation.
        </AlertDescription>
      </Alert>

      <div className="space-y-1.5">
        <Label htmlFor="azure-hub-hostname">
          Hub hostname <span className="text-destructive">*</span>
        </Label>
        <Input
          id="azure-hub-hostname"
          type="text"
          value={hubHostname}
          maxLength={128}
          placeholder="MyHub.azure-devices.net"
          onChange={(e) => set('hub_hostname', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Azure IoT Hub hostname (e.g. MyHub.azure-devices.net).
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="azure-device-id">
          Device ID <span className="text-destructive">*</span>
        </Label>
        <Input
          id="azure-device-id"
          type="text"
          value={deviceId}
          maxLength={64}
          placeholder="my-iot-device"
          onChange={(e) => set('device_id', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Device ID registered in Azure IoT Hub.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="azure-sas-ttl">SAS token TTL (seconds)</Label>
        <Input
          id="azure-sas-ttl"
          type="number"
          value={sasTtlS}
          min={60}
          onChange={(e) => set('sas_ttl_s', Number(e.target.value))}
        />
        <p className="text-xs text-muted-foreground">
          SAS token validity in seconds. Refreshed 60s before expiry.
        </p>
      </div>

      <div className="flex items-start gap-3">
        <Switch
          id="azure-include-device-id"
          checked={includeDeviceId}
          onCheckedChange={(v) => set('include_device_id', v)}
        />
        <div className="space-y-1">
          <Label htmlFor="azure-include-device-id" className="leading-none">
            Include source device ID header
          </Label>
          <p className="text-xs text-muted-foreground">
            If true, adds iothub-app-device-id header with source device_id.
          </p>
        </div>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="azure-ca-cert-pem">CA cert PEM</Label>
        <Textarea
          id="azure-ca-cert-pem"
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
    </div>
  )
}
