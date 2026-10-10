// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useEffect, useState } from 'react'
import { useParams, useRouter } from 'next/navigation'
import Link from 'next/link'
import { ChevronLeft, Loader2 } from 'lucide-react'
import { Button } from '@/components/ui/button'
import { toast } from '@/components/ui/toast'
import { AuthProfileForm } from '@/components/auth-profile/AuthProfileForm'
import { getAuthProfiles, updateAuthProfile } from '@/lib/api'
import type { AuthProfile } from '@/lib/types'

export default function EditAuthProfilePage() {
  const params = useParams()
  const router = useRouter()
  const profileId = decodeURIComponent(params.id as string)

  const [profile, setProfile] = useState<AuthProfile | null>(null)
  const [loading, setLoading] = useState(true)
  const [error, setError] = useState<string | null>(null)

  useEffect(() => {
    async function load() {
      setLoading(true)
      setError(null)
      try {
        const profiles = await getAuthProfiles()
        const found = profiles.find((p) => p.id === profileId)
        if (!found) {
          setError(`Auth profile '${profileId}' not found`)
        } else {
          setProfile(found)
        }
      } catch (e: unknown) {
        setError(e instanceof Error ? e.message : 'Failed to load auth profile.')
      } finally {
        setLoading(false)
      }
    }
    load()
  }, [profileId])

  async function handleSubmit(data: Omit<AuthProfile, 'created_at' | 'updated_at'>) {
    const { id: _id, ...updateData } = data
    await updateAuthProfile(profileId, updateData)
    toast({ title: 'Auth profile updated', variant: 'default' })
    router.push('/authentication')
  }

  if (loading) {
    return (
      <div className="flex items-center justify-center py-16 text-muted-foreground">
        <Loader2 className="h-6 w-6 animate-spin mr-3" />
        Loading auth profile…
      </div>
    )
  }

  if (error || !profile) {
    return (
      <div className="flex flex-col gap-4">
        <div className="rounded-lg border border-destructive/40 bg-destructive/10 px-5 py-4 text-sm text-destructive">
          {error ?? 'Auth profile not found'}
        </div>
        <Link href="/authentication">
          <Button variant="outline" size="sm">
            <ChevronLeft className="h-4 w-4 mr-2" />
            Back to Auth Profiles
          </Button>
        </Link>
      </div>
    )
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
          <h1 className="text-2xl font-bold tracking-tight">
            Edit: <span className="font-mono">{profileId}</span>
          </h1>
          <p className="text-sm text-muted-foreground mt-1">
            Update authentication profile settings.
          </p>
        </div>
      </div>

      <AuthProfileForm
        initial={profile}
        onSubmit={handleSubmit}
        submitLabel="Save Changes"
        idEditable={false}
      />
    </div>
  )
}
