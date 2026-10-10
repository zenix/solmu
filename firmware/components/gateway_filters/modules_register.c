/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"

extern const module_descriptor_t range_check_descriptor;
extern const module_descriptor_t deduplicate_descriptor;
extern const module_descriptor_t rate_limit_descriptor;
extern const module_descriptor_t topic_match_descriptor;
extern const module_descriptor_t change_detect_descriptor;
extern const module_descriptor_t device_filter_descriptor;

void gateway_filters_register_modules(void)
{
    module_registry_add(&range_check_descriptor);
    module_registry_add(&deduplicate_descriptor);
    module_registry_add(&rate_limit_descriptor);
    module_registry_add(&topic_match_descriptor);
    module_registry_add(&change_detect_descriptor);
    module_registry_add(&device_filter_descriptor);
}
