// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React from 'react'
import { Wifi, WifiOff, Loader2 } from 'lucide-react'
import { Button } from '@/components/ui/button'
import { Input } from '@/components/ui/input'
import { Label } from '@/components/ui/label'
import { cn } from '@/lib/utils'
import type { MqttStatus } from '@/lib/types'

interface MqttConnectPanelProps {
  broker: string
  onBrokerChange: (v: string) => void
  mqttStatus: MqttStatus | null
  connecting: boolean
  onConnect: () => void
}

export function MqttConnectPanel({
  broker,
  onBrokerChange,
  mqttStatus,
  connecting,
  onConnect,
}: MqttConnectPanelProps) {
  const isConnected = mqttStatus?.connected === true
  return (
    <div className="flex flex-col gap-2">
      <Label>MQTT Broker URL</Label>
      <div className="flex gap-2">
        <Input
          value={broker}
          onChange={(e) => onBrokerChange(e.target.value)}
          placeholder="mqtt://broker.local:1883"
          disabled={isConnected || connecting}
          className="flex-1"
        />
        <Button
          onClick={onConnect}
          disabled={connecting}
          variant={isConnected ? 'outline' : 'default'}
          className={isConnected ? 'border-green-300 text-green-700 hover:bg-green-50' : ''}
        >
          {connecting ? (
            <Loader2 className="h-4 w-4 mr-2 animate-spin" />
          ) : isConnected ? (
            <WifiOff className="h-4 w-4 mr-2" />
          ) : (
            <Wifi className="h-4 w-4 mr-2" />
          )}
          {isConnected ? 'Disconnect' : 'Connect'}
        </Button>
      </div>
      <div className="flex items-center gap-2">
        <div
          className={cn(
            'h-2 w-2 rounded-full',
            isConnected
              ? 'bg-green-500'
              : mqttStatus?.error
              ? 'bg-destructive'
              : 'bg-muted-foreground/40'
          )}
        />
        <span className="text-xs text-muted-foreground">
          {isConnected
            ? `Connected to ${mqttStatus?.broker_url ?? broker}`
            : mqttStatus?.error
            ? `Error: ${mqttStatus.error}`
            : 'Disconnected'}
        </span>
      </div>
    </div>
  )
}
