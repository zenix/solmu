// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

import { useState, useEffect } from 'react'
import { getCryptoStatus } from '@/lib/api'

interface CryptoStatus {
  serverEncryption: boolean
  deviceConnected: boolean
}

// Module-level cache so multiple EncryptableInput instances on the same page
// don't each fire an API call.  Refreshed every 30 seconds.
let cached: CryptoStatus | null = null
let cachedAt = 0
const CACHE_TTL_MS = 30_000

async function fetchStatus(): Promise<CryptoStatus> {
  const now = Date.now()
  if (cached && now - cachedAt < CACHE_TTL_MS) return cached
  try {
    const s = await getCryptoStatus()
    cached = { serverEncryption: s.server_encryption, deviceConnected: s.device_connected }
  } catch {
    cached = { serverEncryption: false, deviceConnected: false }
  }
  cachedAt = Date.now()
  return cached
}

export function useCryptoStatus(): CryptoStatus | null {
  const [status, setStatus] = useState<CryptoStatus | null>(cached)

  useEffect(() => {
    let cancelled = false
    fetchStatus().then((s) => {
      if (!cancelled) setStatus(s)
    })
    return () => { cancelled = true }
  }, [])

  return status
}
