// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Label } from '@/components/ui/label'
import { Input } from '@/components/ui/input'
import { Switch } from '@/components/ui/switch'
import { Alert, AlertTitle, AlertDescription } from '@/components/ui/alert'
import {
  Select,
  SelectContent,
  SelectItem,
  SelectTrigger,
  SelectValue,
} from '@/components/ui/select'
import { listModels } from '@/lib/api'
import type { DeviceEntry, TfliteModel } from '@/lib/types'

interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  devices?: DeviceEntry[]
}

export function TinymlInferenceForm({ config, onChange }: FormProps) {
  const model = (config.model as string) ?? ''
  const inputField = (config.input_field as string) ?? 'samples'
  const outputField = (config.output_field as string) ?? 'anomaly_score'
  const outputLowConf = (config.output_low_confidence as boolean) ?? false
  const minConfidence = (config.min_confidence as number) ?? 0.0

  const [models, setModels] = React.useState<TfliteModel[]>([])
  const [loadingModels, setLoadingModels] = React.useState(true)

  React.useEffect(() => {
    listModels()
      .then(setModels)
      .catch(() => setModels([]))
      .finally(() => setLoadingModels(false))
  }, [])

  function set(key: string, value: unknown) {
    onChange({ ...config, [key]: value })
  }

  return (
    <div className="space-y-5">
      <Alert>
        <AlertTitle>Flash partition model</AlertTitle>
        <AlertDescription>
          The model binary is stored separately on the device&apos;s flash partition.
          Use the <strong>Models</strong> page to upload a{' '}
          <code className="font-mono text-xs">.tflite</code> file and push it to
          the device via MQTT OTA.
        </AlertDescription>
      </Alert>

      <div className="space-y-1.5">
        <Label htmlFor="tinyml-model">
          Model <span className="text-destructive">*</span>
        </Label>
        {loadingModels ? (
          <p className="text-sm text-muted-foreground">Loading models…</p>
        ) : models.filter((m) => m.label).length === 0 ? (
          <p className="text-sm text-muted-foreground">
            No models with a partition label found. Go to the{' '}
            <a href="/models" className="underline text-foreground">Models</a> page to upload one.
          </p>
        ) : (
          <Select value={model} onValueChange={(v) => set('model', v)}>
            <SelectTrigger id="tinyml-model">
              <SelectValue placeholder="Select a model…" />
            </SelectTrigger>
            <SelectContent>
              {models.filter((m) => m.label).map((m) => (
                <SelectItem key={m.id} value={m.label}>
                  <span>{m.filename}</span>
                  <span className="ml-2 text-xs text-muted-foreground font-mono">({m.label})</span>
                </SelectItem>
              ))}
            </SelectContent>
          </Select>
        )}
        <p className="text-xs text-muted-foreground">
          Selects the flash partition label used to locate the model on the device.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="tinyml-input-field">Input field</Label>
        <Input
          id="tinyml-input-field"
          type="text"
          value={inputField}
          placeholder="samples"
          onChange={(e) => set('input_field', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          JSON key in the incoming payload to feed into the model tensor. Accepts a
          scalar number or an array of numbers.
        </p>
      </div>

      <div className="space-y-1.5">
        <Label htmlFor="tinyml-output-field">Output field</Label>
        <Input
          id="tinyml-output-field"
          type="text"
          value={outputField}
          placeholder="anomaly_score"
          onChange={(e) => set('output_field', e.target.value)}
        />
        <p className="text-xs text-muted-foreground">
          JSON key added to the outgoing payload with the model&apos;s scalar output
          (4 decimal places).
        </p>
      </div>

      <div className="flex items-start gap-3">
        <Switch
          id="tinyml-low-conf"
          checked={outputLowConf}
          onCheckedChange={(v) => set('output_low_confidence', v)}
        />
        <div className="space-y-1">
          <Label htmlFor="tinyml-low-conf" className="leading-none">
            Flag low-confidence results
          </Label>
          <p className="text-xs text-muted-foreground">
            Adds <code className="font-mono">low_confidence: true</code> to the
            output when the score is below the threshold below.
          </p>
        </div>
      </div>

      {outputLowConf && (
        <div className="space-y-1.5 pl-9">
          <Label htmlFor="tinyml-min-conf">Confidence threshold</Label>
          <Input
            id="tinyml-min-conf"
            type="number"
            value={minConfidence}
            min={0}
            max={1}
            step={0.01}
            onChange={(e) => set('min_confidence', Number(e.target.value))}
          />
          <p className="text-xs text-muted-foreground">
            Score values below this threshold are flagged as low-confidence (0–1).
          </p>
        </div>
      )}

      <div className="rounded-md border border-border bg-muted/40 px-4 py-3 space-y-1">
        <p className="text-xs text-muted-foreground font-medium">Output keys added to payload</p>
        <code className="text-xs font-mono text-foreground">
          {outputField || 'anomaly_score'}
          {outputLowConf ? ', low_confidence (when below threshold)' : ''}
        </code>
      </div>
    </div>
  )
}
