// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import { useEffect } from 'react'
import { useRouter } from 'next/navigation'

export default function VpnEditRedirectPage() {
  const router = useRouter()
  useEffect(() => {
    router.replace('/settings?tab=vpn')
  }, [router])
  return null
}
