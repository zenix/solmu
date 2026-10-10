// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import React, { useState, useRef, useCallback } from 'react'
import { Wrench, Copy, Check, Trash2, FileUp, Eye, EyeOff } from 'lucide-react'
import { Card, CardContent, CardDescription, CardHeader, CardTitle } from '@/components/ui/card'
import { Button } from '@/components/ui/button'
import { Input } from '@/components/ui/input'
import { Label } from '@/components/ui/label'
import { Textarea } from '@/components/ui/textarea'
import { Tabs, TabsContent, TabsList, TabsTrigger } from '@/components/ui/tabs'
import {
  computeConfigOtaHmac,
  computeModelOtaHmac,
  computeWifiProvHmac,
  computeGenericHmac,
  computeSha256,
  compactJson,
  isValidHex,
  hexToBytes,
  readFileAsUint8Array,
} from '@/lib/crypto-tools'

// ---------------------------------------------------------------------------
// Shared small components
// ---------------------------------------------------------------------------

function ResultField({ label, value }: { label: string; value: string }) {
  const [copied, setCopied] = useState(false)

  const copy = useCallback(() => {
    if (!value) return
    navigator.clipboard.writeText(value)
    setCopied(true)
    setTimeout(() => setCopied(false), 1500)
  }, [value])

  return (
    <div className="space-y-1.5">
      <Label className="text-muted-foreground text-xs">{label}</Label>
      <div className="flex gap-2">
        <Input
          readOnly
          value={value}
          placeholder="Result will appear here"
          className="font-mono text-xs"
        />
        <Button
          type="button"
          variant="outline"
          size="icon"
          onClick={copy}
          disabled={!value}
          title="Copy"
        >
          {copied ? <Check className="h-4 w-4" /> : <Copy className="h-4 w-4" />}
        </Button>
      </div>
    </div>
  )
}

function HexKeyInput({
  value,
  onChange,
  label = 'HMAC Key (hex)',
  placeholder = 'Enter hex-encoded key...',
}: {
  value: string
  onChange: (v: string) => void
  label?: string
  placeholder?: string
}) {
  const id = React.useId()
  const [show, setShow] = useState(false)
  const valid = value.length === 0 || isValidHex(value)
  return (
    <div className="space-y-1.5">
      <Label htmlFor={id}>{label}</Label>
      <div className="flex gap-2">
        <Input
          id={id}
          type={show ? 'text' : 'password'}
          value={value}
          onChange={(e) => onChange(e.target.value)}
          placeholder={placeholder}
          className={`font-mono text-xs ${!valid ? 'border-destructive' : ''}`}
          autoComplete="off"
        />
        <Button
          type="button"
          variant="ghost"
          size="icon"
          onClick={() => setShow(!show)}
          title={show ? 'Hide' : 'Show'}
        >
          {show ? <EyeOff className="h-4 w-4" /> : <Eye className="h-4 w-4" />}
        </Button>
      </div>
      {!valid && (
        <p className="text-xs text-destructive">
          Must be valid hex (even number of 0-9, a-f characters)
        </p>
      )}
    </div>
  )
}

function ErrorBanner({ message }: { message: string }) {
  if (!message) return null
  return (
    <div className="rounded-md border border-destructive/50 bg-destructive/10 px-3 py-2 text-sm text-destructive">
      {message}
    </div>
  )
}

// ---------------------------------------------------------------------------
// Tab 1: Config OTA HMAC
// ---------------------------------------------------------------------------

function ConfigOtaTab() {
  const [key, setKey] = useState('')
  const [json, setJson] = useState('')
  const [result, setResult] = useState('')
  const [error, setError] = useState('')

  const calculate = async () => {
    setError('')
    setResult('')
    try {
      const hmac = await computeConfigOtaHmac(key, json)
      setResult(hmac)
    } catch (e: unknown) {
      setError(e instanceof Error ? e.message : 'Calculation failed')
    }
  }

  const compact = () => {
    try {
      setJson(compactJson(json))
      setError('')
    } catch {
      setError('Invalid JSON — cannot compact')
    }
  }

  const clear = () => {
    setKey('')
    setJson('')
    setResult('')
    setError('')
  }

  return (
    <Card>
      <CardHeader>
        <CardTitle className="text-lg">Config OTA HMAC</CardTitle>
        <CardDescription>
          HMAC-SHA256 over compact JSON config (Slot 1). The device uses{' '}
          <code className="text-xs">cJSON_PrintUnformatted</code> — make sure JSON has no
          extra whitespace.
        </CardDescription>
      </CardHeader>
      <CardContent className="space-y-4">
        <HexKeyInput value={key} onChange={setKey} label="HMAC Key — Slot 1 (hex)" />

        <div className="space-y-1.5">
          <div className="flex items-center justify-between">
            <Label>Config JSON</Label>
            <Button type="button" variant="ghost" size="sm" onClick={compact}>
              Compact JSON
            </Button>
          </div>
          <Textarea
            value={json}
            onChange={(e) => setJson(e.target.value)}
            placeholder='{"pipelines":[...],"devices":[...]}'
            rows={6}
            className="font-mono text-xs"
          />
        </div>

        <ErrorBanner message={error} />
        <ResultField label="HMAC-SHA256 (hex)" value={result} />

        <div className="flex gap-2">
          <Button onClick={calculate} disabled={!key || !json}>
            Calculate
          </Button>
          <Button variant="outline" onClick={clear}>
            <Trash2 className="h-4 w-4 mr-1" /> Clear
          </Button>
        </div>
      </CardContent>
    </Card>
  )
}

// ---------------------------------------------------------------------------
// Tab 2: Model OTA HMAC
// ---------------------------------------------------------------------------

function ModelOtaTab() {
  const [key, setKey] = useState('')
  const [fileName, setFileName] = useState('')
  const [fileData, setFileData] = useState<Uint8Array | null>(null)
  const [sha256Result, setSha256Result] = useState('')
  const [hmacResult, setHmacResult] = useState('')
  const [error, setError] = useState('')
  const fileRef = useRef<HTMLInputElement>(null)

  const onFile = async (e: React.ChangeEvent<HTMLInputElement>) => {
    const file = e.target.files?.[0]
    if (!file) return
    setFileName(file.name)
    setFileData(await readFileAsUint8Array(file))
    setSha256Result('')
    setHmacResult('')
  }

  const calculate = async () => {
    setError('')
    setSha256Result('')
    setHmacResult('')
    try {
      if (!fileData) throw new Error('No file selected')
      const { sha256Hex, hmacHex } = await computeModelOtaHmac(key, fileData)
      setSha256Result(sha256Hex)
      setHmacResult(hmacHex)
    } catch (e: unknown) {
      setError(e instanceof Error ? e.message : 'Calculation failed')
    }
  }

  const clear = () => {
    setKey('')
    setFileName('')
    setFileData(null)
    setSha256Result('')
    setHmacResult('')
    setError('')
    if (fileRef.current) fileRef.current.value = ''
  }

  return (
    <Card>
      <CardHeader>
        <CardTitle className="text-lg">Model OTA HMAC</CardTitle>
        <CardDescription>
          SHA-256 of the model binary, then HMAC-SHA256(key, sha256_digest) (Slot 1).
        </CardDescription>
      </CardHeader>
      <CardContent className="space-y-4">
        <HexKeyInput value={key} onChange={setKey} label="HMAC Key — Slot 1 (hex)" />

        <div className="space-y-1.5">
          <Label>Model File</Label>
          <div className="flex items-center gap-3">
            <Button
              type="button"
              variant="outline"
              onClick={() => fileRef.current?.click()}
            >
              <FileUp className="h-4 w-4 mr-1" /> Choose File
            </Button>
            <span className="text-sm text-muted-foreground truncate">
              {fileName || 'No file selected'}
            </span>
          </div>
          <input
            ref={fileRef}
            type="file"
            className="hidden"
            onChange={onFile}
            accept=".tflite,.bin,*/*"
          />
        </div>

        <ErrorBanner message={error} />
        <ResultField label="SHA-256 of file (hex)" value={sha256Result} />
        <ResultField label="HMAC-SHA256 of SHA-256 digest (hex)" value={hmacResult} />

        <div className="flex gap-2">
          <Button onClick={calculate} disabled={!key || !fileData}>
            Calculate
          </Button>
          <Button variant="outline" onClick={clear}>
            <Trash2 className="h-4 w-4 mr-1" /> Clear
          </Button>
        </div>
      </CardContent>
    </Card>
  )
}

// ---------------------------------------------------------------------------
// Tab 3: WiFi Provisioning HMAC
// ---------------------------------------------------------------------------

function WifiProvTab() {
  const [key, setKey] = useState('')
  const [nonce, setNonce] = useState('')
  const [ssid, setSsid] = useState('')
  const [password, setPassword] = useState('')
  const [showPassword, setShowPassword] = useState(false)
  const [result, setResult] = useState('')
  const [error, setError] = useState('')

  const nonceValid = nonce.length === 0 || (isValidHex(nonce) && nonce.replace(/\s/g, '').length === 64)

  const calculate = async () => {
    setError('')
    setResult('')
    try {
      const hmac = await computeWifiProvHmac(key, nonce, ssid, password)
      setResult(hmac)
    } catch (e: unknown) {
      setError(e instanceof Error ? e.message : 'Calculation failed')
    }
  }

  const clear = () => {
    setKey('')
    setNonce('')
    setSsid('')
    setPassword('')
    setResult('')
    setError('')
  }

  return (
    <Card>
      <CardHeader>
        <CardTitle className="text-lg">WiFi Provisioning HMAC</CardTitle>
        <CardDescription>
          HMAC-SHA256(key, nonce || ssid || password) for WiFi challenge-response (Slot 15).
          The nonce is the 32-byte challenge displayed by the device.
        </CardDescription>
      </CardHeader>
      <CardContent className="space-y-4">
        <HexKeyInput value={key} onChange={setKey} label="HMAC Key — Slot 15 (hex)" />

        <div className="space-y-1.5">
          <Label htmlFor="wifi-nonce">Challenge Nonce (64 hex chars / 32 bytes)</Label>
          <Input
            id="wifi-nonce"
            value={nonce}
            onChange={(e) => setNonce(e.target.value)}
            placeholder="Paste the challenge hex from device serial output..."
            className={`font-mono text-xs ${nonce && !nonceValid ? 'border-destructive' : ''}`}
          />
          {nonce && !nonceValid && (
            <p className="text-xs text-destructive">Must be exactly 64 hex characters (32 bytes)</p>
          )}
        </div>

        <div className="space-y-1.5">
          <Label>SSID</Label>
          <Input
            value={ssid}
            onChange={(e) => setSsid(e.target.value)}
            placeholder="WiFi network name"
          />
        </div>

        <div className="space-y-1.5">
          <Label>Password</Label>
          <div className="flex gap-2">
            <Input
              type={showPassword ? 'text' : 'password'}
              value={password}
              onChange={(e) => setPassword(e.target.value)}
              placeholder="WiFi password"
            />
            <Button
              type="button"
              variant="ghost"
              size="icon"
              onClick={() => setShowPassword(!showPassword)}
            >
              {showPassword ? <EyeOff className="h-4 w-4" /> : <Eye className="h-4 w-4" />}
            </Button>
          </div>
        </div>

        <ErrorBanner message={error} />
        <ResultField label="HMAC-SHA256 Response (hex)" value={result} />

        <div className="flex gap-2">
          <Button onClick={calculate} disabled={!key || !nonce || !ssid || !password}>
            Calculate
          </Button>
          <Button variant="outline" onClick={clear}>
            <Trash2 className="h-4 w-4 mr-1" /> Clear
          </Button>
        </div>
      </CardContent>
    </Card>
  )
}

// ---------------------------------------------------------------------------
// Tab 4: Generic HMAC-SHA256
// ---------------------------------------------------------------------------

function GenericHmacTab() {
  const [key, setKey] = useState('')
  const [input, setInput] = useState('')
  const [inputFormat, setInputFormat] = useState<'text' | 'hex'>('text')
  const [result, setResult] = useState('')
  const [error, setError] = useState('')

  const inputHexValid = inputFormat !== 'hex' || input.length === 0 || isValidHex(input)

  const calculate = async () => {
    setError('')
    setResult('')
    try {
      const data =
        inputFormat === 'hex'
          ? hexToBytes(input)
          : new TextEncoder().encode(input)
      const hmac = await computeGenericHmac(key, data)
      setResult(hmac)
    } catch (e: unknown) {
      setError(e instanceof Error ? e.message : 'Calculation failed')
    }
  }

  const clear = () => {
    setKey('')
    setInput('')
    setResult('')
    setError('')
  }

  return (
    <Card>
      <CardHeader>
        <CardTitle className="text-lg">Generic HMAC-SHA256</CardTitle>
        <CardDescription>Compute HMAC-SHA256 with any key and input data.</CardDescription>
      </CardHeader>
      <CardContent className="space-y-4">
        <HexKeyInput value={key} onChange={setKey} />

        <div className="space-y-1.5">
          <div className="flex items-center justify-between">
            <Label>Input Data</Label>
            <div className="flex gap-1">
              <Button
                type="button"
                variant={inputFormat === 'text' ? 'secondary' : 'ghost'}
                size="sm"
                onClick={() => setInputFormat('text')}
              >
                Text
              </Button>
              <Button
                type="button"
                variant={inputFormat === 'hex' ? 'secondary' : 'ghost'}
                size="sm"
                onClick={() => setInputFormat('hex')}
              >
                Hex
              </Button>
            </div>
          </div>
          <Textarea
            value={input}
            onChange={(e) => setInput(e.target.value)}
            placeholder={inputFormat === 'hex' ? 'Enter hex-encoded data...' : 'Enter text...'}
            rows={4}
            className={`font-mono text-xs ${!inputHexValid ? 'border-destructive' : ''}`}
          />
          {!inputHexValid && (
            <p className="text-xs text-destructive">Invalid hex input</p>
          )}
        </div>

        <ErrorBanner message={error} />
        <ResultField label="HMAC-SHA256 (hex)" value={result} />

        <div className="flex gap-2">
          <Button onClick={calculate} disabled={!key || !input}>
            Calculate
          </Button>
          <Button variant="outline" onClick={clear}>
            <Trash2 className="h-4 w-4 mr-1" /> Clear
          </Button>
        </div>
      </CardContent>
    </Card>
  )
}

// ---------------------------------------------------------------------------
// Tab 5: SHA-256
// ---------------------------------------------------------------------------

function Sha256Tab() {
  const [input, setInput] = useState('')
  const [inputMode, setInputMode] = useState<'text' | 'hex' | 'file'>('text')
  const [fileName, setFileName] = useState('')
  const [fileData, setFileData] = useState<Uint8Array | null>(null)
  const [result, setResult] = useState('')
  const [error, setError] = useState('')
  const fileRef = useRef<HTMLInputElement>(null)

  const inputHexValid = inputMode !== 'hex' || input.length === 0 || isValidHex(input)

  const onFile = async (e: React.ChangeEvent<HTMLInputElement>) => {
    const file = e.target.files?.[0]
    if (!file) return
    setFileName(file.name)
    setFileData(await readFileAsUint8Array(file))
    setResult('')
  }

  const calculate = async () => {
    setError('')
    setResult('')
    try {
      let data: Uint8Array
      if (inputMode === 'file') {
        if (!fileData) throw new Error('No file selected')
        data = fileData
      } else if (inputMode === 'hex') {
        data = hexToBytes(input)
      } else {
        data = new TextEncoder().encode(input)
      }
      const hash = await computeSha256(data)
      setResult(hash)
    } catch (e: unknown) {
      setError(e instanceof Error ? e.message : 'Calculation failed')
    }
  }

  const clear = () => {
    setInput('')
    setFileName('')
    setFileData(null)
    setResult('')
    setError('')
    if (fileRef.current) fileRef.current.value = ''
  }

  return (
    <Card>
      <CardHeader>
        <CardTitle className="text-lg">SHA-256</CardTitle>
        <CardDescription>Compute SHA-256 hash of text, hex data, or a file.</CardDescription>
      </CardHeader>
      <CardContent className="space-y-4">
        <div className="space-y-1.5">
          <div className="flex items-center justify-between">
            <Label>Input</Label>
            <div className="flex gap-1">
              <Button
                type="button"
                variant={inputMode === 'text' ? 'secondary' : 'ghost'}
                size="sm"
                onClick={() => setInputMode('text')}
              >
                Text
              </Button>
              <Button
                type="button"
                variant={inputMode === 'hex' ? 'secondary' : 'ghost'}
                size="sm"
                onClick={() => setInputMode('hex')}
              >
                Hex
              </Button>
              <Button
                type="button"
                variant={inputMode === 'file' ? 'secondary' : 'ghost'}
                size="sm"
                onClick={() => setInputMode('file')}
              >
                File
              </Button>
            </div>
          </div>

          {inputMode === 'file' ? (
            <div className="flex items-center gap-3">
              <Button
                type="button"
                variant="outline"
                onClick={() => fileRef.current?.click()}
              >
                <FileUp className="h-4 w-4 mr-1" /> Choose File
              </Button>
              <span className="text-sm text-muted-foreground truncate">
                {fileName || 'No file selected'}
              </span>
              <input
                ref={fileRef}
                type="file"
                className="hidden"
                onChange={onFile}
              />
            </div>
          ) : (
            <>
              <Textarea
                value={input}
                onChange={(e) => setInput(e.target.value)}
                placeholder={inputMode === 'hex' ? 'Enter hex-encoded data...' : 'Enter text...'}
                rows={4}
                className={`font-mono text-xs ${!inputHexValid ? 'border-destructive' : ''}`}
              />
              {!inputHexValid && (
                <p className="text-xs text-destructive">Invalid hex input</p>
              )}
            </>
          )}
        </div>

        <ErrorBanner message={error} />
        <ResultField label="SHA-256 (hex)" value={result} />

        <div className="flex gap-2">
          <Button
            onClick={calculate}
            disabled={
              (inputMode === 'file' && !fileData) ||
              (inputMode !== 'file' && !input)
            }
          >
            Calculate
          </Button>
          <Button variant="outline" onClick={clear}>
            <Trash2 className="h-4 w-4 mr-1" /> Clear
          </Button>
        </div>
      </CardContent>
    </Card>
  )
}

// ---------------------------------------------------------------------------
// Main page
// ---------------------------------------------------------------------------

export default function ToolsPage() {
  return (
    <div className="space-y-6">
      <div className="flex items-center gap-3">
        <Wrench className="h-6 w-6 text-muted-foreground" />
        <div>
          <h1 className="text-2xl font-bold tracking-tight">Crypto Tools</h1>
          <p className="text-sm text-muted-foreground">
            Client-side HMAC and hash calculators. Nothing is sent to the server or saved.
          </p>
        </div>
      </div>

      <Tabs defaultValue="config-ota" className="w-full">
        <TabsList className="w-full justify-start flex-wrap h-auto gap-1">
          <TabsTrigger value="config-ota">Config OTA</TabsTrigger>
          <TabsTrigger value="model-ota">Model OTA</TabsTrigger>
          <TabsTrigger value="wifi-prov">WiFi Prov</TabsTrigger>
          <TabsTrigger value="generic-hmac">Generic HMAC</TabsTrigger>
          <TabsTrigger value="sha256">SHA-256</TabsTrigger>
        </TabsList>

        <TabsContent value="config-ota">
          <ConfigOtaTab />
        </TabsContent>
        <TabsContent value="model-ota">
          <ModelOtaTab />
        </TabsContent>
        <TabsContent value="wifi-prov">
          <WifiProvTab />
        </TabsContent>
        <TabsContent value="generic-hmac">
          <GenericHmacTab />
        </TabsContent>
        <TabsContent value="sha256">
          <Sha256Tab />
        </TabsContent>
      </Tabs>
    </div>
  )
}
