idf_component_register(
    SRCS "system_test_main.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES
        gateway_core
        gateway_crypto
        gateway_ingress
        gateway_egress
        gateway_filters
        gateway_transforms
        gateway_provisioning
        gateway_diagnostics
        gateway_ota
        gateway_security
        gateway_vpn
        nvs_flash
        esp_event
        freertos
)
