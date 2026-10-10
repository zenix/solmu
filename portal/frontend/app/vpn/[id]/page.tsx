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
