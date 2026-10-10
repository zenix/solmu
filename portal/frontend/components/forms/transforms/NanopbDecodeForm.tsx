// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Alert, AlertDescription } from '@/components/ui/alert'
import type { DeviceEntry } from '@/lib/types'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  devices?: DeviceEntry[]
}

export function NanopbDecodeForm(_props: FormProps) {
  return (
    <div className="space-y-4">
      <Alert variant="info">
        <AlertDescription>
          No configuration required. Decodes TLV binary payload to JSON. Place
          before filters or egress that expect JSON.
        </AlertDescription>
      </Alert>
    </div>
  )
}
