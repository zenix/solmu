'use client'

import { useEffect } from 'react'
import { useRouter } from 'next/navigation'

export default function VpnNewRedirectPage() {
  const router = useRouter()
  useEffect(() => {
    router.replace('/settings?tab=vpn')
  }, [router])
  return null
}
