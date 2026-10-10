// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

// Edge Device (physical ESP32/gateway hardware where configs are deployed)
export interface EdgeDevice {
  id: string
  label?: string
  description?: string
  hmac_key_configured: boolean
  topic_prefix?: string
  wifi_prov_hmac_key_configured: boolean
  push_server_url?: string
  created_at?: string
  last_push?: PushEvent
}

// Auth method
export type AuthMethod = 'none' | 'psk' | 'token' | 'cert' | 'userpass'

// Reusable auth profile (global pool)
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
  referenced_by?: string[]
  created_at?: string
  updated_at?: string
}

// Reusable VPN profile (global pool — WireGuard configurations)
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

// Per-device auth entry in assembled config (ingress.config.auth map)
export interface IngressAuthEntry {
  method: AuthMethod
  psk?: string
  psk_hex?: string
  token?: string
  username?: string
  password?: string
  atecc_slot?: number
}
export type IngressAuthMap = Record<string, IngressAuthEntry>

// Device-pipeline mapping for configurations
export interface DeviceMapping {
  device_id: string
  auth_profile_id: string | null
}

export interface PipelineMapping {
  pipeline_id: string
  devices: DeviceMapping[]
}

// Device
export interface DeviceEntry {
  id: string
  label?: string
  hw_addr?: string
  tags?: Record<string, unknown>
  stages?: StageConfig[] | null
  referenced_by?: string[]
}

// Ingress modules
export type IngressType =
  | 'mqtt_listen'
  | 'mqtt_sub'
  | 'http_pull'
  | 'https_pull'
  | 'http_listen'
  | 'https_listen'
  | 'tcp_listen'
  | 'gpio_adc'
  | 'ble_scan'
  | 'mtconnect'

export interface IngressConfig {
  type: IngressType
  config: Record<string, unknown>
}

// Stage
export type StageType = 'filter' | 'transform'
export type FilterName =
  | 'range_check'
  | 'deduplicate'
  | 'rate_limit'
  | 'topic_match'
  | 'change_detect'
  | 'device_filter'
export type TransformName =
  | 'enrich_metadata'
  | 'unit_convert'
  | 'json_map'
  | 'aggregate'
  | 'nanopb_encode'
  | 'nanopb_decode'
  | 'sign_payload'
  | 'tinyml_inference'

export interface StageConfig {
  type: StageType
  name: FilterName | TransformName
  config: Record<string, unknown>
}

// Egress
export type EgressType =
  | 'mqtt_pub'
  | 'http_send'
  | 'https_post'
  | 'tcp_send'
  | 'aws_iot'
  | 'azure_iot'
  | 'gcp_wif'
  | 'influxdb_send'

export interface EgressConfig {
  type: EgressType
  config: Record<string, unknown>
}

// Pipeline
export type ExecMode = 'dedicated' | 'shared'
export interface Pipeline {
  id: string
  exec?: ExecMode
  ingress?: IngressConfig
  stages?: StageConfig[]
  egress?: EgressConfig[]
}

// Top-level config
export interface ConfigDocument {
  devices: DeviceEntry[]
  pipelines: Pipeline[]
  ota_broker?: string
  wireguard?: Record<string, unknown>
}

// Named configuration (maps devices to pipelines with per-device auth profiles)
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

// API response types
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
  push_method: 'mqtt' | 'serial' | 'http_push'
  target: string
  status: 'pending' | 'sent' | 'ack_ok' | 'ack_failed' | 'error'
  layer: 'ota' | 'user'
  error_message?: string
  ack_payload?: Record<string, unknown>
  edge_device_id?: string
  pushed_at: string
  acked_at?: string
}

export interface AppSettings {
  default_mqtt_broker: string
  default_mqtt_topic_prefix: string
  default_serial_port: string
  default_serial_baud: string
  ota_broker: string
}

export interface WifiProvHmacResponse {
  hmac: string
}

export interface ValidationResult {
  valid: boolean
  errors: string[]
}

// Connection status types
export type ConnectionStatus = 'connected' | 'disconnected' | 'connecting' | 'error'

export interface MqttStatus {
  connected: boolean
  connecting?: boolean
  broker_url?: string
  topic_prefix?: string
  error?: string
}

export interface SerialStatus {
  connected: boolean
  port?: string
  baud_rate?: number
  error?: string
}

export interface SerialPort {
  device: string
  description?: string
}

// Firmware image (stored in config-ui backend, pushed to device via MQTT-triggered HTTP OTA)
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

export interface FirmwareAckStatus {
  status: string
  detail?: string
}

// TFLite model (stored in config-ui backend, pushed to device via MQTT OTA)
export interface TfliteModel {
  id: number
  filename: string
  label: string
  sha256: string
  size_bytes: number
  uploaded_at: string
}

export interface ModelPushStatus {
  session_id: string
  chunk_index?: number
  total_chunks?: number
  status: string
  detail?: string
  bytes_written?: number
}

// Stats for the dashboard
export interface DashboardStats {
  totalDevices: number
  totalPipelines: number
  configVersion?: number
  lastPush?: PushEvent
}
