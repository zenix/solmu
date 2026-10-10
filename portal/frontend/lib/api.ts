// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

import type {
  AppSettings,
  AuthProfile,
  ConfigDocument,
  ConfigRecord,
  DeviceEntry,
  EdgeDevice,
  FirmwareImage,
  MqttStatus,
  NamedConfiguration,
  Pipeline,
  PipelineMapping,
  PushEvent,
  SerialPort,
  SerialStatus,
  TfliteModel,
  ValidationResult,
  VpnProfile,
  WifiProvHmacResponse,
} from './types'

const API_BASE = '/api'

async function request<T>(
  path: string,
  options: RequestInit = {}
): Promise<T> {
  const url = `${API_BASE}${path}`
  const res = await fetch(url, {
    headers: {
      'Content-Type': 'application/json',
      ...options.headers,
    },
    ...options,
  })

  if (!res.ok) {
    let message = `API error ${res.status}: ${res.statusText}`
    try {
      const body = await res.json()
      if (body?.detail) {
        message = typeof body.detail === 'string' ? body.detail : JSON.stringify(body.detail)
      }
    } catch {
      // ignore parse error
    }
    throw new Error(message)
  }

  // 204 No Content
  if (res.status === 204) {
    return undefined as unknown as T
  }

  return res.json() as Promise<T>
}

// ─── Config ────────────────────────────────────────────────────────────────

export async function getConfig(): Promise<ConfigRecord> {
  return request<ConfigRecord>('/config')
}

export async function saveConfig(
  config: ConfigDocument,
  label?: string,
  description?: string
): Promise<ConfigRecord> {
  return request<ConfigRecord>('/config', {
    method: 'PUT',
    body: JSON.stringify({ config: config, label, description }),
  })
}

export async function exportConfig(): Promise<string> {
  const res = await fetch(`${API_BASE}/config/export`, {
    headers: { Accept: 'application/json' },
  })
  if (!res.ok) throw new Error(`Export failed: ${res.statusText}`)
  return res.text()
}

export async function validateConfig(config: ConfigDocument): Promise<ValidationResult> {
  return request<ValidationResult>('/config/validate', {
    method: 'POST',
    body: JSON.stringify({ config }),
  })
}

export async function validateConfiguration(ncId: number): Promise<ValidationResult> {
  return request<ValidationResult>(`/configurations/${ncId}/validate`, {
    method: 'POST',
  })
}

export async function pushConfigMqtt(
  configVersion?: number,
  topicPrefix?: string,
  edgeDeviceId?: string,
  hmacKeyHex?: string,
): Promise<PushEvent> {
  // Backend returns { push_event_id, status, config_version }; normalise to PushEvent shape.
  const res = await request<{ push_event_id: number; status: string; config_version: number }>(
    '/config/push/mqtt',
    {
      method: 'POST',
      body: JSON.stringify({
        topic_prefix: topicPrefix,
        hmac_key_hex: hmacKeyHex ?? null,
        layer: 'ota',
        edge_device_id: edgeDeviceId ?? null,
      }),
    }
  )
  return {
    id: res.push_event_id,
    config_version: res.config_version,
    push_method: 'mqtt',
    target: '',
    status: res.status as PushEvent['status'],
    layer: 'ota',
    edge_device_id: edgeDeviceId,
    pushed_at: new Date().toISOString(),
  }
}

export async function pushConfigSerial(
  configVersion?: number,
  port?: string,
  edgeDeviceId?: string,
): Promise<PushEvent> {
  // Backend returns { push_event_id, status, config_version }; normalise to PushEvent shape.
  const res = await request<{ push_event_id: number; status: string; config_version: number }>(
    '/config/push/serial',
    {
      method: 'POST',
      body: JSON.stringify({ layer: 'ota', edge_device_id: edgeDeviceId ?? null }),
    }
  )
  return {
    id: res.push_event_id,
    config_version: res.config_version,
    push_method: 'serial',
    target: port ?? '',
    status: res.status as PushEvent['status'],
    layer: 'ota',
    edge_device_id: edgeDeviceId,
    pushed_at: new Date().toISOString(),
  }
}

// ─── Edge Devices ───────────────────────────────────────────────────────────

export async function getEdgeDevices(): Promise<EdgeDevice[]> {
  const res = await request<{ edge_devices: EdgeDevice[]; total: number }>('/edge-devices')
  return res.edge_devices
}

export async function getEdgeDevice(id: string): Promise<EdgeDevice & { push_history: PushEvent[] }> {
  const res = await request<{ edge_device: EdgeDevice; push_history: PushEvent[] }>(`/edge-devices/${encodeURIComponent(id)}`)
  return { ...res.edge_device, push_history: res.push_history }
}

export async function addEdgeDevice(device: { id: string; label?: string; description?: string; hmac_key_hex?: string; topic_prefix?: string; wifi_prov_hmac_key_hex?: string; push_server_url?: string }): Promise<EdgeDevice> {
  const res = await request<{ edge_device: EdgeDevice }>('/edge-devices', {
    method: 'POST',
    body: JSON.stringify(device),
  })
  return res.edge_device
}

export async function updateEdgeDevice(id: string, device: { label?: string; description?: string; hmac_key_hex?: string; topic_prefix?: string; wifi_prov_hmac_key_hex?: string; push_server_url?: string }): Promise<EdgeDevice> {
  const res = await request<{ edge_device: EdgeDevice }>(`/edge-devices/${encodeURIComponent(id)}`, {
    method: 'PUT',
    body: JSON.stringify(device),
  })
  return res.edge_device
}

export async function deleteEdgeDevice(id: string): Promise<void> {
  await request<{ deleted: string }>(`/edge-devices/${encodeURIComponent(id)}`, {
    method: 'DELETE',
  })
}

export async function getConfigHistory(limit = 20): Promise<ConfigRecord[]> {
  return request<ConfigRecord[]>(`/config/history?limit=${limit}`)
}

// ─── Devices ───────────────────────────────────────────────────────────────

export async function getDevices(): Promise<DeviceEntry[]> {
  const res = await request<{ devices: DeviceEntry[]; total: number }>('/devices')
  return res.devices
}

export async function addDevice(device: DeviceEntry): Promise<DeviceEntry> {
  const res = await request<{ device: DeviceEntry }>('/devices', {
    method: 'POST',
    body: JSON.stringify(device),
  })
  return res.device
}

export async function updateDevice(
  id: string,
  device: DeviceEntry
): Promise<DeviceEntry> {
  const res = await request<{ device: DeviceEntry }>(`/devices/${encodeURIComponent(id)}`, {
    method: 'PUT',
    body: JSON.stringify(device),
  })
  return res.device
}

export async function deleteDevice(id: string): Promise<void> {
  await request<{ deleted: string }>(`/devices/${encodeURIComponent(id)}`, {
    method: 'DELETE',
  })
}

// ─── Pipelines ─────────────────────────────────────────────────────────────

export async function getPipelines(): Promise<Pipeline[]> {
  const res = await request<{ pipelines: Pipeline[]; total: number }>('/pipelines')
  return res.pipelines
}

export async function addPipeline(pipeline: Pipeline): Promise<Pipeline> {
  const res = await request<{ pipeline: Pipeline }>('/pipelines', {
    method: 'POST',
    body: JSON.stringify(pipeline),
  })
  return res.pipeline
}

export async function updatePipeline(
  id: string,
  pipeline: Pipeline
): Promise<Pipeline> {
  const res = await request<{ pipeline: Pipeline }>(`/pipelines/${encodeURIComponent(id)}`, {
    method: 'PUT',
    body: JSON.stringify(pipeline),
  })
  return res.pipeline
}

export async function deletePipeline(id: string): Promise<void> {
  await request<{ deleted: string }>(`/pipelines/${encodeURIComponent(id)}`, {
    method: 'DELETE',
  })
}

// ─── MQTT ──────────────────────────────────────────────────────────────────

export async function getMqttStatus(): Promise<MqttStatus> {
  return request<MqttStatus>('/mqtt/status')
}

export async function connectMqtt(brokerUrl: string): Promise<MqttStatus> {
  return request<MqttStatus>('/mqtt/connect', {
    method: 'POST',
    body: JSON.stringify({ broker_url: brokerUrl }),
  })
}

export async function disconnectMqtt(): Promise<MqttStatus> {
  return request<MqttStatus>('/mqtt/disconnect', {
    method: 'POST',
  })
}

// ─── Serial ────────────────────────────────────────────────────────────────

export async function getSerialPorts(): Promise<SerialPort[]> {
  const res = await request<{ ports: SerialPort[] }>('/serial/ports')
  return res.ports
}

export async function connectSerial(port: string, baudRate: number): Promise<SerialStatus> {
  return request<SerialStatus>('/serial/connect', {
    method: 'POST',
    body: JSON.stringify({ port, baud_rate: baudRate }),
  })
}

export async function disconnectSerial(): Promise<SerialStatus> {
  return request<SerialStatus>('/serial/disconnect', {
    method: 'POST',
  })
}

export async function getSerialStatus(): Promise<SerialStatus> {
  return request<SerialStatus>('/serial/status')
}

// ─── Settings ──────────────────────────────────────────────────────────────

export async function getSettings(): Promise<AppSettings> {
  return request<AppSettings>('/settings')
}

export async function updateSettings(settings: AppSettings): Promise<AppSettings> {
  return request<AppSettings>('/settings', {
    method: 'PUT',
    body: JSON.stringify(settings),
  })
}

// ─── Push History ──────────────────────────────────────────────────────────

export async function getPushHistory(limit = 20): Promise<PushEvent[]> {
  return request<PushEvent[]>(`/config/push/history?limit=${limit}`)
}

// ─── TFLite Models ─────────────────────────────────────────────────────────

export async function listModels(): Promise<TfliteModel[]> {
  const res = await request<{ models: TfliteModel[]; total: number }>('/tflite')
  return res.models
}

export async function getModel(id: number): Promise<TfliteModel> {
  const res = await request<{ model: TfliteModel }>(`/tflite/${id}`)
  return res.model
}

export async function uploadModel(file: File, label: string, filename?: string): Promise<TfliteModel> {
  const form = new FormData()
  form.append('file', file)
  form.append('label', label)
  if (filename) form.append('filename', filename)

  const url = `${API_BASE}/tflite/upload`
  const res = await fetch(url, { method: 'POST', body: form })

  if (!res.ok) {
    let message = `Upload failed ${res.status}: ${res.statusText}`
    try {
      const body = await res.json()
      if (body?.detail) message = typeof body.detail === 'string' ? body.detail : JSON.stringify(body.detail)
    } catch { /* ignore */ }
    throw new Error(message)
  }

  const body = await res.json()
  return body.model as TfliteModel
}

export async function deleteModel(id: number): Promise<void> {
  await request<{ deleted: number }>(`/tflite/${id}`, { method: 'DELETE' })
}

export async function pushModel(
  id: number,
  options: { topicPrefix?: string; hmacKeyHex?: string; edgeDeviceId?: string; chunkSize?: number; version?: number }
): Promise<{ session_id: string; model_id: number; topic_prefix: string; total_bytes: number; version: number }> {
  return request(`/tflite/${id}/push`, {
    method: 'POST',
    body: JSON.stringify({
      topic_prefix:   options.topicPrefix   ?? null,
      hmac_key_hex:   options.hmacKeyHex    ?? null,
      edge_device_id: options.edgeDeviceId  ?? null,
      chunk_size:     options.chunkSize     ?? 65536,
      version:        options.version       ?? 1,
    }),
  })
}

// ─── Firmware Images ──────────────────────────────────────────────────────

export async function listFirmware(): Promise<FirmwareImage[]> {
  const res = await request<{ firmware_images: FirmwareImage[]; total: number }>('/firmware')
  return res.firmware_images
}

export async function getFirmware(id: number): Promise<FirmwareImage> {
  const res = await request<{ firmware: FirmwareImage }>(`/firmware/${id}`)
  return res.firmware
}

export async function uploadFirmware(file: File, label: string, version: string, filename?: string, signatureB64?: string): Promise<FirmwareImage> {
  const form = new FormData()
  form.append('file', file)
  form.append('label', label)
  form.append('version', version)
  if (filename) form.append('filename', filename)
  if (signatureB64) form.append('signature_b64', signatureB64)

  const url = `${API_BASE}/firmware/upload`
  const res = await fetch(url, { method: 'POST', body: form })

  if (!res.ok) {
    let message = `Upload failed ${res.status}: ${res.statusText}`
    try {
      const body = await res.json()
      if (body?.detail) message = typeof body.detail === 'string' ? body.detail : JSON.stringify(body.detail)
    } catch { /* ignore */ }
    throw new Error(message)
  }

  const body = await res.json()
  return body.firmware as FirmwareImage
}

export async function deleteFirmware(id: number): Promise<void> {
  await request<{ deleted: number }>(`/firmware/${id}`, { method: 'DELETE' })
}

export async function updateFirmwareSignature(id: number, signatureB64: string): Promise<FirmwareImage> {
  const res = await request<{ firmware: FirmwareImage }>(`/firmware/${id}`, {
    method: 'PATCH',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ signature_b64: signatureB64 || null }),
  })
  return res.firmware
}

export async function pushFirmware(
  id: number,
  options: { topicPrefix?: string; signatureB64?: string; edgeDeviceId?: string }
): Promise<{ firmware_id: number; topic_prefix: string; download_url: string; size_bytes: number; sha256: string }> {
  return request(`/firmware/${id}/push`, {
    method: 'POST',
    body: JSON.stringify({
      topic_prefix:   options.topicPrefix   ?? null,
      signature_b64:  options.signatureB64  ?? null,
      edge_device_id: options.edgeDeviceId  ?? null,
    }),
  })
}

export async function pushFirmwareDirect(
  id: number,
  edgeDeviceId: string,
): Promise<{ firmware_id: number; device_id: string; target_url: string; size_bytes: number; sha256: string; push_event_id: number }> {
  return request(`/firmware/${id}/push-direct`, {
    method: 'POST',
    body: JSON.stringify({ edge_device_id: edgeDeviceId }),
  })
}

export async function pushModelDirect(
  id: number,
  edgeDeviceId: string,
): Promise<{ model_id: number; device_id: string; target_url: string; size_bytes: number; sha256: string; push_event_id: number }> {
  return request(`/tflite/${id}/push-direct`, {
    method: 'POST',
    body: JSON.stringify({ edge_device_id: edgeDeviceId }),
  })
}

// ─── Auth Profiles ────────────────────────────────────────────────────────

export async function getAuthProfiles(): Promise<AuthProfile[]> {
  const res = await request<{ auth_profiles: AuthProfile[]; total: number }>('/auth-profiles')
  return res.auth_profiles
}

export async function createAuthProfile(profile: Omit<AuthProfile, 'created_at' | 'updated_at'>): Promise<AuthProfile> {
  return request<AuthProfile>('/auth-profiles', {
    method: 'POST',
    body: JSON.stringify(profile),
  })
}

export async function updateAuthProfile(
  id: string,
  profile: Partial<Omit<AuthProfile, 'id' | 'created_at' | 'updated_at'>>
): Promise<AuthProfile> {
  return request<AuthProfile>(`/auth-profiles/${encodeURIComponent(id)}`, {
    method: 'PUT',
    body: JSON.stringify(profile),
  })
}

export async function deleteAuthProfile(id: string): Promise<void> {
  await request<{ deleted: string }>(`/auth-profiles/${encodeURIComponent(id)}`, {
    method: 'DELETE',
  })
}

// ─── VPN Profiles ─────────────────────────────────────────────────────────

export async function getVpnProfiles(): Promise<VpnProfile[]> {
  const res = await request<{ vpn_profiles: VpnProfile[]; total: number }>('/vpn-profiles')
  return res.vpn_profiles
}

export async function createVpnProfile(profile: Omit<VpnProfile, 'created_at' | 'updated_at'>): Promise<VpnProfile> {
  return request<VpnProfile>('/vpn-profiles', {
    method: 'POST',
    body: JSON.stringify(profile),
  })
}

export async function updateVpnProfile(
  id: string,
  profile: Partial<Omit<VpnProfile, 'id' | 'created_at' | 'updated_at'>>
): Promise<VpnProfile> {
  return request<VpnProfile>(`/vpn-profiles/${encodeURIComponent(id)}`, {
    method: 'PUT',
    body: JSON.stringify(profile),
  })
}

export async function deleteVpnProfile(id: string): Promise<void> {
  await request<{ deleted: string }>(`/vpn-profiles/${encodeURIComponent(id)}`, {
    method: 'DELETE',
  })
}

// ─── Named Configurations ──────────────────────────────────────────────────

export async function listConfigurations(): Promise<NamedConfiguration[]> {
  const res = await request<{ configurations: NamedConfiguration[]; total: number }>('/configurations')
  return res.configurations
}

export async function getConfiguration(id: number): Promise<NamedConfiguration> {
  return request<NamedConfiguration>(`/configurations/${id}`)
}

export async function createConfiguration(data: {
  name: string
  description?: string
  mappings?: PipelineMapping[]
  vpn_profile_id?: string | null
}): Promise<NamedConfiguration> {
  return request<NamedConfiguration>('/configurations', {
    method: 'POST',
    body: JSON.stringify(data),
  })
}

export async function updateConfiguration(
  id: number,
  data: { name?: string; description?: string; mappings?: PipelineMapping[]; vpn_profile_id?: string | null }
): Promise<NamedConfiguration> {
  return request<NamedConfiguration>(`/configurations/${id}`, {
    method: 'PUT',
    body: JSON.stringify(data),
  })
}

export async function deleteConfiguration(id: number): Promise<void> {
  await request<void>(`/configurations/${id}`, { method: 'DELETE' })
}

export async function getConfigurationCurrentConfig(id: number): Promise<ConfigRecord> {
  return request<ConfigRecord>(`/configurations/${id}/config`)
}

export async function saveConfigurationVersion(
  id: number,
  mappings: PipelineMapping[],
  label?: string,
  description?: string
): Promise<ConfigRecord & { validation_errors: string[] }> {
  return request(`/configurations/${id}/config`, {
    method: 'PUT',
    body: JSON.stringify({
      mappings,
      label,
      description,
    }),
  })
}

export async function getConfigurationHistory(id: number, limit = 20): Promise<ConfigRecord[]> {
  return request<ConfigRecord[]>(`/configurations/${id}/history?limit=${limit}`)
}

export async function pushConfigurationMqtt(
  id: number,
  topicPrefix?: string,
  edgeDeviceId?: string,
  hmacKeyHex?: string,
): Promise<PushEvent> {
  const res = await request<{ push_event_id: number; status: string; config_version: number }>(
    `/configurations/${id}/push/mqtt`,
    {
      method: 'POST',
      body: JSON.stringify({
        topic_prefix: topicPrefix ?? null,
        hmac_key_hex: hmacKeyHex ?? null,
        layer: 'ota',
        edge_device_id: edgeDeviceId ?? null,
      }),
    }
  )
  return {
    id: res.push_event_id,
    named_config_id: id,
    config_version: res.config_version,
    push_method: 'mqtt',
    target: '',
    status: res.status as PushEvent['status'],
    layer: 'ota',
    edge_device_id: edgeDeviceId,
    pushed_at: new Date().toISOString(),
  }
}

export async function pushConfigurationSerial(
  id: number,
  edgeDeviceId?: string
): Promise<PushEvent> {
  const res = await request<{ push_event_id: number; status: string; config_version: number }>(
    `/configurations/${id}/push/serial`,
    {
      method: 'POST',
      body: JSON.stringify({ layer: 'ota', edge_device_id: edgeDeviceId ?? null }),
    }
  )
  return {
    id: res.push_event_id,
    named_config_id: id,
    config_version: res.config_version,
    push_method: 'serial',
    target: '',
    status: res.status as PushEvent['status'],
    layer: 'ota',
    edge_device_id: edgeDeviceId,
    pushed_at: new Date().toISOString(),
  }
}

export async function getConfigurationPushHistory(id: number, limit = 20): Promise<PushEvent[]> {
  return request<PushEvent[]>(`/configurations/${id}/push/history?limit=${limit}`)
}

export async function exportConfiguration(id: number, name: string, version: number): Promise<string> {
  const res = await fetch(`${API_BASE}/configurations/${id}/export`, {
    headers: { Accept: 'application/json' },
  })
  if (!res.ok) throw new Error(`Export failed: ${res.statusText}`)
  return res.text()
}

// ─── WiFi Provisioning ──────────────────────────────────────────────────────

export async function computeWifiProvHmac(
  edgeDeviceId: string,
  nonce: string,
  ssid: string,
  password: string
): Promise<WifiProvHmacResponse> {
  return request<WifiProvHmacResponse>('/wifi-provision/hmac', {
    method: 'POST',
    body: JSON.stringify({ edge_device_id: edgeDeviceId, nonce, ssid, password }),
  })
}

// ─── Crypto ─────────────────────────────────────────────────────────────────

export async function preEncryptCredential(plaintext: string): Promise<string> {
  const res = await request<{ encrypted: string }>('/crypto/pre-encrypt', {
    method: 'POST',
    body: JSON.stringify({ plaintext }),
  })
  return res.encrypted
}

export async function getCryptoStatus(): Promise<{
  server_encryption: boolean
  device_connected: boolean
}> {
  return request('/crypto/status')
}
