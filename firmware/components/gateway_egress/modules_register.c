/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"

extern const module_descriptor_t mqtt_pub_descriptor;
extern const module_descriptor_t https_post_descriptor;
extern const module_descriptor_t aws_iot_descriptor;
extern const module_descriptor_t azure_iot_descriptor;
extern const module_descriptor_t tcp_send_descriptor;
extern const module_descriptor_t gcp_wif_descriptor;
extern const module_descriptor_t http_send_descriptor;
extern const module_descriptor_t influxdb_send_descriptor;

void gateway_egress_register_modules(void)
{
    module_registry_add(&mqtt_pub_descriptor);
    module_registry_add(&https_post_descriptor);
    module_registry_add(&aws_iot_descriptor);
    module_registry_add(&azure_iot_descriptor);
    module_registry_add(&tcp_send_descriptor);
    module_registry_add(&gcp_wif_descriptor);
    module_registry_add(&http_send_descriptor);
    module_registry_add(&influxdb_send_descriptor);
}
