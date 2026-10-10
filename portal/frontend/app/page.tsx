// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useEffect, useState } from 'react'
import Link from 'next/link'
import {
  Cpu,
  GitBranch,
  UploadCloud,
  FileCode2,
  Server,
  AlertCircle,
  Loader2,
  RefreshCw,
  CheckCircle2,
  Circle,
  Settings,
  Layers,
  ArrowRight,
} from 'lucide-react'
import {
  Card,
  CardContent,
  CardDescription,
  CardHeader,
  CardTitle,
} from '@/components/ui/card'
import { Button } from '@/components/ui/button'
import { getDevices, getPipelines, getEdgeDevices, getSettings, listConfigurations } from '@/lib/api'
import type { DeviceEntry, Pipeline, AppSettings, NamedConfiguration } from '@/lib/types'
import { LimitsBar } from '@/components/LimitsBar'

// ─── Stat card component ────────────────────────────────────────────────────

interface StatCardProps {
  title: string
  value: string | number
  description?: string
  icon: React.ElementType
  iconColor?: string
}

function StatCard({
  title,
  value,
  description,
  icon: Icon,
  iconColor = 'text-primary',
}: StatCardProps) {
  return (
    <Card>
      <CardHeader className="flex flex-row items-center justify-between space-y-0 pb-2">
        <CardTitle className="text-sm font-medium">{title}</CardTitle>
        <Icon className={`h-5 w-5 ${iconColor}`} />
      </CardHeader>
      <CardContent>
        <div className="text-3xl font-bold">{value}</div>
        {description && (
          <p className="text-xs text-muted-foreground mt-1">{description}</p>
        )}
      </CardContent>
    </Card>
  )
}

// ─── Setup checklist ─────────────────────────────────────────────────────────

interface ChecklistStep {
  key: string
  label: string
  description: string
  href: string
  done: boolean
}

function SetupChecklist({ steps }: { steps: ChecklistStep[] }) {
  const allDone = steps.every((s) => s.done)
  if (allDone) return null

  const nextStep = steps.find((s) => !s.done)

  return (
    <Card className="border-primary/30 bg-primary/[0.02]">
      <CardHeader className="pb-3">
        <CardTitle className="text-base">Getting Started</CardTitle>
        <CardDescription>
          Complete these steps to deploy your first configuration.
        </CardDescription>
      </CardHeader>
      <CardContent className="flex flex-col gap-1">
        {steps.map((step, i) => (
          <Link
            key={step.key}
            href={step.href}
            className="flex items-center gap-3 rounded-md px-3 py-2.5 hover:bg-muted/50 transition-colors group"
          >
            {step.done ? (
              <CheckCircle2 className="h-5 w-5 text-green-500 shrink-0" />
            ) : (
              <Circle className="h-5 w-5 text-muted-foreground/40 shrink-0" />
            )}
            <div className="flex-1 min-w-0">
              <p className={`text-sm font-medium ${step.done ? 'text-muted-foreground line-through' : ''}`}>
                {i + 1}. {step.label}
              </p>
              <p className="text-xs text-muted-foreground">{step.description}</p>
            </div>
            {!step.done && (
              <ArrowRight className="h-4 w-4 text-muted-foreground/40 group-hover:text-foreground shrink-0" />
            )}
          </Link>
        ))}
        {nextStep && (
          <div className="pt-3 px-3">
            <Button asChild size="sm">
              <Link href={nextStep.href}>
                <ArrowRight className="h-4 w-4 mr-2" />
                Next: {nextStep.label}
              </Link>
            </Button>
          </div>
        )}
      </CardContent>
    </Card>
  )
}

// ─── Page ───────────────────────────────────────────────────────────────────

export default function DashboardPage() {
  const [devices, setDevices] = useState<DeviceEntry[]>([])
  const [pipelines, setPipelines] = useState<Pipeline[]>([])
  const [edgeDeviceCount, setEdgeDeviceCount] = useState<number>(0)
  const [settings, setSettings] = useState<AppSettings | null>(null)
  const [configurations, setConfigurations] = useState<NamedConfiguration[]>([])
  const [loading, setLoading] = useState(true)
  const [error, setError] = useState<string | null>(null)

  const loadData = async () => {
    setLoading(true)
    setError(null)
    try {
      const [devData, pipeData, edgeDevData, settingsData, configsData] = await Promise.allSettled([
        getDevices(),
        getPipelines(),
        getEdgeDevices(),
        getSettings(),
        listConfigurations(),
      ])

      if (devData.status === 'fulfilled') {
        setDevices(devData.value)
      } else {
        console.warn('Failed to load devices:', devData.reason)
      }

      if (pipeData.status === 'fulfilled') {
        setPipelines(pipeData.value)
      } else {
        console.warn('Failed to load pipelines:', pipeData.reason)
      }

      if (edgeDevData.status === 'fulfilled') {
        setEdgeDeviceCount(edgeDevData.value.length)
      }

      if (settingsData.status === 'fulfilled') {
        setSettings(settingsData.value)
      }

      if (configsData.status === 'fulfilled') {
        setConfigurations(configsData.value as NamedConfiguration[])
      }

      if (
        devData.status === 'rejected' &&
        pipeData.status === 'rejected' &&
        edgeDevData.status === 'rejected'
      ) {
        setError('Unable to connect to the backend API. Is it running?')
      }
    } catch (err) {
      setError(err instanceof Error ? err.message : 'Unknown error')
    } finally {
      setLoading(false)
    }
  }

  useEffect(() => {
    loadData()
  }, [])

  const totalDevices = devices.length
  const totalPipelines = pipelines.length
  const maxStages = pipelines.length > 0
    ? Math.max(0, ...pipelines.map((p) => (p.stages as unknown[])?.length ?? 0))
    : 0

  const hasSettings = !!(settings?.default_mqtt_broker && settings?.ota_broker)
  const hasGateways = edgeDeviceCount > 0
  const hasPipelines = totalPipelines > 0
  const hasConfigurations = configurations.length > 0
  const hasDeployed = configurations.some(
    (c) => c.latest_version != null && c.latest_version > 0
  )

  const checklistSteps: ChecklistStep[] = [
    {
      key: 'settings',
      label: 'Configure Settings',
      description: 'Set MQTT broker and OTA broker URIs',
      href: '/settings',
      done: hasSettings,
    },
    {
      key: 'gateways',
      label: 'Register a Gateway',
      description: 'Add your ESP32 hardware device',
      href: '/edge-devices/new',
      done: hasGateways,
    },
    {
      key: 'pipelines',
      label: 'Create a Pipeline',
      description: 'Design a data processing flow (ingress, filters, egress)',
      href: '/pipelines/new',
      done: hasPipelines,
    },
    {
      key: 'configurations',
      label: 'Create a Configuration',
      description: 'Map sensors to pipelines with auth profiles (sensors can be created inline)',
      href: '/configurations/new',
      done: hasConfigurations,
    },
    {
      key: 'deploy',
      label: 'Deploy',
      description: 'Push configuration to a gateway',
      href: '/deploy',
      done: hasDeployed,
    },
  ]

  return (
    <div className="space-y-6">
      {/* Page header */}
      <div className="flex items-center justify-between">
        <div>
          <h1 className="text-2xl font-bold tracking-tight">Dashboard</h1>
          <p className="text-sm text-muted-foreground mt-0.5">
            IoT Edge Gateway Configuration Overview
          </p>
        </div>
        <Button
          variant="outline"
          size="sm"
          onClick={loadData}
          disabled={loading}
          className="gap-2"
        >
          <RefreshCw className={`h-4 w-4 ${loading ? 'animate-spin' : ''}`} />
          Refresh
        </Button>
      </div>

      {/* Error banner */}
      {error && (
        <div className="flex items-center gap-3 rounded-lg border border-destructive/30 bg-destructive/10 px-4 py-3 text-sm text-destructive">
          <AlertCircle className="h-4 w-4 shrink-0" />
          <span>{error}</span>
        </div>
      )}

      {/* Setup checklist */}
      {!loading && <SetupChecklist steps={checklistSteps} />}

      {/* Firmware limits bar */}
      <LimitsBar
        pipelineCount={totalPipelines}
        deviceCount={totalDevices}
        maxStagesInAnyPipeline={maxStages}
      />

      {/* Stat cards */}
      <div className="grid grid-cols-1 gap-4 sm:grid-cols-3">
        <StatCard
          title="Sensors"
          value={loading ? '—' : totalDevices}
          description="Logical data source identities"
          icon={Cpu}
          iconColor="text-blue-500"
        />
        <StatCard
          title="Pipelines"
          value={loading ? '—' : totalPipelines}
          description="Active data pipelines"
          icon={GitBranch}
          iconColor="text-violet-500"
        />
        <StatCard
          title="Gateways"
          value={loading ? '—' : edgeDeviceCount}
          description="Physical ESP32 / gateway nodes"
          icon={Server}
          iconColor="text-orange-500"
        />
      </div>

      {/* Quick actions */}
      <Card>
        <CardHeader>
          <CardTitle className="text-base">Quick Actions</CardTitle>
          <CardDescription>Jump to common tasks</CardDescription>
        </CardHeader>
        <CardContent className="flex flex-wrap gap-3">
          <Button asChild variant="default">
            <Link href="/pipelines">
              <GitBranch className="mr-2 h-4 w-4" />
              Edit Pipelines
            </Link>
          </Button>
          <Button asChild variant="secondary">
            <Link href="/devices">
              <Cpu className="mr-2 h-4 w-4" />
              Edit Sensors
            </Link>
          </Button>
          <Button asChild variant="secondary">
            <Link href="/edge-devices">
              <Server className="mr-2 h-4 w-4" />
              Gateways
            </Link>
          </Button>
          <Button asChild variant="outline">
            <Link href="/configurations">
              <FileCode2 className="mr-2 h-4 w-4" />
              Configurations
            </Link>
          </Button>
          <Button asChild variant="outline">
            <Link href="/deploy">
              <UploadCloud className="mr-2 h-4 w-4" />
              Deploy Config
            </Link>
          </Button>
        </CardContent>
      </Card>
    </div>
  )
}
