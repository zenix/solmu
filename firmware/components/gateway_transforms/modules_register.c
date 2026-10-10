/*
 * SPDX-FileCopyrightText: 2026 Jari Timonen
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "module_registry.h"
#if defined(CONFIG_GATEWAY_TRANSFORMS_TINYML)
extern void tinyml_inference_register(void);
#endif

extern const module_descriptor_t enrich_metadata_descriptor;
extern const module_descriptor_t sign_payload_descriptor;
extern const module_descriptor_t aggregate_descriptor;
extern const module_descriptor_t unit_convert_descriptor;
extern const module_descriptor_t json_map_descriptor;
extern const module_descriptor_t nanopb_decode_descriptor;
extern const module_descriptor_t nanopb_encode_descriptor;

void gateway_transforms_register_modules(void)
{
    module_registry_add(&enrich_metadata_descriptor);
    module_registry_add(&sign_payload_descriptor);
    module_registry_add(&aggregate_descriptor);
    module_registry_add(&unit_convert_descriptor);
    module_registry_add(&json_map_descriptor);
    module_registry_add(&nanopb_decode_descriptor);
    module_registry_add(&nanopb_encode_descriptor);
#if defined(CONFIG_GATEWAY_TRANSFORMS_TINYML)
    tinyml_inference_register();
#endif
}
