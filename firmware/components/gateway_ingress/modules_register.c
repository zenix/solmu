/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"

extern const module_descriptor_t mqtt_sub_descriptor;
extern const module_descriptor_t mqtt_listen_descriptor;
extern const module_descriptor_t http_pull_descriptor;
extern const module_descriptor_t https_pull_descriptor;
extern const module_descriptor_t http_listen_descriptor;
extern const module_descriptor_t https_listen_descriptor;
extern const module_descriptor_t tcp_listen_descriptor;
extern const module_descriptor_t gpio_adc_descriptor;
extern const module_descriptor_t mtconnect_descriptor;

#if defined(CONFIG_GATEWAY_INGRESS_BLE)
extern const module_descriptor_t ble_scan_descriptor;
#endif

void gateway_ingress_register_modules(void)
{
    module_registry_add(&mqtt_sub_descriptor);
    module_registry_add(&mqtt_listen_descriptor);
    module_registry_add(&http_pull_descriptor);
    module_registry_add(&https_pull_descriptor);
    module_registry_add(&http_listen_descriptor);
    module_registry_add(&https_listen_descriptor);
    module_registry_add(&tcp_listen_descriptor);
    module_registry_add(&gpio_adc_descriptor);
    module_registry_add(&mtconnect_descriptor);

#if defined(CONFIG_GATEWAY_INGRESS_BLE)
    module_registry_add(&ble_scan_descriptor);
#endif
}
