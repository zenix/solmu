// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Client-side crypto helper functions using the Web Crypto API.
 * No secrets are sent to any server — all computation happens in the browser.
 */

export function hexToBytes(hex: string): Uint8Array {
  const clean = hex.replace(/\s/g, '')
  if (clean.length % 2 !== 0) throw new Error('Hex string must have even length')
  if (!/^[0-9a-fA-F]*$/.test(clean)) throw new Error('Invalid hex characters')
  const bytes = new Uint8Array(clean.length / 2)
  for (let i = 0; i < clean.length; i += 2) {
    bytes[i / 2] = parseInt(clean.substring(i, i + 2), 16)
  }
  return bytes
}

export function bytesToHex(bytes: Uint8Array): string {
  return Array.from(bytes)
    .map((b) => b.toString(16).padStart(2, '0'))
    .join('')
}

export function isValidHex(hex: string): boolean {
  const clean = hex.replace(/\s/g, '')
  return clean.length > 0 && clean.length % 2 === 0 && /^[0-9a-fA-F]+$/.test(clean)
}

function toBuffer(arr: Uint8Array): ArrayBuffer {
  const buf = arr.buffer.slice(arr.byteOffset, arr.byteOffset + arr.byteLength)
  return buf as ArrayBuffer
}

export async function sha256(data: Uint8Array): Promise<Uint8Array> {
  const digest = await crypto.subtle.digest('SHA-256', toBuffer(data))
  return new Uint8Array(digest)
}

export async function hmacSha256(
  keyBytes: Uint8Array,
  data: Uint8Array
): Promise<Uint8Array> {
  const cryptoKey = await crypto.subtle.importKey(
    'raw',
    toBuffer(keyBytes),
    { name: 'HMAC', hash: 'SHA-256' },
    false,
    ['sign']
  )
  const signature = await crypto.subtle.sign('HMAC', cryptoKey, toBuffer(data))
  return new Uint8Array(signature)
}

export async function computeConfigOtaHmac(
  keyHex: string,
  jsonText: string
): Promise<string> {
  const keyBytes = hexToBytes(keyHex)
  const data = new TextEncoder().encode(jsonText)
  const hmac = await hmacSha256(keyBytes, data)
  return bytesToHex(hmac)
}

export async function computeModelOtaHmac(
  keyHex: string,
  fileData: Uint8Array
): Promise<{ sha256Hex: string; hmacHex: string }> {
  const keyBytes = hexToBytes(keyHex)
  const hash = await sha256(fileData)
  const hmac = await hmacSha256(keyBytes, hash)
  return {
    sha256Hex: bytesToHex(hash),
    hmacHex: bytesToHex(hmac),
  }
}

export async function computeWifiProvHmac(
  keyHex: string,
  nonceHex: string,
  ssid: string,
  password: string
): Promise<string> {
  const keyBytes = hexToBytes(keyHex)
  const nonceBytes = hexToBytes(nonceHex)
  if (nonceBytes.length !== 32) throw new Error('Nonce must be exactly 32 bytes (64 hex chars)')
  const ssidBytes = new TextEncoder().encode(ssid)
  const passwordBytes = new TextEncoder().encode(password)

  const data = new Uint8Array(nonceBytes.length + ssidBytes.length + passwordBytes.length)
  data.set(nonceBytes, 0)
  data.set(ssidBytes, nonceBytes.length)
  data.set(passwordBytes, nonceBytes.length + ssidBytes.length)

  const hmac = await hmacSha256(keyBytes, data)
  return bytesToHex(hmac)
}

export async function computeGenericHmac(
  keyHex: string,
  data: Uint8Array
): Promise<string> {
  const keyBytes = hexToBytes(keyHex)
  const hmac = await hmacSha256(keyBytes, data)
  return bytesToHex(hmac)
}

export async function computeSha256(data: Uint8Array): Promise<string> {
  const hash = await sha256(data)
  return bytesToHex(hash)
}

export function readFileAsUint8Array(file: File): Promise<Uint8Array> {
  return new Promise((resolve, reject) => {
    const reader = new FileReader()
    reader.onload = () => resolve(new Uint8Array(reader.result as ArrayBuffer))
    reader.onerror = () => reject(new Error('Failed to read file'))
    reader.readAsArrayBuffer(file)
  })
}

export function compactJson(text: string): string {
  const parsed = JSON.parse(text)
  return JSON.stringify(parsed)
}
