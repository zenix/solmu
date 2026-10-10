// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useRef, useState } from 'react'
import { useRouter } from 'next/navigation'
import { Brain, Upload, Loader2 } from 'lucide-react'
import { Button } from '@/components/ui/button'
import { Input } from '@/components/ui/input'
import { Label } from '@/components/ui/label'
import { Alert, AlertDescription } from '@/components/ui/alert'
import { toast } from '@/components/ui/toast'
import { uploadModel } from '@/lib/api'

export default function NewModelPage() {
  const router = useRouter()
  const fileRef = useRef<HTMLInputElement>(null)
  const [file, setFile] = useState<File | null>(null)
  const [customName, setCustomName] = useState('')
  const [partitionLabel, setPartitionLabel] = useState('tflite_model')
  const [uploading, setUploading] = useState(false)
  const [error, setError] = useState<string | null>(null)

  function handleFileChange(e: React.ChangeEvent<HTMLInputElement>) {
    const f = e.target.files?.[0] ?? null
    setFile(f)
    setError(null)
    if (f && !customName) setCustomName(f.name)
  }

  async function handleSubmit(e: React.FormEvent) {
    e.preventDefault()
    if (!file) { setError('Please select a .tflite file.'); return }
    if (!partitionLabel.trim()) { setError('Partition label is required.'); return }

    setUploading(true)
    setError(null)
    try {
      const model = await uploadModel(file, partitionLabel.trim(), customName || file.name)
      toast({ title: `Model "${model.filename}" uploaded successfully` })
      router.push(`/models/${model.id}`)
    } catch (err: unknown) {
      const msg = err instanceof Error ? err.message : 'Upload failed'
      setError(msg)
      toast({ title: 'Upload failed', description: msg, variant: 'destructive' })
    } finally {
      setUploading(false)
    }
  }

  return (
    <div className="flex flex-col gap-6 max-w-lg">
      <div>
        <h1 className="text-2xl font-bold tracking-tight">Upload Model</h1>
        <p className="text-sm text-muted-foreground mt-0.5">
          Upload a <code className="font-mono text-xs">.tflite</code> binary to store in
          the config-ui. You can then push it to a device from the model detail page.
        </p>
      </div>

      <form onSubmit={handleSubmit} className="flex flex-col gap-5">
        {/* File picker */}
        <div className="space-y-1.5">
          <Label htmlFor="model-file">
            Model file <span className="text-destructive">*</span>
          </Label>
          <div
            className="flex flex-col items-center justify-center gap-3 rounded-lg border-2 border-dashed border-border p-8 text-center cursor-pointer hover:border-primary/50 transition-colors"
            onClick={() => fileRef.current?.click()}
          >
            {file ? (
              <>
                <Brain className="h-8 w-8 text-primary" />
                <p className="text-sm font-medium">{file.name}</p>
                <p className="text-xs text-muted-foreground">
                  {(file.size / 1024).toFixed(1)} KB — click to change
                </p>
              </>
            ) : (
              <>
                <Upload className="h-8 w-8 text-muted-foreground/50" />
                <p className="text-sm text-muted-foreground">
                  Click to select a <code className="font-mono text-xs">.tflite</code> file
                </p>
              </>
            )}
          </div>
          <input
            ref={fileRef}
            id="model-file"
            type="file"
            accept=".tflite,application/octet-stream"
            className="sr-only"
            onChange={handleFileChange}
          />
        </div>

        {/* Partition label */}
        <div className="space-y-1.5">
          <Label htmlFor="model-label">
            Partition label <span className="text-destructive">*</span>
          </Label>
          <Input
            id="model-label"
            type="text"
            value={partitionLabel}
            placeholder="tflite_model"
            onChange={(e) => setPartitionLabel(e.target.value)}
          />
          <p className="text-xs text-muted-foreground">
            Must match the partition label in the device&apos;s{' '}
            <code className="font-mono">partitions.csv</code> (e.g.{' '}
            <code className="font-mono">tflite_model</code>).
          </p>
        </div>

        {/* Optional display name */}
        <div className="space-y-1.5">
          <Label htmlFor="model-name">Display name</Label>
          <Input
            id="model-name"
            type="text"
            value={customName}
            placeholder="my_model.tflite"
            onChange={(e) => setCustomName(e.target.value)}
          />
          <p className="text-xs text-muted-foreground">
            Human-readable name shown in the Models list. Defaults to the filename.
          </p>
        </div>

        {error && (
          <Alert variant="destructive">
            <AlertDescription>{error}</AlertDescription>
          </Alert>
        )}

        <div className="flex gap-3">
          <Button type="submit" disabled={!file || uploading}>
            {uploading ? (
              <>
                <Loader2 className="h-4 w-4 mr-2 animate-spin" />
                Uploading…
              </>
            ) : (
              <>
                <Upload className="h-4 w-4 mr-2" />
                Upload
              </>
            )}
          </Button>
          <Button
            type="button"
            variant="outline"
            onClick={() => router.push('/models')}
            disabled={uploading}
          >
            Cancel
          </Button>
        </div>
      </form>
    </div>
  )
}
