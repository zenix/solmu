// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React from 'react'
import Link from 'next/link'
import { usePathname } from 'next/navigation'
import {
  LayoutDashboard,
  GitBranch,
  Cpu,
  Server,
  Layers,
  UploadCloud,
  Settings,
  Radio,
  Brain,
  ShieldCheck,
  Wrench,
} from 'lucide-react'
import { cn } from '@/lib/utils'

interface NavItem {
  label: string
  href: string
  icon: React.ElementType
}

interface NavSection {
  title?: string
  items: NavItem[]
}

const navSections: NavSection[] = [
  {
    items: [
      { label: 'Dashboard', href: '/', icon: LayoutDashboard },
    ],
  },
  {
    title: 'Build',
    items: [
      { label: 'Configurations', href: '/configurations', icon: Layers },
      { label: 'Pipelines', href: '/pipelines', icon: GitBranch },
      { label: 'Sensors', href: '/devices', icon: Cpu },
      { label: 'Auth Profiles', href: '/authentication', icon: ShieldCheck },
    ],
  },
  {
    title: 'Operate',
    items: [
      { label: 'Gateways', href: '/edge-devices', icon: Server },
      { label: 'Deploy', href: '/deploy', icon: UploadCloud },
      { label: 'Models', href: '/models', icon: Brain },
    ],
  },
  {
    title: 'System',
    items: [
      { label: 'Crypto Tools', href: '/tools', icon: Wrench },
      { label: 'Settings', href: '/settings', icon: Settings },
    ],
  },
]

export function Sidebar() {
  const pathname = usePathname()

  return (
    <aside className="flex h-screen w-60 flex-col bg-sidebar text-sidebar-foreground border-r border-sidebar-border fixed left-0 top-0 z-30">
      {/* Logo / Title */}
      <div className="flex items-center gap-3 px-5 py-5 border-b border-sidebar-border">
        <div className="flex h-8 w-8 items-center justify-center rounded-md bg-primary">
          <Radio className="h-4 w-4 text-primary-foreground" />
        </div>
        <div className="flex flex-col">
          <span className="text-sm font-semibold leading-tight text-sidebar-foreground">
            IoT Gateway
          </span>
          <span className="text-[10px] text-sidebar-foreground/50 uppercase tracking-wider">
            Configurator
          </span>
        </div>
      </div>

      {/* Navigation */}
      <nav className="flex-1 overflow-y-auto py-4 px-3">
        {navSections.map((section, si) => (
          <div key={si} className={si > 0 ? 'mt-5' : ''}>
            {section.title && (
              <p className="px-3 mb-1.5 text-[10px] font-semibold uppercase tracking-wider text-sidebar-foreground/40">
                {section.title}
              </p>
            )}
            <ul className="space-y-1">
              {section.items.map((item) => {
                const Icon = item.icon
                const isActive =
                  item.href === '/'
                    ? pathname === '/'
                    : pathname.startsWith(item.href)

                return (
                  <li key={item.href}>
                    <Link
                      href={item.href}
                      className={cn(
                        'flex items-center gap-3 rounded-md px-3 py-2.5 text-sm font-medium transition-colors',
                        isActive
                          ? 'bg-sidebar-accent text-sidebar-accent-foreground'
                          : 'text-sidebar-foreground/70 hover:bg-sidebar-accent/60 hover:text-sidebar-foreground'
                      )}
                    >
                      <Icon
                        className={cn(
                          'h-4 w-4 shrink-0',
                          isActive
                            ? 'text-sidebar-accent-foreground'
                            : 'text-sidebar-foreground/50'
                        )}
                      />
                      {item.label}
                    </Link>
                  </li>
                )
              })}
            </ul>
          </div>
        ))}
      </nav>

      {/* Footer */}
      <div className="border-t border-sidebar-border px-5 py-3">
        <p className="text-[10px] text-sidebar-foreground/30 text-center">
          v0.1.0 &mdash; ESP32 Edge Gateway
        </p>
      </div>
    </aside>
  )
}
