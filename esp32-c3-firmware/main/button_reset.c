#include "button_reset.h"
#include "bridge_config.h"
#include "nvs_creds.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "btn";

static void monitor_task(void *pv)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << BRIDGE_RESET_BUTTON_GPIO,
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);

    int held_ms = 0;
    while (1) {
        bool pressed = gpio_get_level(BRIDGE_RESET_BUTTON_GPIO) == 0;
        if (pressed) {
            held_ms += 50;
            if (held_ms >= BRIDGE_RESET_HOLD_MS) {
                ESP_LOGW(TAG, "factory reset triggered");
                bridge_creds_erase();
                vTaskDelay(200 / portTICK_PERIOD_MS);
                esp_restart();
            }
        } else {
            held_ms = 0;
        }
        vTaskDelay(50 / portTICK_PERIOD_MS);
    }
}

void bridge_button_start(void)
{
    xTaskCreate(monitor_task, "btn", 2048, NULL, 4, NULL);
}
