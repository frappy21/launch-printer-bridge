#include "wifi_mode.h"
#include "bridge_config.h"

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"

#include <stdio.h>
#include <string.h>

static const char *TAG = "wifi";

static esp_netif_t       *s_ap_netif  = NULL;
static esp_netif_t       *s_sta_netif = NULL;
static EventGroupHandle_t s_events    = NULL;
#define BIT_STA_GOT_IP   BIT0
#define BIT_STA_FAIL     BIT1

static void event_handler(void *arg, esp_event_base_t base,
                          int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        esp_wifi_connect();
        xEventGroupSetBits(s_events, BIT_STA_FAIL);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "sta got ip: " IPSTR, IP2STR(&e->ip_info.ip));
        xEventGroupSetBits(s_events, BIT_STA_GOT_IP);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
        wifi_event_ap_staconnected_t *e = (wifi_event_ap_staconnected_t *)data;
        ESP_LOGI(TAG, "client joined ap: " MACSTR, MAC2STR(e->mac));
    }
}

static void format_ap_ssid(char *out, size_t n)
{
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    snprintf(out, n, "%s%02X%02X", BRIDGE_AP_SSID_PREFIX, mac[4], mac[5]);
}

void bridge_wifi_init(void)
{
    esp_netif_init();
    esp_event_loop_create_default();
    s_ap_netif  = esp_netif_create_default_wifi_ap();
    s_sta_netif = esp_netif_create_default_wifi_sta();
    s_events    = xEventGroupCreate();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&cfg);

    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                        event_handler, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                        event_handler, NULL, NULL);

    esp_wifi_set_storage(WIFI_STORAGE_RAM);
}

static void configure_ap(void)
{
    wifi_config_t ap_cfg = {0};
    format_ap_ssid((char *)ap_cfg.ap.ssid, sizeof(ap_cfg.ap.ssid));
    ap_cfg.ap.ssid_len     = strlen((char *)ap_cfg.ap.ssid);
    strncpy((char *)ap_cfg.ap.password, BRIDGE_AP_PASSWORD,
            sizeof(ap_cfg.ap.password) - 1);
    ap_cfg.ap.channel        = BRIDGE_AP_CHANNEL;
    ap_cfg.ap.max_connection = BRIDGE_AP_MAX_CLIENTS;
    ap_cfg.ap.authmode       = WIFI_AUTH_WPA2_PSK;
    esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);
    ESP_LOGI(TAG, "ap up: ssid=%s channel=%d",
             ap_cfg.ap.ssid, BRIDGE_AP_CHANNEL);
}

void bridge_wifi_start_ap_only(void)
{
    esp_wifi_set_mode(WIFI_MODE_AP);
    configure_ap();
    esp_wifi_start();
}

bool bridge_wifi_start_ap_sta(const bridge_creds_t *creds, int wait_ms)
{
    esp_wifi_set_mode(WIFI_MODE_APSTA);
    configure_ap();

    wifi_config_t sta_cfg = {0};
    strncpy((char *)sta_cfg.sta.ssid, creds->ssid,
            sizeof(sta_cfg.sta.ssid) - 1);
    strncpy((char *)sta_cfg.sta.password, creds->password,
            sizeof(sta_cfg.sta.password) - 1);
    sta_cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;
    esp_wifi_set_config(WIFI_IF_STA, &sta_cfg);

    xEventGroupClearBits(s_events, BIT_STA_GOT_IP | BIT_STA_FAIL);
    esp_wifi_start();

    EventBits_t bits = xEventGroupWaitBits(s_events, BIT_STA_GOT_IP,
                                           pdFALSE, pdFALSE,
                                           wait_ms / portTICK_PERIOD_MS);
    return (bits & BIT_STA_GOT_IP) != 0;
}

void bridge_wifi_get_active_ip(char *out_ip)
{
    esp_netif_ip_info_t info;
    if (s_sta_netif
            && esp_netif_get_ip_info(s_sta_netif, &info) == ESP_OK
            && info.ip.addr != 0) {
        snprintf(out_ip, 16, IPSTR, IP2STR(&info.ip));
        return;
    }
    if (s_ap_netif && esp_netif_get_ip_info(s_ap_netif, &info) == ESP_OK) {
        snprintf(out_ip, 16, IPSTR, IP2STR(&info.ip));
        return;
    }
    strcpy(out_ip, "0.0.0.0");
}
