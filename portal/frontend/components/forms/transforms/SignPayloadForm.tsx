// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Alert, AlertTitle, AlertDescription } from '@/components/ui/alert'
import type { DeviceEntry } from '@/lib/types'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  devices?: DeviceEntry[]
}

export function SignPayloadForm(_props: FormProps) {
  return (
    <div className="space-y-4">
      <Alert variant="info">
        <AlertDescription>No configuration required.</AlertDescription>
      </Alert>

      <Alert variant="warning">
        <AlertTitle>Secure element required</AlertTitle>
        <AlertDescription>
          Requires ATECC608C secure element (slot 0). No-op on hardware without
          the secure element.
        </AlertDescription>
      </Alert>
    </div>
  )
}
