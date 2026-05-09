#include "nvs_creds.h"
#include "bridge_config.h"

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

#include <string.h>

static const char *TAG = "creds";

void bridge_creds_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
}

bool bridge_creds_load(bridge_creds_t *out)
{
    memset(out, 0, sizeof(*out));
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    size_t n = sizeof(out->ssid);
    if (nvs_get_str(h, NVS_KEY_HOME_SSID, out->ssid, &n) != ESP_OK) {
        nvs_close(h);
        return false;
    }
    n = sizeof(out->password);
    if (nvs_get_str(h, NVS_KEY_HOME_PWD, out->password, &n) != ESP_OK) {
        nvs_close(h);
        return false;
    }
    n = sizeof(out->enc_type);
    if (nvs_get_str(h, NVS_KEY_HOME_ENC, out->enc_type, &n) != ESP_OK) {
        strcpy(out->enc_type, "WPA2");
    }
    nvs_close(h);
    out->valid = (out->ssid[0] != '\0');
    return out->valid;
}

void bridge_creds_save(const char *ssid, const char *pwd, const char *enc)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed");
        return;
    }
    nvs_set_str(h, NVS_KEY_HOME_SSID, ssid);
    nvs_set_str(h, NVS_KEY_HOME_PWD, pwd ? pwd : "");
    nvs_set_str(h, NVS_KEY_HOME_ENC, enc ? enc : "WPA2");
    nvs_commit(h);
    nvs_close(h);
    ESP_LOGI(TAG, "saved creds: ssid=%s", ssid);
}

void bridge_creds_erase(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_all(h);
        nvs_commit(h);
        nvs_close(h);
    }
}
