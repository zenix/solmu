'use client'

import { useEffect } from 'react'
import { useRouter } from 'next/navigation'

export default function ConfigPage() {
  const router = useRouter()
  useEffect(() => {
    router.replace('/configurations')
  }, [router])
  return null
}
