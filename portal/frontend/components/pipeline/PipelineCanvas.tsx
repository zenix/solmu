// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useState, useCallback } from 'react'
import {
  DndContext,
  closestCenter,
  PointerSensor,
  useSensor,
  useSensors,
  type DragEndEvent,
} from '@dnd-kit/core'
import {
  SortableContext,
  horizontalListSortingStrategy,
  useSortable,
  arrayMove,
} from '@dnd-kit/sortable'
import { CSS } from '@dnd-kit/utilities'
import { Plus, X, GripVertical, AlertTriangle } from 'lucide-react'
import { Button } from '@/components/ui/button'
import { Input } from '@/components/ui/input'
import { Label } from '@/components/ui/label'
import {
  Select,
  SelectContent,
  SelectItem,
  SelectTrigger,
  SelectValue,
} from '@/components/ui/select'
import { AddStageMenu } from '@/components/pipeline/AddStageMenu'
import {
  getIngressForm,
  getFilterForm,
  getTransformForm,
  getEgressForm,
} from '@/components/forms'
import { cn } from '@/lib/utils'
import {
  ingressLabels,
  egressLabels,
  filterLabels,
  transformLabels,
  ingressDefaults,
  egressDefaults,
  filterDefaults,
  transformDefaults,
} from '@/lib/config-defaults'
import { LIMITS } from '@/lib/validators'
import type {
  Pipeline,
  IngressType,
  EgressType,
  StageConfig,
  StageType,
  FilterName,
  TransformName,
  IngressConfig,
  EgressConfig,
} from '@/lib/types'

// ─── Constants ───────────────────────────────────────────────────────────────

const ATECC_EGRESS_TYPES: EgressType[] = ['aws_iot', 'azure_iot', 'gcp_wif']
const ATECC_STAGE_NAMES = ['sign_payload']

// Legacy type aliases — merged modules that share the same implementation
const INGRESS_ALIAS: Record<string, IngressType> = { https_pull: 'http_pull' }
const EGRESS_ALIAS: Record<string, EgressType> = { https_post: 'http_send' }

// ─── Type badges ─────────────────────────────────────────────────────────────

const typeBadgeClass: Record<string, string> = {
  filter: 'bg-blue-100 text-blue-700 border-blue-200',
  transform: 'bg-purple-100 text-purple-700 border-purple-200',
  ingress: 'bg-green-100 text-green-700 border-green-200',
  egress: 'bg-orange-100 text-orange-700 border-orange-200',
}

// ─── Generic config field editor (fallback for unknown types) ─────────────────

interface ConfigEditorProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
}

function ConfigEditor({ config, onChange }: ConfigEditorProps) {
  return (
    <div className="flex flex-col gap-3">
      {Object.entries(config).map(([key, value]) => (
        <div key={key} className="flex flex-col gap-1">
          <Label className="text-xs font-mono">{key}</Label>
          {typeof value === 'boolean' ? (
            <Select
              value={String(value)}
              onValueChange={(v) => onChange({ ...config, [key]: v === 'true' })}
            >
              <SelectTrigger className="h-8 text-sm">
                <SelectValue />
              </SelectTrigger>
              <SelectContent>
                <SelectItem value="true">true</SelectItem>
                <SelectItem value="false">false</SelectItem>
              </SelectContent>
            </Select>
          ) : Array.isArray(value) ? (
            <Input
              value={(value as unknown[]).join(', ')}
              onChange={(e) =>
                onChange({
                  ...config,
                  [key]: e.target.value
                    .split(',')
                    .map((s) => s.trim())
                    .filter(Boolean),
                })
              }
              placeholder="comma-separated values"
              className="h-8 text-sm font-mono"
            />
          ) : value === null ? (
            <Input
              value=""
              onChange={(e) => onChange({ ...config, [key]: e.target.value || null })}
              placeholder="null"
              className="h-8 text-sm font-mono"
            />
          ) : (
            <Input
              value={String(value ?? '')}
              onChange={(e) => {
                const raw = e.target.value
                const num = Number(raw)
                const parsed = raw !== '' && !isNaN(num) ? num : raw
                onChange({ ...config, [key]: parsed })
              }}
              className="h-8 text-sm font-mono"
            />
          )}
        </div>
      ))}
    </div>
  )
}

// ─── Typed config form renderer ───────────────────────────────────────────────
// Renders the appropriate typed form for the block type/name, falling back to
// the generic ConfigEditor when no dedicated form is registered.

interface TypedConfigFormProps extends ConfigEditorProps {
  FormComponent: React.ComponentType<ConfigEditorProps & { ingressType?: IngressType }> | null
  ingressType?: IngressType
}

function TypedConfigForm({ FormComponent, config, onChange, ingressType }: TypedConfigFormProps) {
  if (FormComponent) {
    return <FormComponent config={config} onChange={onChange} ingressType={ingressType} />
  }
  return <ConfigEditor config={config} onChange={onChange} />
}

// ─── Side panel content ───────────────────────────────────────────────────────

type ActiveBlock =
  | { kind: 'ingress' }
  | { kind: 'stage'; index: number }
  | { kind: 'egress'; index: number }

// ─── Block card components ────────────────────────────────────────────────────

interface IngressBlockProps {
  ingress?: IngressConfig
  isActive: boolean
  onClick: () => void
  onRemove: () => void
  onSetType: (type: IngressType) => void
}

function IngressBlock({ ingress, isActive, onClick, onRemove, onSetType }: IngressBlockProps) {
  return (
    <div
      className={cn(
        'relative flex flex-col gap-2 rounded-lg border-2 p-3 cursor-pointer transition-all min-w-[140px] max-w-[160px]',
        isActive
          ? 'border-green-500 shadow-md shadow-green-100'
          : 'border-green-200 hover:border-green-400 hover:shadow-sm'
      )}
      onClick={onClick}
    >
      <div className="flex items-center justify-between">
        <span
          className={cn(
            'text-[10px] font-bold uppercase tracking-wider rounded px-1.5 py-0.5 border',
            typeBadgeClass.ingress
          )}
        >
          Ingress
        </span>
        {ingress && (
          <button
            className="text-muted-foreground hover:text-destructive transition-colors ml-1"
            onClick={(e) => {
              e.stopPropagation()
              onRemove()
            }}
            title="Remove ingress"
          >
            <X className="h-3.5 w-3.5" />
          </button>
        )}
      </div>
      {ingress ? (
        <p className="text-xs font-semibold leading-tight">
          {ingressLabels[ingress.type] ?? ingress.type}
        </p>
      ) : (
        <button
          className="text-xs text-muted-foreground hover:text-green-600 transition-colors text-left"
          onClick={(e) => {
            e.stopPropagation()
            onSetType('mqtt_sub')
          }}
        >
          + Set ingress
        </button>
      )}
    </div>
  )
}

interface SortableStageBlockProps {
  stage: StageConfig
  index: number
  isActive: boolean
  onClick: () => void
  onRemove: () => void
}

function SortableStageBlock({
  stage,
  index,
  isActive,
  onClick,
  onRemove,
}: SortableStageBlockProps) {
  const {
    attributes,
    listeners,
    setNodeRef,
    transform,
    transition,
    isDragging,
  } = useSortable({ id: `stage-${index}` })

  const style = {
    transform: CSS.Transform.toString(transform),
    transition,
    opacity: isDragging ? 0.5 : 1,
  }

  const badgeType = stage.type === 'filter' ? 'filter' : 'transform'
  const label =
    stage.type === 'filter'
      ? (filterLabels[stage.name] ?? stage.name)
      : (transformLabels[stage.name] ?? stage.name)

  const isATECC = ATECC_STAGE_NAMES.includes(stage.name)

  return (
    <div
      ref={setNodeRef}
      style={style}
      className={cn(
        'relative flex flex-col gap-2 rounded-lg border-2 p-3 cursor-pointer transition-all min-w-[130px] max-w-[150px]',
        stage.type === 'filter'
          ? isActive
            ? 'border-blue-500 shadow-md shadow-blue-100'
            : 'border-blue-200 hover:border-blue-400'
          : isActive
          ? 'border-purple-500 shadow-md shadow-purple-100'
          : 'border-purple-200 hover:border-purple-400'
      )}
      onClick={onClick}
    >
      <div className="flex items-center justify-between gap-1">
        <span
          className={cn(
            'text-[10px] font-bold uppercase tracking-wider rounded px-1.5 py-0.5 border',
            typeBadgeClass[badgeType]
          )}
        >
          {stage.type === 'filter' ? 'Filter' : 'Transform'}
        </span>
        <div className="flex items-center gap-0.5">
          {isATECC && (
            <span title="Requires ATECC608C secure element">
              <AlertTriangle className="h-3 w-3 text-amber-500" />
            </span>
          )}
          <button
            className="text-muted-foreground hover:text-destructive transition-colors"
            onClick={(e) => {
              e.stopPropagation()
              onRemove()
            }}
            title="Remove stage"
          >
            <X className="h-3.5 w-3.5" />
          </button>
        </div>
      </div>
      <p className="text-xs font-semibold leading-tight">{label}</p>
      <div
        {...attributes}
        {...listeners}
        className="absolute top-1/2 -right-1 -translate-y-1/2 cursor-grab active:cursor-grabbing text-muted-foreground/40 hover:text-muted-foreground"
        onClick={(e) => e.stopPropagation()}
      >
        <GripVertical className="h-4 w-4" />
      </div>
    </div>
  )
}

interface EgressBlockProps {
  egress: EgressConfig
  index: number
  isActive: boolean
  onClick: () => void
  onRemove: () => void
}

function EgressBlock({ egress, index, isActive, onClick, onRemove }: EgressBlockProps) {
  const isATECC = ATECC_EGRESS_TYPES.includes(egress.type)

  return (
    <div
      className={cn(
        'relative flex flex-col gap-2 rounded-lg border-2 p-3 cursor-pointer transition-all min-w-[130px] max-w-[150px]',
        isActive
          ? 'border-orange-500 shadow-md shadow-orange-100'
          : 'border-orange-200 hover:border-orange-400'
      )}
      onClick={onClick}
    >
      <div className="flex items-center justify-between">
        <span
          className={cn(
            'text-[10px] font-bold uppercase tracking-wider rounded px-1.5 py-0.5 border',
            typeBadgeClass.egress
          )}
        >
          Egress
        </span>
        <div className="flex items-center gap-0.5">
          {isATECC && (
            <span title="Requires ATECC608C secure element">
              <AlertTriangle className="h-3 w-3 text-amber-500" />
            </span>
          )}
          <button
            className="text-muted-foreground hover:text-destructive transition-colors"
            onClick={(e) => {
              e.stopPropagation()
              onRemove()
            }}
            title="Remove egress"
          >
            <X className="h-3.5 w-3.5" />
          </button>
        </div>
      </div>
      <p className="text-xs font-semibold leading-tight">
        {egressLabels[egress.type] ?? egress.type}
      </p>
      <p className="text-[10px] text-muted-foreground">Egress {index + 1}</p>
    </div>
  )
}

// ─── Side Panel ───────────────────────────────────────────────────────────────

interface SidePanelProps {
  pipeline: Pipeline
  active: ActiveBlock | null
  onChange: (pipeline: Pipeline) => void
}

function SidePanel({ pipeline, active, onChange }: SidePanelProps) {
  if (!active) {
    return (
      <div className="flex items-center justify-center h-full text-sm text-muted-foreground">
        Click a block to configure it.
      </div>
    )
  }

  // ── Ingress panel ──
  if (active.kind === 'ingress') {
    const rawIngress = pipeline.ingress ?? { type: 'mqtt_sub', config: { ...ingressDefaults.mqtt_sub } }
    const ingress = INGRESS_ALIAS[rawIngress.type]
      ? { ...rawIngress, type: INGRESS_ALIAS[rawIngress.type]! }
      : rawIngress
    const ingressTypes = Object.keys(ingressDefaults) as IngressType[]
    const IngressForm = getIngressForm(ingress.type)

    return (
      <div className="flex flex-col gap-4 p-4 overflow-y-auto">
        <h3 className="text-sm font-semibold">Ingress Configuration</h3>
        <div className="flex flex-col gap-1.5">
          <Label className="text-xs">Type</Label>
          <Select
            value={ingress.type}
            onValueChange={(v) => {
              const type = v as IngressType
              onChange({
                ...pipeline,
                ingress: { type, config: { ...(ingressDefaults[type] ?? {}) } },
              })
            }}
          >
            <SelectTrigger className="h-8 text-sm">
              <SelectValue />
            </SelectTrigger>
            <SelectContent>
              {ingressTypes.map((t) => (
                <SelectItem key={t} value={t}>
                  {ingressLabels[t] ?? t}
                </SelectItem>
              ))}
            </SelectContent>
          </Select>
        </div>
        <TypedConfigForm
          FormComponent={IngressForm}
          config={ingress.config}
          ingressType={ingress.type}
          onChange={(cfg) =>
            onChange({ ...pipeline, ingress: { ...ingress, config: cfg } })
          }
        />
      </div>
    )
  }

  // ── Stage panel ──
  if (active.kind === 'stage') {
    const stages = pipeline.stages ?? []
    const stage = stages[active.index]
    if (!stage) return null

    const stageLabel =
      stage.type === 'filter'
        ? (filterLabels[stage.name] ?? stage.name)
        : (transformLabels[stage.name] ?? stage.name)

    const StageForm =
      stage.type === 'filter'
        ? getFilterForm(stage.name)
        : getTransformForm(stage.name)

    return (
      <div className="flex flex-col gap-4 p-4 overflow-y-auto">
        <div>
          <h3 className="text-sm font-semibold">{stageLabel}</h3>
          <p className="text-xs text-muted-foreground capitalize">{stage.type}</p>
        </div>
        {ATECC_STAGE_NAMES.includes(stage.name) && (
          <div className="flex items-start gap-2 rounded-md bg-amber-50 border border-amber-200 px-3 py-2 text-xs text-amber-800">
            <AlertTriangle className="h-3.5 w-3.5 mt-0.5 shrink-0" />
            Requires ATECC608C secure element on device.
          </div>
        )}
        <TypedConfigForm
          FormComponent={StageForm}
          config={stage.config}
          onChange={(cfg) => {
            const next = [...stages]
            next[active.index] = { ...stage, config: cfg }
            onChange({ ...pipeline, stages: next })
          }}
        />
      </div>
    )
  }

  // ── Egress panel ──
  if (active.kind === 'egress') {
    const egressList = pipeline.egress ?? []
    const rawEgress = egressList[active.index]
    if (!rawEgress) return null
    const egress = EGRESS_ALIAS[rawEgress.type]
      ? { ...rawEgress, type: EGRESS_ALIAS[rawEgress.type]! }
      : rawEgress

    const egressTypes = Object.keys(egressDefaults) as EgressType[]
    const EgressForm = getEgressForm(egress.type)

    return (
      <div className="flex flex-col gap-4 p-4 overflow-y-auto">
        <h3 className="text-sm font-semibold">Egress {active.index + 1} Configuration</h3>
        <div className="flex flex-col gap-1.5">
          <Label className="text-xs">Type</Label>
          <Select
            value={egress.type}
            onValueChange={(v) => {
              const type = v as EgressType
              const next = [...egressList]
              next[active.index] = { type, config: { ...(egressDefaults[type] ?? {}) } }
              onChange({ ...pipeline, egress: next })
            }}
          >
            <SelectTrigger className="h-8 text-sm">
              <SelectValue />
            </SelectTrigger>
            <SelectContent>
              {egressTypes.map((t) => (
                <SelectItem key={t} value={t}>
                  {egressLabels[t] ?? t}
                </SelectItem>
              ))}
            </SelectContent>
          </Select>
        </div>
        {ATECC_EGRESS_TYPES.includes(egress.type) && (
          <div className="flex items-start gap-2 rounded-md bg-amber-50 border border-amber-200 px-3 py-2 text-xs text-amber-800">
            <AlertTriangle className="h-3.5 w-3.5 mt-0.5 shrink-0" />
            This egress type requires the ATECC608C secure element.
          </div>
        )}
        <TypedConfigForm
          FormComponent={EgressForm}
          config={egress.config}
          onChange={(cfg) => {
            const next = [...egressList]
            next[active.index] = { ...egress, config: cfg }
            onChange({ ...pipeline, egress: next })
          }}
        />
      </div>
    )
  }

  return null
}

// ─── Main PipelineCanvas ──────────────────────────────────────────────────────

interface PipelineCanvasProps {
  pipeline: Pipeline
  onChange: (pipeline: Pipeline) => void
}

export function PipelineCanvas({ pipeline, onChange }: PipelineCanvasProps) {
  const [activeBlock, setActiveBlock] = useState<ActiveBlock | null>(null)
  const [showAddStage, setShowAddStage] = useState(false)
  const [addStageAt, setAddStageAt] = useState<number>(0)

  const stages = pipeline.stages ?? []
  const egressList = pipeline.egress ?? []

  const sensors = useSensors(useSensor(PointerSensor, { activationConstraint: { distance: 5 } }))

  const handleDragEnd = useCallback(
    (event: DragEndEvent) => {
      const { active, over } = event
      if (!over || active.id === over.id) return

      const oldIndex = stages.findIndex((_, i) => `stage-${i}` === active.id)
      const newIndex = stages.findIndex((_, i) => `stage-${i}` === over.id)
      if (oldIndex === -1 || newIndex === -1) return

      const next = arrayMove(stages, oldIndex, newIndex)
      onChange({ ...pipeline, stages: next })

      // Update active block index
      if (activeBlock?.kind === 'stage') {
        setActiveBlock({ kind: 'stage', index: newIndex })
      }
    },
    [stages, pipeline, onChange, activeBlock]
  )

  function addStage(type: StageType, name: FilterName | TransformName) {
    const defaults =
      type === 'filter'
        ? (filterDefaults[name] ?? {})
        : (transformDefaults[name] ?? {})
    const newStage: StageConfig = { type, name, config: { ...defaults } }
    const next = [...stages]
    next.splice(addStageAt, 0, newStage)
    onChange({ ...pipeline, stages: next })
    setActiveBlock({ kind: 'stage', index: addStageAt })
  }

  function removeStage(index: number) {
    const next = stages.filter((_, i) => i !== index)
    onChange({ ...pipeline, stages: next })
    if (activeBlock?.kind === 'stage' && activeBlock.index === index) {
      setActiveBlock(null)
    }
  }

  function addEgress() {
    if (egressList.length >= LIMITS.MAX_EGRESS_PER_PIPELINE) return
    const type: EgressType = 'mqtt_pub'
    const newEgress: EgressConfig = { type, config: { ...egressDefaults[type] } }
    onChange({ ...pipeline, egress: [...egressList, newEgress] })
    setActiveBlock({ kind: 'egress', index: egressList.length })
  }

  function removeEgress(index: number) {
    const next = egressList.filter((_, i) => i !== index)
    onChange({ ...pipeline, egress: next })
    if (activeBlock?.kind === 'egress' && activeBlock.index === index) {
      setActiveBlock(null)
    }
  }

  function setIngressType(type: IngressType) {
    onChange({
      ...pipeline,
      ingress: { type, config: { ...(ingressDefaults[type] ?? {}) } },
    })
    setActiveBlock({ kind: 'ingress' })
  }

  function removeIngress() {
    const { ingress: _, ...rest } = pipeline
    onChange(rest as Pipeline)
    if (activeBlock?.kind === 'ingress') setActiveBlock(null)
  }

  const stageIds = stages.map((_, i) => `stage-${i}`)

  const isEmpty = !pipeline.ingress && stages.length === 0 && egressList.length === 0

  return (
    <div className="flex flex-col gap-0 h-full">
      {/* Flow header */}
      <div className="flex items-center gap-2 px-4 py-2 border-b border-border bg-muted/10">
        <span className="text-xs font-semibold uppercase tracking-wider text-muted-foreground">
          Data Flow:
        </span>
        <span className="text-xs text-muted-foreground">
          <span className="text-green-600 font-medium">Ingress</span>
          {' → '}
          <span className="text-blue-600 font-medium">Filters</span>
          {' / '}
          <span className="text-purple-600 font-medium">Transforms</span>
          {' → '}
          <span className="text-orange-600 font-medium">Egress</span>
        </span>
      </div>

      {/* Canvas area */}
      <div className="flex-1 overflow-x-auto overflow-y-hidden">
        {/* Empty state */}
        {isEmpty && (
          <div className="flex items-center justify-center gap-3 py-10 px-4 text-muted-foreground">
            <button
              className="flex flex-col items-center gap-2 rounded-lg border-2 border-dashed border-green-300 px-6 py-4 hover:border-green-500 hover:text-green-600 transition-colors"
              onClick={() => setIngressType('mqtt_sub')}
            >
              <Plus className="h-5 w-5" />
              <span className="text-xs font-medium">Set Ingress</span>
            </button>
            <span className="text-muted-foreground/30 text-lg">→</span>
            <button
              className="flex flex-col items-center gap-2 rounded-lg border-2 border-dashed border-blue-300 px-6 py-4 hover:border-blue-500 hover:text-blue-600 transition-colors"
              onClick={() => {
                setAddStageAt(0)
                setShowAddStage(true)
              }}
            >
              <Plus className="h-5 w-5" />
              <span className="text-xs font-medium">Add Stage</span>
            </button>
            <span className="text-muted-foreground/30 text-lg">→</span>
            <button
              className="flex flex-col items-center gap-2 rounded-lg border-2 border-dashed border-orange-300 px-6 py-4 hover:border-orange-500 hover:text-orange-600 transition-colors"
              onClick={addEgress}
            >
              <Plus className="h-5 w-5" />
              <span className="text-xs font-medium">Add Egress</span>
            </button>
          </div>
        )}

        <div className={cn('flex items-start gap-0 min-h-[200px] p-4 min-w-max', isEmpty && 'hidden')}>
          {/* Ingress */}
          <div className="flex items-center gap-2">
            <IngressBlock
              ingress={pipeline.ingress}
              isActive={activeBlock?.kind === 'ingress'}
              onClick={() => setActiveBlock({ kind: 'ingress' })}
              onRemove={removeIngress}
              onSetType={setIngressType}
            />
            {/* Arrow */}
            <div className="flex items-center text-muted-foreground/40 shrink-0">
              <div className="h-px w-4 bg-current" />
              <div className="w-0 h-0 border-y-4 border-y-transparent border-l-4 border-l-current" />
            </div>
          </div>

          {/* Stages (sortable) */}
          <DndContext sensors={sensors} collisionDetection={closestCenter} onDragEnd={handleDragEnd}>
            <SortableContext items={stageIds} strategy={horizontalListSortingStrategy}>
              <div className="flex items-center gap-0">
                {/* Add stage button before first stage */}
                <button
                  className="mx-1 flex items-center justify-center h-7 w-7 rounded-full border-2 border-dashed border-muted-foreground/30 text-muted-foreground/50 hover:border-primary hover:text-primary transition-colors"
                  onClick={() => {
                    setAddStageAt(0)
                    setShowAddStage(true)
                  }}
                  title="Add stage"
                >
                  <Plus className="h-3 w-3" />
                </button>

                {stages.map((stage, i) => (
                  <div key={`stage-${i}`} className="flex items-center gap-0">
                    <SortableStageBlock
                      stage={stage}
                      index={i}
                      isActive={activeBlock?.kind === 'stage' && activeBlock.index === i}
                      onClick={() => setActiveBlock({ kind: 'stage', index: i })}
                      onRemove={() => removeStage(i)}
                    />
                    {/* Arrow + add button after each stage */}
                    <div className="flex items-center text-muted-foreground/40 shrink-0 mx-1">
                      <div className="h-px w-2 bg-current" />
                      <button
                        className="flex items-center justify-center h-6 w-6 rounded-full border-2 border-dashed border-muted-foreground/30 text-muted-foreground/50 hover:border-primary hover:text-primary transition-colors bg-background"
                        onClick={() => {
                          setAddStageAt(i + 1)
                          setShowAddStage(true)
                        }}
                        title="Add stage"
                      >
                        <Plus className="h-3 w-3" />
                      </button>
                      <div className="h-px w-2 bg-current" />
                      <div className="w-0 h-0 border-y-4 border-y-transparent border-l-4 border-l-current" />
                    </div>
                  </div>
                ))}
              </div>
            </SortableContext>
          </DndContext>

          {/* Egress stack */}
          <div className="flex flex-col gap-2 ml-1">
            {egressList.map((eg, i) => (
              <EgressBlock
                key={i}
                egress={eg}
                index={i}
                isActive={activeBlock?.kind === 'egress' && activeBlock.index === i}
                onClick={() => setActiveBlock({ kind: 'egress', index: i })}
                onRemove={() => removeEgress(i)}
              />
            ))}
            {egressList.length < LIMITS.MAX_EGRESS_PER_PIPELINE && (
              <Button
                variant="outline"
                size="sm"
                className="border-dashed text-muted-foreground hover:text-foreground min-w-[130px]"
                onClick={addEgress}
              >
                <Plus className="h-3.5 w-3.5 mr-1" />
                Add Egress
              </Button>
            )}
            {egressList.length >= LIMITS.MAX_EGRESS_PER_PIPELINE && (
              <p className="text-xs text-muted-foreground">
                Max {LIMITS.MAX_EGRESS_PER_PIPELINE} egress
              </p>
            )}
          </div>
        </div>

        {/* Stage limit warning */}
        {stages.length >= LIMITS.MAX_STAGES_PER_PIPELINE && (
          <div className="mx-4 mb-2 flex items-center gap-2 rounded-md bg-amber-50 border border-amber-200 px-3 py-2 text-xs text-amber-800">
            <AlertTriangle className="h-3.5 w-3.5 shrink-0" />
            Maximum {LIMITS.MAX_STAGES_PER_PIPELINE} stages reached.
          </div>
        )}
      </div>

      {/* Side panel */}
      {activeBlock && (
        <div className="border-t border-border bg-muted/20 h-72 overflow-hidden flex flex-col">
          <div className="flex items-center justify-between px-4 py-2 border-b border-border bg-muted/30">
            <span className="text-xs font-semibold uppercase tracking-wider text-muted-foreground">
              {activeBlock.kind === 'ingress'
                ? 'Ingress'
                : activeBlock.kind === 'stage'
                ? `Stage ${activeBlock.index + 1}`
                : `Egress ${activeBlock.index + 1}`}
            </span>
            <button
              className="text-muted-foreground hover:text-foreground"
              onClick={() => setActiveBlock(null)}
            >
              <X className="h-4 w-4" />
            </button>
          </div>
          <div className="flex-1 overflow-y-auto">
            <SidePanel pipeline={pipeline} active={activeBlock} onChange={onChange} />
          </div>
        </div>
      )}

      {/* Add stage modal */}
      {showAddStage && (
        <AddStageMenu
          onSelect={(type, name) => addStage(type, name)}
          onClose={() => setShowAddStage(false)}
        />
      )}
    </div>
  )
}
