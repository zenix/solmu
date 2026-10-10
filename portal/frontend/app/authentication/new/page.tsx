// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React from 'react'
import { useRouter } from 'next/navigation'
import Link from 'next/link'
import { ChevronLeft } from 'lucide-react'
import { Button } from '@/components/ui/button'
import { toast } from '@/components/ui/toast'
import { AuthProfileForm } from '@/components/auth-profile/AuthProfileForm'
import { createAuthProfile } from '@/lib/api'
import type { AuthProfile } from '@/lib/types'

export default function NewAuthProfilePage() {
  const router = useRouter()

  async function handleSubmit(data: Omit<AuthProfile, 'created_at' | 'updated_at'>) {
    await createAuthProfile(data)
    toast({ title: 'Auth profile created', variant: 'default' })
    router.push('/authentication')
  }

  return (
    <div className="flex flex-col gap-6">
      <div className="flex items-center gap-3">
        <Link href="/authentication">
          <Button variant="ghost" size="sm" className="h-8 px-2">
            <ChevronLeft className="h-4 w-4" />
          </Button>
        </Link>
        <div>
          <h1 className="text-2xl font-bold tracking-tight">New Auth Profile</h1>
          <p className="text-sm text-muted-foreground mt-1">
            Create a reusable authentication template.
          </p>
        </div>
      </div>

      <AuthProfileForm onSubmit={handleSubmit} submitLabel="Create Profile" idEditable />
    </div>
  )
}
