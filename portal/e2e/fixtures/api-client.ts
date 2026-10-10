// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

/**
 * Node.js REST client mirroring frontend/lib/api.ts.
 * Runs outside the browser — uses native fetch (Node 18+).
 */

const API_BASE = (process.env.BACKEND_URL ?? 'http://localhost:8000') + '/api'

// ── Types (subset of frontend/lib/types.ts) ─────────────────────────────────

export type AuthMethod = 'none' | 'psk' | 'token' | 'cert' | 'userpass'

export interface AuthProfile {
  id: string
  name: string
  description?: string
  method: AuthMethod
  psk?: string
  psk_hex?: string
  atecc_slot?: number
  token?: string
  username?: string
  password?: string
  created_at?: string
  updated_at?: string
}

export interface DeviceEntry {
  id: string
  label?: string
  hw_addr?: string
  tags?: Record<string, unknown>
  stages?: StageConfig[] | null
}

export type IngressType =
  | 'mqtt_listen' | 'mqtt_sub' | 'http_pull' | 'https_pull'
  | 'http_listen' | 'https_listen' | 'tcp_listen' | 'gpio_adc' | 'ble_scan'
  | 'mtconnect'

export interface IngressConfig {
  type: IngressType
  config: Record<string, unknown>
}

export type StageType = 'filter' | 'transform'
export type FilterName =
  | 'range_check' | 'deduplicate' | 'rate_limit'
  | 'topic_match' | 'change_detect' | 'device_filter'
export type TransformName =
  | 'enrich_metadata' | 'unit_convert' | 'json_map' | 'aggregate'
  | 'nanopb_encode' | 'nanopb_decode' | 'sign_payload' | 'tinyml_inference'

export interface StageConfig {
  type: StageType
  name: FilterName | TransformName
  config: Record<string, unknown>
}

export type EgressType =
  | 'mqtt_pub' | 'http_send' | 'https_post' | 'tcp_send'
  | 'aws_iot' | 'azure_iot' | 'gcp_wif'

export interface EgressConfig {
  type: EgressType
  config: Record<string, unknown>
}

export type ExecMode = 'dedicated' | 'shared'

export interface Pipeline {
  id: string
  exec?: ExecMode
  ingress?: IngressConfig
  stages?: StageConfig[]
  egress?: EgressConfig[]
}

export interface ConfigDocument {
  devices: DeviceEntry[]
  pipelines: Pipeline[]
  ota_broker?: string
}

export interface DeviceMapping {
  device_id: string
  auth_profile_id: string | null
}

export interface PipelineMapping {
  pipeline_id: string
  devices: DeviceMapping[]
}

export interface VpnProfile {
  id: string
  name: string
  description?: string
  enabled: boolean
  private_key: string
  address: string
  netmask?: string
  dns?: string
  listen_port?: number
  peer_public_key: string
  peer_preshared_key?: string
  peer_endpoint: string
  peer_allowed_ips: string
  peer_persistent_keepalive?: number
  reconnect_interval_sec?: number
  connect_timeout_sec?: number
  created_at?: string
  updated_at?: string
}

export interface NamedConfiguration {
  id: number
  name: string
  description?: string
  mappings: PipelineMapping[]
  vpn_profile_id?: string | null
  device_count: number
  pipeline_count: number
  latest_version?: number
  created_at: string
  updated_at: string
}

export interface ConfigRecord {
  id: number
  named_config_id: number
  version: number
  label?: string
  description?: string
  config_json: ConfigDocument
  is_valid: boolean
  created_at: string
}

export interface PushEvent {
  id: number
  named_config_id?: number
  config_version: number
  config_label?: string
  push_method: 'mqtt' | 'serial'
  target: string
  status: 'pending' | 'sent' | 'ack_ok' | 'ack_failed' | 'error'
  layer: 'ota' | 'user'
  error_message?: string
  ack_payload?: Record<string, unknown>
  edge_device_id?: string
  pushed_at: string
  acked_at?: string
}

export interface EdgeDevice {
  id: string
  label?: string
  description?: string
  hmac_key_configured?: boolean
  topic_prefix?: string
  wifi_prov_hmac_key_configured?: boolean
  push_server_url?: string
  created_at?: string
}

export interface FirmwareImage {
  id: number
  filename: string
  label: string
  version: string
  sha256: string
  size_bytes: number
  signature_b64?: string | null
  uploaded_at: string
}

export interface AppSettings {
  default_mqtt_broker: string
  default_mqtt_topic_prefix: string
  default_serial_port: string
  default_serial_baud: string
  ota_broker: string
}

export interface ValidationResult {
  valid: boolean
  errors: string[]
}

export interface MqttStatus {
  connected: boolean
  connecting?: boolean
  broker_url?: string
  topic_prefix?: string
  error?: string
}

export interface TfliteModel {
  id: number
  filename: string
  label: string
  sha256: string
  size_bytes: number
  uploaded_at: string
}

// ── Generic request helper ──────────────────────────────────────────────────

async function request<T>(path: string, options: RequestInit = {}): Promise<T> {
  const url = `${API_BASE}${path}`
  const res = await fetch(url, {
    headers: {
      'Content-Type': 'application/json',
      ...options.headers as Record<string, string>,
    },
    ...options,
  })

  if (!res.ok) {
    let message = `API error ${res.status}: ${res.statusText}`
    try {
      const body = await res.json()
      if (body?.detail) {
        const detail = typeof body.detail === 'string' ? body.detail : JSON.stringify(body.detail)
        message = `API error ${res.status}: ${detail}`
      }
    } catch {
      // ignore parse error
    }
    throw new Error(message)
  }

  if (res.status === 204) return undefined as unknown as T
  return res.json() as Promise<T>
}

// ── API Client Class ────────────────────────────────────────────────────────

export class ApiClient {
  // ── Devices ─────────────────────────────────────────────────────────────

  async getDevices(): Promise<DeviceEntry[]> {
    const res = await request<{ devices: DeviceEntry[]; total: number }>('/devices')
    return res.devices
  }

  async addDevice(device: DeviceEntry): Promise<DeviceEntry> {
    try {
      const res = await request<{ device: DeviceEntry }>('/devices', {
        method: 'POST',
        body: JSON.stringify(device),
      })
      return res.device
    } catch (err: any) {
      if (err?.message?.includes('409')) return device // already exists — idempotent
      throw err
    }
  }

  async deleteDevice(id: string): Promise<void> {
    await request<{ deleted: string }>(`/devices/${encodeURIComponent(id)}`, {
      method: 'DELETE',
    })
  }

  // ── Pipelines ───────────────────────────────────────────────────────────

  async getPipelines(): Promise<Pipeline[]> {
    const res = await request<{ pipelines: Pipeline[]; total: number }>('/pipelines')
    return res.pipelines
  }

  async addPipeline(pipeline: Pipeline): Promise<Pipeline> {
    try {
      const res = await request<{ pipeline: Pipeline }>('/pipelines', {
        method: 'POST',
        body: JSON.stringify(pipeline),
      })
      return res.pipeline
    } catch (err: any) {
      if (err?.message?.includes('409')) return pipeline // already exists — idempotent
      throw err
    }
  }

  async updatePipeline(id: string, pipeline: Pipeline): Promise<Pipeline> {
    const res = await request<{ pipeline: Pipeline }>(`/pipelines/${encodeURIComponent(id)}`, {
      method: 'PUT',
      body: JSON.stringify(pipeline),
    })
    return res.pipeline
  }

  async deletePipeline(id: string): Promise<void> {
    await request<{ deleted: string }>(`/pipelines/${encodeURIComponent(id)}`, {
      method: 'DELETE',
    })
  }

  // ── Auth Profiles ───────────────────────────────────────────────────────

  async getAuthProfiles(): Promise<AuthProfile[]> {
    const res = await request<{ auth_profiles: AuthProfile[]; total: number }>('/auth-profiles')
    return res.auth_profiles
  }

  async createAuthProfile(profile: Omit<AuthProfile, 'created_at' | 'updated_at'>): Promise<AuthProfile> {
    try {
      return await request<AuthProfile>('/auth-profiles', {
        method: 'POST',
        body: JSON.stringify(profile),
      })
    } catch (err: any) {
      if (err?.message?.includes('409')) return profile as AuthProfile // already exists — idempotent
      throw err
    }
  }

  async deleteAuthProfile(id: string): Promise<void> {
    await request<{ deleted: string }>(`/auth-profiles/${encodeURIComponent(id)}`, {
      method: 'DELETE',
    })
  }

  // ── VPN Profiles ──────────────────────────────────────────────────────

  async getVpnProfiles(): Promise<VpnProfile[]> {
    const res = await request<{ vpn_profiles: VpnProfile[]; total: number }>('/vpn-profiles')
    return res.vpn_profiles
  }

  async createVpnProfile(profile: Omit<VpnProfile, 'created_at' | 'updated_at'>): Promise<VpnProfile> {
    try {
      return await request<VpnProfile>('/vpn-profiles', {
        method: 'POST',
        body: JSON.stringify(profile),
      })
    } catch (err: any) {
      if (err?.message?.includes('409')) return profile as VpnProfile
      throw err
    }
  }

  async updateVpnProfile(
    id: string,
    data: Partial<Omit<VpnProfile, 'id' | 'created_at' | 'updated_at'>>,
  ): Promise<VpnProfile> {
    return request<VpnProfile>(`/vpn-profiles/${encodeURIComponent(id)}`, {
      method: 'PUT',
      body: JSON.stringify(data),
    })
  }

  async deleteVpnProfile(id: string): Promise<void> {
    await request<{ deleted: string }>(`/vpn-profiles/${encodeURIComponent(id)}`, {
      method: 'DELETE',
    })
  }

  // ── Edge Devices ────────────────────────────────────────────────────────

  async getEdgeDevices(): Promise<EdgeDevice[]> {
    const res = await request<{ edge_devices: EdgeDevice[]; total: number }>('/edge-devices')
    return res.edge_devices
  }

  async addEdgeDevice(device: {
    id: string
    label?: string
    description?: string
    hmac_key_hex?: string
    topic_prefix?: string
    wifi_prov_hmac_key_hex?: string
    push_server_url?: string
  }): Promise<EdgeDevice> {
    const res = await request<{ edge_device: EdgeDevice }>('/edge-devices', {
      method: 'POST',
      body: JSON.stringify(device),
    })
    return res.edge_device
  }

  async updateEdgeDevice(id: string, data: {
    label?: string
    description?: string
    hmac_key_hex?: string
    topic_prefix?: string
    wifi_prov_hmac_key_hex?: string
    push_server_url?: string
  }): Promise<EdgeDevice> {
    const res = await request<{ edge_device: EdgeDevice }>(`/edge-devices/${encodeURIComponent(id)}`, {
      method: 'PUT',
      body: JSON.stringify(data),
    })
    return res.edge_device
  }

  async deleteEdgeDevice(id: string): Promise<void> {
    await request<{ deleted: string }>(`/edge-devices/${encodeURIComponent(id)}`, {
      method: 'DELETE',
    })
  }

  // ── Named Configurations ────────────────────────────────────────────────

  async listConfigurations(): Promise<NamedConfiguration[]> {
    const res = await request<{ configurations: NamedConfiguration[]; total: number }>('/configurations')
    return res.configurations
  }

  async getConfiguration(id: number): Promise<NamedConfiguration> {
    return request<NamedConfiguration>(`/configurations/${id}`)
  }

  async createConfiguration(data: {
    name: string
    description?: string
    mappings?: PipelineMapping[]
    vpn_profile_id?: string | null
  }): Promise<NamedConfiguration> {
    try {
      return await request<NamedConfiguration>('/configurations', {
        method: 'POST',
        body: JSON.stringify(data),
      })
    } catch (err: any) {
      if (err?.message?.includes('409')) {
        // Already exists — find and return it
        const all = await this.listConfigurations()
        const existing = all.find((c) => c.name === data.name)
        if (existing) return existing
      }
      throw err
    }
  }

  async updateConfiguration(
    id: number,
    data: { name?: string; description?: string; mappings?: PipelineMapping[]; vpn_profile_id?: string | null },
  ): Promise<NamedConfiguration> {
    return request<NamedConfiguration>(`/configurations/${id}`, {
      method: 'PUT',
      body: JSON.stringify(data),
    })
  }

  async deleteConfiguration(id: number): Promise<void> {
    await request<void>(`/configurations/${id}`, { method: 'DELETE' })
  }

  async getConfigurationCurrentConfig(id: number): Promise<ConfigRecord> {
    return request<ConfigRecord>(`/configurations/${id}/config`)
  }

  async saveConfigurationVersion(
    id: number,
    mappings: PipelineMapping[],
    label?: string,
    description?: string,
  ): Promise<ConfigRecord & { validation_errors: string[] }> {
    return request(`/configurations/${id}/config`, {
      method: 'PUT',
      body: JSON.stringify({ mappings, label, description }),
    })
  }

  async pushConfigurationMqtt(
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
          layer: 'ota',
          edge_device_id: edgeDeviceId ?? null,
          hmac_key_hex: hmacKeyHex ?? null,
        }),
      },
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

  // ── MQTT Connection (backend bridge) ────────────────────────────────────

  async getMqttStatus(): Promise<MqttStatus> {
    return request<MqttStatus>('/mqtt/status')
  }

  async connectMqtt(brokerUrl: string): Promise<MqttStatus> {
    // Check if already connected — backend rejects duplicate connect calls
    let status = await this.getMqttStatus()
    if (status.connected) return status

    await request<MqttStatus>('/mqtt/connect', {
      method: 'POST',
      body: JSON.stringify({ broker_url: brokerUrl }),
    })

    // Backend connects async (paho CONNACK arrives in background thread).
    // Poll until actually connected or timeout.
    const deadline = Date.now() + 15_000
    while (Date.now() < deadline) {
      status = await this.getMqttStatus()
      if (status.connected) return status
      await new Promise(r => setTimeout(r, 200))
    }
    return status
  }

  async disconnectMqtt(): Promise<MqttStatus> {
    return request<MqttStatus>('/mqtt/disconnect', { method: 'POST' })
  }

  // ── Settings ────────────────────────────────────────────────────────────

  async getSettings(): Promise<AppSettings> {
    return request<AppSettings>('/settings')
  }

  async updateSettings(settings: Partial<AppSettings>): Promise<AppSettings> {
    return request<AppSettings>('/settings', {
      method: 'PUT',
      body: JSON.stringify(settings),
    })
  }

  // ── TFLite Models ──────────────────────────────────────────────────────

  async listModels(): Promise<TfliteModel[]> {
    const res = await request<{ models: TfliteModel[]; total: number }>('/tflite')
    return res.models
  }

  async uploadModel(fileOrPath: string | File, label: string, filename?: string): Promise<TfliteModel> {
    let blob: Blob
    let resolvedFilename: string

    if (typeof fileOrPath === 'string') {
      const fs = await import('fs')
      const path = await import('path')
      const fileBuffer = fs.readFileSync(fileOrPath)
      resolvedFilename = filename ?? path.basename(fileOrPath)
      blob = new Blob([fileBuffer])
    } else {
      blob = fileOrPath
      resolvedFilename = filename ?? fileOrPath.name
    }

    const formData = new FormData()
    formData.append('file', blob, resolvedFilename)
    formData.append('label', label)
    if (filename) formData.append('filename', filename)

    const url = `${API_BASE}/tflite/upload`
    const res = await fetch(url, { method: 'POST', body: formData })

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

  async deleteModel(id: number): Promise<void> {
    await request<{ deleted: number }>(`/tflite/${id}`, { method: 'DELETE' })
  }

  async pushModel(
    id: number,
    options: {
      topicPrefix?: string
      hmacKeyHex?: string
      edgeDeviceId?: string
      chunkSize?: number
      version?: number
    },
  ): Promise<{ session_id: string; model_id: number; topic_prefix: string; total_bytes: number; version: number }> {
    return request(`/tflite/${id}/push`, {
      method: 'POST',
      body: JSON.stringify({
        topic_prefix: options.topicPrefix ?? null,
        hmac_key_hex: options.hmacKeyHex ?? null,
        edge_device_id: options.edgeDeviceId ?? null,
        chunk_size: options.chunkSize ?? 65536,
        version: options.version ?? 1,
      }),
    })
  }

  async pushModelDirect(
    id: number,
    edgeDeviceId: string,
  ): Promise<{ model_id: number; device_id: string; target_url: string; size_bytes: number; sha256: string; push_event_id: number }> {
    return request(`/tflite/${id}/push-direct`, {
      method: 'POST',
      body: JSON.stringify({ edge_device_id: edgeDeviceId }),
    })
  }

  // ── Firmware ───────────────────────────────────────────────────────────

  async uploadFirmwareWithSignature(
    file: File,
    label: string,
    version: string,
    signatureB64?: string,
  ): Promise<FirmwareImage> {
    const formData = new FormData()
    formData.append('file', file)
    formData.append('label', label)
    formData.append('version', version)
    if (signatureB64) formData.append('signature_b64', signatureB64)

    const url = `${API_BASE}/firmware/upload`
    const res = await fetch(url, { method: 'POST', body: formData })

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

  async pushFirmwareDirect(
    id: number,
    edgeDeviceId: string,
  ): Promise<{ firmware_id: number; device_id: string; target_url: string; size_bytes: number; sha256: string; push_event_id: number }> {
    return request(`/firmware/${id}/push-direct`, {
      method: 'POST',
      body: JSON.stringify({ edge_device_id: edgeDeviceId }),
    })
  }

  // ── Validation ─────────────────────────────────────────────────────────

  async validateConfiguration(ncId: number): Promise<ValidationResult> {
    return request<ValidationResult>(`/configurations/${ncId}/validate`, {
      method: 'POST',
    })
  }

  // ── WiFi Provisioning ──────────────────────────────────────────────────

  async computeWifiProvHmac(
    edgeDeviceId: string,
    nonce: string,
    ssid: string,
    password: string,
  ): Promise<{ hmac: string }> {
    return request<{ hmac: string }>('/wifi-provision/hmac', {
      method: 'POST',
      body: JSON.stringify({ edge_device_id: edgeDeviceId, nonce, ssid, password }),
    })
  }

  // ── Crypto ─────────────────────────────────────────────────────────────

  async preEncryptCredential(plaintext: string): Promise<string> {
    const res = await request<{ encrypted: string }>('/crypto/pre-encrypt', {
      method: 'POST',
      body: JSON.stringify({ plaintext }),
    })
    return res.encrypted
  }

  // ── Cleanup helpers ────────────────────────────────────────────────────

  async deleteAllE2ePipelines(): Promise<number> {
    const pipelines = await this.getPipelines()
    let count = 0
    for (const p of pipelines) {
      if (p.id.startsWith('e2e_')) {
        await this.deletePipeline(p.id)
        count++
      }
    }
    return count
  }

  async deleteAllE2eDevices(): Promise<number> {
    const devices = await this.getDevices()
    let count = 0
    for (const d of devices) {
      if (d.id.startsWith('e2e_')) {
        await this.deleteDevice(d.id)
        count++
      }
    }
    return count
  }

  async deleteAllE2eAuthProfiles(): Promise<number> {
    const profiles = await this.getAuthProfiles()
    let count = 0
    for (const p of profiles) {
      if (p.id.startsWith('e2e_')) {
        await this.deleteAuthProfile(p.id)
        count++
      }
    }
    return count
  }

  async deleteAllE2eConfigurations(): Promise<number> {
    const configs = await this.listConfigurations()
    let count = 0
    for (const c of configs) {
      if (c.name.startsWith('E2E-') || c.name.startsWith('e2e_')) {
        await this.deleteConfiguration(c.id)
        count++
      }
    }
    return count
  }

  async deleteAllE2eEdgeDevices(): Promise<number> {
    const devices = await this.getEdgeDevices()
    let count = 0
    for (const d of devices) {
      // Keep e2e_test_device — shared fixture created by global-setup
      if (d.id.startsWith('e2e_') && d.id !== 'e2e_test_device') {
        await this.deleteEdgeDevice(d.id)
        count++
      }
    }
    return count
  }

  async deleteAllE2eVpnProfiles(): Promise<number> {
    const profiles = await this.getVpnProfiles()
    let count = 0
    for (const p of profiles) {
      if (p.id.startsWith('e2e_')) {
        await this.deleteVpnProfile(p.id)
        count++
      }
    }
    return count
  }

  async deleteAllE2eModels(): Promise<number> {
    const models = await this.listModels()
    let count = 0
    for (const m of models) {
      if (m.label.startsWith('e2e_') || m.filename.startsWith('e2e_')) {
        await this.deleteModel(m.id)
        count++
      }
    }
    return count
  }

  /** Delete all e2e_ prefixed entities. Configurations first (they reference pipelines/devices). */
  async cleanupAll(): Promise<Record<string, number>> {
    const configs = await this.deleteAllE2eConfigurations()
    const [pipelines, devices, authProfiles, vpnProfiles, edgeDevices, models] = await Promise.all([
      this.deleteAllE2ePipelines(),
      this.deleteAllE2eDevices(),
      this.deleteAllE2eAuthProfiles(),
      this.deleteAllE2eVpnProfiles(),
      this.deleteAllE2eEdgeDevices(),
      this.deleteAllE2eModels(),
    ])
    return { configs, pipelines, devices, authProfiles, vpnProfiles, edgeDevices, models }
  }
}
