idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES
        gateway_core
        gateway_security
        gateway_vpn
        gateway_ota
        gateway_provisioning
        gateway_diagnostics
        gateway_oled
        gateway_battery
        esp_driver_usb_serial_jtag
        nvs_flash
        esp_wifi
        esp_event
        app_update
    PRIV_REQUIRES
        gateway_ingress
        gateway_egress
        gateway_transforms
        gateway_filters
)
