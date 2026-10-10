// SPDX-FileCopyrightText: 2026 Jari Timonen
//
// SPDX-License-Identifier: Apache-2.0

// Ingress forms
export * from './ingress/MqttListenForm'
export * from './ingress/MqttSubForm'
export * from './ingress/HttpPullForm'
// HttpsPullForm removed — HttpPullForm now handles both http:// and https://
export * from './ingress/HttpListenForm'
export * from './ingress/HttpsListenForm'
export * from './ingress/TcpListenForm'
export * from './ingress/GpioAdcForm'
export * from './ingress/BleScanForm'
export * from './ingress/MtconnectForm'

// Filter forms
export * from './filters/RangeCheckForm'
export * from './filters/DeduplicateForm'
export * from './filters/RateLimitForm'
export * from './filters/TopicMatchForm'
export * from './filters/ChangeDetectForm'
export * from './filters/DeviceFilterForm'

// Transform forms
export * from './transforms/EnrichMetadataForm'
export * from './transforms/UnitConvertForm'
export * from './transforms/JsonMapForm'
export * from './transforms/AggregateForm'
export * from './transforms/NanopbEncodeForm'
export * from './transforms/NanopbDecodeForm'
export * from './transforms/SignPayloadForm'
export * from './transforms/TinymlInferenceForm'

// Egress forms
export * from './egress/MqttPubForm'
export * from './egress/HttpSendForm'
// HttpsPostForm removed — HttpSendForm now handles both http:// and https://
export * from './egress/TcpSendForm'
export * from './egress/AwsIotForm'
export * from './egress/AzureIotForm'
export * from './egress/GcpWifForm'
export * from './egress/InfluxdbSendForm'

// -------------------------------------------------------------------------
// Factory helpers
// -------------------------------------------------------------------------

import type { ComponentType } from 'react'
import type { IngressType } from '@/lib/types'

export interface FormProps {
  config: Record<string, unknown>
  onChange: (config: Record<string, unknown>) => void
  ingressType?: IngressType
}

import { MqttListenForm } from './ingress/MqttListenForm'
import { MqttSubForm } from './ingress/MqttSubForm'
import { HttpPullForm } from './ingress/HttpPullForm'
// HttpsPullForm merged into HttpPullForm
import { HttpListenForm } from './ingress/HttpListenForm'
import { HttpsListenForm } from './ingress/HttpsListenForm'
import { TcpListenForm } from './ingress/TcpListenForm'
import { GpioAdcForm } from './ingress/GpioAdcForm'
import { BleScanForm } from './ingress/BleScanForm'
import { MtconnectForm } from './ingress/MtconnectForm'

import { RangeCheckForm } from './filters/RangeCheckForm'
import { DeduplicateForm } from './filters/DeduplicateForm'
import { RateLimitForm } from './filters/RateLimitForm'
import { TopicMatchForm } from './filters/TopicMatchForm'
import { ChangeDetectForm } from './filters/ChangeDetectForm'
import { DeviceFilterForm } from './filters/DeviceFilterForm'

import { EnrichMetadataForm } from './transforms/EnrichMetadataForm'
import { UnitConvertForm } from './transforms/UnitConvertForm'
import { JsonMapForm } from './transforms/JsonMapForm'
import { AggregateForm } from './transforms/AggregateForm'
import { NanopbEncodeForm } from './transforms/NanopbEncodeForm'
import { NanopbDecodeForm } from './transforms/NanopbDecodeForm'
import { SignPayloadForm } from './transforms/SignPayloadForm'
import { TinymlInferenceForm } from './transforms/TinymlInferenceForm'

import { MqttPubForm } from './egress/MqttPubForm'
import { HttpSendForm } from './egress/HttpSendForm'
// HttpsPostForm merged into HttpSendForm
import { TcpSendForm } from './egress/TcpSendForm'
import { AwsIotForm } from './egress/AwsIotForm'
import { AzureIotForm } from './egress/AzureIotForm'
import { GcpWifForm } from './egress/GcpWifForm'
import { InfluxdbSendForm } from './egress/InfluxdbSendForm'

const ingressForms: Record<string, ComponentType<FormProps>> = {
  mqtt_listen: MqttListenForm,
  mqtt_sub: MqttSubForm,
  http_pull: HttpPullForm,
  https_pull: HttpPullForm,
  http_listen: HttpListenForm,
  https_listen: HttpsListenForm,
  tcp_listen: TcpListenForm,
  gpio_adc: GpioAdcForm,
  ble_scan: BleScanForm,
  mtconnect: MtconnectForm,
}

const filterForms: Record<string, ComponentType<FormProps>> = {
  range_check: RangeCheckForm,
  deduplicate: DeduplicateForm,
  rate_limit: RateLimitForm,
  topic_match: TopicMatchForm,
  change_detect: ChangeDetectForm,
  device_filter: DeviceFilterForm,
}

const transformForms: Record<string, ComponentType<FormProps>> = {
  enrich_metadata: EnrichMetadataForm,
  unit_convert: UnitConvertForm,
  json_map: JsonMapForm,
  aggregate: AggregateForm,
  nanopb_encode: NanopbEncodeForm,
  nanopb_decode: NanopbDecodeForm,
  sign_payload: SignPayloadForm,
  tinyml_inference: TinymlInferenceForm,
}

const egressForms: Record<string, ComponentType<FormProps>> = {
  mqtt_pub: MqttPubForm,
  http_send: HttpSendForm,
  https_post: HttpSendForm,
  tcp_send: TcpSendForm,
  aws_iot: AwsIotForm,
  azure_iot: AzureIotForm,
  gcp_wif: GcpWifForm,
  influxdb_send: InfluxdbSendForm,
}

export function getIngressForm(type: string): ComponentType<FormProps> | null {
  return ingressForms[type] ?? null
}

export function getFilterForm(name: string): ComponentType<FormProps> | null {
  return filterForms[name] ?? null
}

export function getTransformForm(name: string): ComponentType<FormProps> | null {
  return transformForms[name] ?? null
}

export function getEgressForm(type: string): ComponentType<FormProps> | null {
  return egressForms[type] ?? null
}
