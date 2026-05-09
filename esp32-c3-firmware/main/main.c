#include "ble_printer.h"
#include "bridge_config.h"
#include "button_reset.h"
#include "hlk_responder.h"
#include "http_config.h"
#include "nvs_creds.h"
#include "tcp_print_server.h"
#include "wifi_mode.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "main";

void app_main(void)
{
    ESP_LOGI(TAG, "launch printer bridge starting");

    bridge_creds_init();
    bridge_wifi_init();

    bridge_creds_t creds;
    if (bridge_creds_load(&creds)) {
        ESP_LOGI(TAG, "saved creds for ssid=%s, starting AP+STA", creds.ssid);
        bridge_wifi_start_ap_sta(&creds, 30000);
    } else {
        ESP_LOGI(TAG, "no saved creds, starting AP only");
        bridge_wifi_start_ap_only();
    }

    bridge_hlk_start();
    bridge_http_start();
    bridge_tcp_print_start();
    bridge_ble_start();
    bridge_button_start();

    ESP_LOGI(TAG, "all subsystems up");
}
