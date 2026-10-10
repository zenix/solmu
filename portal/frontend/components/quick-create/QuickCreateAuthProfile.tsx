// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useState } from 'react'
import {
  Dialog,
  DialogContent,
  DialogHeader,
  DialogTitle,
  DialogDescription,
} from '@/components/ui/dialog'
import { toast } from '@/components/ui/toast'
import { AuthProfileForm } from '@/components/auth-profile/AuthProfileForm'
import { createAuthProfile } from '@/lib/api'
import type { AuthProfile } from '@/lib/types'

interface QuickCreateAuthProfileProps {
  open: boolean
  onOpenChange: (open: boolean) => void
  onCreated: (profile: AuthProfile) => void
}

export function QuickCreateAuthProfile({ open, onOpenChange, onCreated }: QuickCreateAuthProfileProps) {
  async function handleSubmit(data: Omit<AuthProfile, 'created_at' | 'updated_at'>) {
    const created = await createAuthProfile(data)
    toast({ title: `Auth profile "${data.name}" created`, variant: 'default' })
    onCreated(created)
    onOpenChange(false)
  }

  return (
    <Dialog open={open} onOpenChange={onOpenChange}>
      <DialogContent className="max-w-lg max-h-[85vh] overflow-y-auto">
        <DialogHeader>
          <DialogTitle>Quick Create Auth Profile</DialogTitle>
          <DialogDescription>
            Create a new authentication profile without leaving this page.
          </DialogDescription>
        </DialogHeader>
        <AuthProfileForm
          onSubmit={handleSubmit}
          submitLabel="Create Profile"
        />
      </DialogContent>
    </Dialog>
  )
}
