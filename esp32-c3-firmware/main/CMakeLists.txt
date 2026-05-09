idf_component_register(
    SRCS
        "main.c"
        "nvs_creds.c"
        "wifi_mode.c"
        "hlk_responder.c"
        "http_config.c"
        "tcp_print_server.c"
        "ble_printer.c"
        "button_reset.c"
    INCLUDE_DIRS "."
    REQUIRES
        nvs_flash esp_wifi esp_event esp_netif esp_http_server esp_timer
        bt nimble driver lwip
)
