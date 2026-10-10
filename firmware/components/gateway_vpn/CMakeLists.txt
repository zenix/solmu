if(CONFIG_GATEWAY_VPN_ENABLED)
    set(srcs "vpn_mgr.c")
else()
    set(srcs "")
endif()

idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "include"
    REQUIRES
        freertos
        esp_netif
        esp_event
        lwip
        log
        json
        gateway_core
        gateway_crypto
        gateway_provisioning
        esp_wireguard
)
