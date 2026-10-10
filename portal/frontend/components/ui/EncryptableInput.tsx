// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

'use client'

import * as React from 'react'
import { Lock, ShieldCheck, Loader2 } from 'lucide-react'
import { Input } from '@/components/ui/input'
import { Textarea } from '@/components/ui/textarea'
import { cn } from '@/lib/utils'
import { preEncryptCredential } from '@/lib/api'
import { useCryptoStatus } from '@/lib/useCryptoStatus'

const ENCRYPTED_PREFIXES = ['$enc:v1b:', '$enc:v1:', '$enc:v2:', '$senc:v1:']
const DEVICE_ENC_PREFIXES = ['$enc:v1b:', '$enc:v1:', '$enc:v2:']

function isEncryptedValue(value: string): boolean {
  return ENCRYPTED_PREFIXES.some((prefix) => value.startsWith(prefix))
}

function isDeviceEncrypted(value: string): boolean {
  return DEVICE_ENC_PREFIXES.some((prefix) => value.startsWith(prefix))
}

type InputHTMLProps = Omit<React.InputHTMLAttributes<HTMLInputElement>, 'value' | 'onChange' | 'type'>
type TextareaHTMLProps = Omit<React.TextareaHTMLAttributes<HTMLTextAreaElement>, 'value' | 'onChange'>

type BaseProps = {
  value: string
  onChange: (value: string) => void
  encryptable?: boolean
}

type SingleLineProps = BaseProps & InputHTMLProps & { multiline?: false }
type MultiLineProps = BaseProps & TextareaHTMLProps & { multiline: true }

export type EncryptableInputProps = SingleLineProps | MultiLineProps

type FieldState = 'empty' | 'has-value' | 'server-encrypted' | 'device-encrypted' | 'encrypting'

function deriveState(value: string): FieldState {
  if (!value) return 'empty'
  if (isDeviceEncrypted(value)) return 'device-encrypted'
  if (isEncryptedValue(value)) return 'server-encrypted'
  return 'has-value'
}

export function EncryptableInput(props: EncryptableInputProps) {
  const { value, onChange, encryptable = true, multiline = false, ...rest } = props

  const [fieldState, setFieldState] = React.useState<FieldState>(deriveState(value))
  const [errorMsg, setErrorMsg] = React.useState<string | null>(null)
  const cryptoStatus = useCryptoStatus()

  // Keep state in sync when value changes externally
  React.useEffect(() => {
    if (fieldState !== 'encrypting') {
      setFieldState(deriveState(value))
    }
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [value])

  const isEncrypted = fieldState === 'server-encrypted' || fieldState === 'device-encrypted'
  const isEncrypting = fieldState === 'encrypting'
  const hasValue = fieldState === 'has-value'

  function handleChange() {
    onChange('')
    setFieldState('empty')
  }

  async function handlePreEncrypt() {
    if (!hasValue) return
    setFieldState('encrypting')
    try {
      const encrypted = await preEncryptCredential(value)
      onChange(encrypted)
      setFieldState(deriveState(encrypted))
    } catch (err) {
      const msg = err instanceof Error ? err.message : 'Encryption failed'
      setErrorMsg(msg)
      setFieldState('has-value')
      setTimeout(() => setErrorMsg(null), 4000)
    }
  }

  // If encryptable is false, render a plain input/textarea without any badge
  if (!encryptable) {
    if (multiline) {
      const taProps = rest as TextareaHTMLProps
      return (
        <Textarea
          value={value}
          onChange={(e) => onChange(e.target.value)}
          {...taProps}
        />
      )
    }
    const inProps = rest as InputHTMLProps
    return (
      <Input
        type="password"
        value={value}
        onChange={(e) => onChange(e.target.value)}
        {...inProps}
      />
    )
  }

  // Badge: read-only status indicator (no click action)
  const badgeTooltip =
    fieldState === 'device-encrypted' ? 'Device-encrypted (hardware key)' :
    fieldState === 'server-encrypted' ? 'Encrypted at rest' :
    hasValue ? 'Encrypted on save' :
    undefined

  const badgeIcon = isEncrypting ? (
    <Loader2 className="h-4 w-4 animate-spin text-muted-foreground" />
  ) : fieldState === 'device-encrypted' ? (
    <ShieldCheck className="h-4 w-4 text-blue-500" />
  ) : (isEncrypted || hasValue) ? (
    <Lock className="h-4 w-4 text-green-600" />
  ) : null

  const showDevicePreEncrypt =
    hasValue && cryptoStatus?.deviceConnected && !isEncrypting

  if (multiline) {
    const taProps = rest as TextareaHTMLProps
    const { className: taClassName, placeholder: taPlaceholder, ...taRest } = taProps
    return (
      <div>
        <div className="relative">
          <Textarea
            value={isEncrypted ? '' : value}
            readOnly={isEncrypted}
            disabled={isEncrypting}
            placeholder={
              isEncrypted
                ? '(encrypted)'
                : taPlaceholder
            }
            className={cn('pr-9', taClassName)}
            onChange={(e) => onChange(e.target.value)}
            {...taRest}
          />
          {badgeIcon && (
            <span
              className="absolute right-2 top-2 flex items-center justify-center rounded p-1"
              title={badgeTooltip}
            >
              {badgeIcon}
            </span>
          )}
        </div>
        <div className="flex items-center gap-3 mt-1 min-h-[20px]">
          {isEncrypted && (
            <button
              type="button"
              className="text-xs text-muted-foreground hover:text-foreground underline"
              onClick={handleChange}
            >
              Change
            </button>
          )}
          {showDevicePreEncrypt && (
            <button
              type="button"
              className="text-xs text-muted-foreground hover:text-foreground underline"
              onClick={handlePreEncrypt}
            >
              Pre-encrypt on device
            </button>
          )}
          {errorMsg && (
            <p className="text-xs text-destructive">{errorMsg}</p>
          )}
        </div>
      </div>
    )
  }

  const inProps = rest as InputHTMLProps
  const { className: inClassName, placeholder: inPlaceholder, ...inRest } = inProps
  return (
    <div>
      <div className="relative">
        <Input
          type={isEncrypted ? 'text' : 'password'}
          value={isEncrypted ? '' : value}
          readOnly={isEncrypted}
          disabled={isEncrypting}
          placeholder={
            isEncrypted
              ? '(encrypted)'
              : inPlaceholder
          }
          className={cn('pr-9', inClassName)}
          onChange={(e) => onChange(e.target.value)}
          {...inRest}
        />
        {badgeIcon && (
          <span
            className="absolute right-2 top-1/2 -translate-y-1/2 flex items-center justify-center rounded p-1"
            title={badgeTooltip}
          >
            {badgeIcon}
          </span>
        )}
      </div>
      <div className="flex items-center gap-3 mt-1 min-h-[20px]">
        {isEncrypted && (
          <button
            type="button"
            className="text-xs text-muted-foreground hover:text-foreground underline"
            onClick={handleChange}
          >
            Change
          </button>
        )}
        {showDevicePreEncrypt && (
          <button
            type="button"
            className="text-xs text-muted-foreground hover:text-foreground underline"
            onClick={handlePreEncrypt}
          >
            Pre-encrypt on device
          </button>
        )}
        {errorMsg && (
          <p className="text-xs text-destructive">{errorMsg}</p>
        )}
      </div>
    </div>
  )
}
