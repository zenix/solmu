// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

import React from 'react'
import { cn } from '@/lib/utils'
import { LIMITS } from '@/lib/validators'

interface LimitItemProps {
  label: string
  current: number
  max: number
}

function LimitItem({ label, current, max }: LimitItemProps) {
  const pct = Math.min(100, Math.round((current / max) * 100))
  const isWarning = pct >= 75
  const isCritical = pct >= 90

  return (
    <div className="flex flex-col gap-1 min-w-[120px]">
      <div className="flex items-center justify-between text-xs">
        <span className="font-medium text-foreground/80">{label}</span>
        <span
          className={cn(
            'font-semibold tabular-nums',
            isCritical
              ? 'text-destructive'
              : isWarning
              ? 'text-yellow-600'
              : 'text-muted-foreground'
          )}
        >
          {current}/{max}
        </span>
      </div>
      <div className="h-1.5 w-full rounded-full bg-muted overflow-hidden">
        <div
          className={cn(
            'h-full rounded-full transition-all duration-300',
            isCritical
              ? 'bg-destructive'
              : isWarning
              ? 'bg-yellow-500'
              : 'bg-primary'
          )}
          style={{ width: `${pct}%` }}
        />
      </div>
    </div>
  )
}

interface LimitsBarProps {
  pipelineCount: number
  deviceCount: number
  /** Optional: max stages across all pipelines */
  maxStagesInAnyPipeline?: number
  className?: string
}

export function LimitsBar({
  pipelineCount,
  deviceCount,
  maxStagesInAnyPipeline,
  className,
}: LimitsBarProps) {
  return (
    <div
      className={cn(
        'flex flex-wrap items-center gap-6 rounded-lg border border-border bg-card px-5 py-3',
        className
      )}
    >
      <span className="text-xs font-semibold uppercase tracking-wider text-muted-foreground">
        Firmware Limits
      </span>
      <div className="flex flex-wrap gap-6 flex-1">
        <LimitItem
          label="Pipelines"
          current={pipelineCount}
          max={LIMITS.MAX_PIPELINES}
        />
        <LimitItem
          label="Sensors"
          current={deviceCount}
          max={LIMITS.MAX_DEVICES}
        />
        {maxStagesInAnyPipeline !== undefined && (
          <LimitItem
            label="Max Stages"
            current={maxStagesInAnyPipeline}
            max={LIMITS.MAX_STAGES_PER_PIPELINE}
          />
        )}
      </div>
    </div>
  )
}
