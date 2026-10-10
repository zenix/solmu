// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'
import { Textarea } from '@/components/ui/textarea'
import { EncryptableInput } from '@/components/ui/EncryptableInput'
import { Alert, AlertTitle, AlertDescription } from '@/components/ui/alert'
import type { DeviceEntry } from '@/lib/types'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  devices?: DeviceEntry[]
}

export function GcpWifForm({ config, onChange }: FormProps) {
  const audience = (config.audience as string) ?? ''
  const serviceAccountEmail = (config.service_account_email as string) ?? ''
  const cloudRunUrl = (config.cloud_run_url as string) ?? ''
  const clientKeyPem = (config.client_key_pem as string) ?? ''
  const clientCertPem = (config.client_cert_pem as string) ?? ''
  const caCertPem = (config.ca_cert_pem as string) ?? ''

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  const certEmpty = clientCertPem.trim() === ''

  return (
    <div className="space-y-5">
      <Alert variant="info">
        <AlertTitle>Three-phase auth</AlertTitle>
        <AlertDescription>
          mTLS with device cert &rarr; STS federated token &rarr; IAM
          generateIdToken &rarr; Cloud Run POST. ID tokens are cached for 55
          minutes.
        </AlertDescription>
      </Alert>

      <div className="space-y-1.5">
        <Label htmlFor="gcp-audience">
          WIF audience <span className="text-destructive">*</span>
        </Label>
        <Textarea
          id="gcp-audience"
          value={audience}
          maxLength={256}
          rows={3}
          placeholder="//iam.googleapis.com/projects/123/locations/global/workloadIdentityPools/my-pool/providers/my-provider"
          onChange={(e) => set('audience', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Full WIF pool audience string (//iam.googleapis.com/...).
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="gcp-sa-email">
          Service account email <span className="text-destructive">*</span>
        </Label>
        <Input
          id="gcp-sa-email"
          type="text"
          value={serviceAccountEmail}
          maxLength={128}
          placeholder="my-sa@my-project.iam.gserviceaccount.com"
          onChange={(e) => set('service_account_email', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Service account email for generateIdToken.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="gcp-cloud-run-url">
          Cloud Run URL <span className="text-destructive">*</span>
        </Label>
        <Input
          id="gcp-cloud-run-url"
          type="text"
          value={cloudRunUrl}
          maxLength={256}
          placeholder="https://my-service-abc123-uc.a.run.app/ingest"
          onChange={(e) => set('cloud_run_url', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Cloud Run service URL (also used as ID token audience).
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="gcp-client-key-pem">
          Client key PEM <span className="text-destructive">*</span>
        </Label>
        <EncryptableInput
          multiline
          id="gcp-client-key-pem"
          value={clientKeyPem}
          onChange={(v) => set('client_key_pem', v)}
          maxLength={2048}
          rows={6}
          placeholder="-----BEGIN EC PRIVATE KEY-----..."
          className="font-mono text-xs"
        />
        <p className="text-xs text-muted-foreground">
          PEM of P-256 private key for mTLS to STS.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="gcp-client-cert-pem">Client cert PEM</Label>
        <Textarea
          id="gcp-client-cert-pem"
          value={clientCertPem}
          maxLength={2048}
          rows={6}
          placeholder="-----BEGIN CERTIFICATE-----&#10;...&#10;-----END CERTIFICATE-----"
          className="font-mono text-xs"
          onChange={(e) => set('client_cert_pem', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          PEM of client cert. If empty, reads from ATECC608C slot 8.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="gcp-ca-cert-pem">CA cert PEM</Label>
        <Textarea
          id="gcp-ca-cert-pem"
          value={caCertPem}
          maxLength={2048}
          rows={6}
          placeholder="-----BEGIN CERTIFICATE-----&#10;...&#10;-----END CERTIFICATE-----"
          className="font-mono text-xs"
          onChange={(e) => set('ca_cert_pem', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          Custom CA certificate PEM for STS/IAM verification. If empty, system
          CA bundle is used.
        </p>
      </div>

      {certEmpty && (
        <Alert variant="warning">
          <AlertTitle>Secure element required</AlertTitle>
          <AlertDescription>
            ATECC608C secure element (slot 8) required when client_cert_pem is
            empty.
          </AlertDescription>
        </Alert>
      )}
    </div>
  )
}
