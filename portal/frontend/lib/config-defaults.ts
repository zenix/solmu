// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

// Ingress defaults
export const ingressDefaults: Record<string, Record<string, unknown>> = {
  mqtt_listen: { port: 1883, auth: {} },
  mqtt_sub: { broker: 'mqtt://localhost:1883', topic: 'sensors/#', qos: 0, mqtt_version: '3.1.1', auth: {} },
  http_pull: { url: 'http://localhost/api/reading', interval_ms: 10000, device_id: '' },
  http_listen: { port: 8080, uri: '/ingest', auth: {} },
  https_listen: { port: 8443, uri: '/ingest', auth: {}, use_atecc_cert: false, mtls: false, ca_cert: '' },
  tcp_listen: { port: 9000, auth: {}, tls: false },
  gpio_adc: { channel: 0, unit: 0, sample_ms: 1000, device_id: 'adc_local', field: 'raw' },
  ble_scan: {
    scan_interval_ms: 100,
    scan_window_ms: 50,
    scan_duration_ms: 0,
    active_scan: false,
    filter_duplicates: true,
    min_rssi: -80,
    manufacturer_ids: [1177],
    devices: [],
  },
  mtconnect: {
    base_url: 'http://192.168.1.50:5000',
    mode: 'current',
    interval_ms: 5000,
    data_items: [],
    sample_count: 100,
    ca_cert_pem: '',
  },
}

// Filter defaults
export const filterDefaults: Record<string, Record<string, unknown>> = {
  range_check: { field: '', min: null, max: null },
  deduplicate: { window_ms: 5000 },
  rate_limit: { max_tokens: 10, refill_ms: 1000, key: 'device' },
  topic_match: { pattern: '', invert: false },
  change_detect: { field: '', delta: 1.0 },
  device_filter: { device_ids: [], require_authenticated: false },
}

// Transform defaults
export const transformDefaults: Record<string, Record<string, unknown>> = {
  enrich_metadata: { device_id: true, timestamp: true, topic: false, tags: false },
  unit_convert: { field: '', m: 1.0, b: 0.0, label: '' },
  json_map: { mappings: [] },
  aggregate: { field: '', window_count: 10, window_ms: 0 },
  nanopb_encode: { proto: '' },
  nanopb_decode: {},
  sign_payload: {},
  tinyml_inference: {
    model: '',
    input_field: 'samples',
    output_field: 'anomaly_score',
    output_low_confidence: false,
    min_confidence: 0.0,
  },
}

// Egress defaults
export const egressDefaults: Record<string, Record<string, unknown>> = {
  mqtt_pub: { broker: 'mqtt://localhost:1883', topic: 'out/{device_id}/data', qos: 0 },
  http_send: { url: 'http://localhost:8080/data', method: 'POST', content_type: 'application/json' },
  tcp_send: { host: '', port: 5000 },
  aws_iot: { endpoint: '', thing_name: '', topic_prefix: '', include_device_id: false },
  azure_iot: { hub_hostname: '', device_id: '', sas_ttl_s: 3600, include_device_id: false },
  gcp_wif: { audience: '', service_account_email: '', cloud_run_url: '', client_key_pem: '', client_cert_pem: '' },
  influxdb_send: { url: '', measurement: 'sensor', tag_fields: [], batch_count: 10, batch_ms: 5000 },
}

// Human-readable labels for module types
export const ingressLabels: Record<string, string> = {
  mqtt_listen: 'MQTT Listen',
  mqtt_sub: 'MQTT Subscribe',
  http_pull: 'HTTP(S) Pull',
  https_pull: 'HTTP(S) Pull',
  http_listen: 'HTTP Listen',
  https_listen: 'HTTPS Listen',
  tcp_listen: 'TCP Listen',
  gpio_adc: 'GPIO / ADC',
  ble_scan: 'BLE Scan',
  mtconnect: 'MTConnect',
}

export const filterLabels: Record<string, string> = {
  range_check: 'Range Check',
  deduplicate: 'Deduplicate',
  rate_limit: 'Rate Limit',
  topic_match: 'Topic Match',
  change_detect: 'Change Detect',
  device_filter: 'Device Filter',
}

export const transformLabels: Record<string, string> = {
  enrich_metadata: 'Enrich Metadata',
  unit_convert: 'Unit Convert',
  json_map: 'JSON Map',
  aggregate: 'Aggregate',
  nanopb_encode: 'NanoPB Encode',
  nanopb_decode: 'NanoPB Decode',
  sign_payload: 'Sign Payload',
  tinyml_inference: 'TinyML Inference',
}

export const egressLabels: Record<string, string> = {
  mqtt_pub: 'MQTT Publish',
  http_send: 'HTTP(S) Send',
  https_post: 'HTTP(S) Send',
  tcp_send: 'TCP Send',
  aws_iot: 'AWS IoT Core',
  azure_iot: 'Azure IoT Hub',
  gcp_wif: 'GCP Workload Identity',
  influxdb_send: 'InfluxDB',
}
