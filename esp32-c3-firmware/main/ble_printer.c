/* BLE central. Connects to a peripheral whose advertised name contains
 * BRIDGE_BLE_TARGET_NAME, locates the FF02 write characteristic, and
 * exposes a chunked write API. Reconnects automatically on disconnect. */
#include "ble_printer.h"
#include "bridge_config.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#include <string.h>

static const char *TAG = "ble";

static uint16_t          s_conn_handle = 0xFFFF;
static uint16_t          s_ff02_handle = 0;
static SemaphoreHandle_t s_write_lock  = NULL;

static void start_scan(void);

static bool name_matches(const struct ble_hs_adv_fields *fields)
{
    if (!fields->name || fields->name_len == 0) {
        return false;
    }
    char name[32] = {0};
    int n = fields->name_len < (int)sizeof(name) - 1
            ? fields->name_len : (int)sizeof(name) - 1;
    memcpy(name, fields->name, n);
    return strstr(name, BRIDGE_BLE_TARGET_NAME) != NULL;
}

static int on_ff02_disc(uint16_t conn_handle,
                        const struct ble_gatt_error *err,
                        const struct ble_gatt_chr *chr, void *arg)
{
    if (err->status == BLE_HS_EDONE) {
        if (s_ff02_handle == 0) {
            ESP_LOGE(TAG, "FF02 not found on peer");
            ble_gap_terminate(conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        } else {
            ESP_LOGI(TAG, "FF02 ready (handle=%u)", s_ff02_handle);
        }
        return 0;
    }
    if (err->status == 0
            && chr->uuid.u.type == BLE_UUID_TYPE_16
            && chr->uuid.u16.value == BRIDGE_BLE_FF02_UUID16) {
        s_ff02_handle = chr->val_handle;
    }
    return 0;
}

static int on_disc_complete(uint16_t conn,
                            const struct ble_gatt_error *err, void *arg)
{
    if (err->status != 0 && err->status != BLE_HS_EDONE) {
        ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
        return 0;
    }
    ble_uuid16_t ff02 = BLE_UUID16_INIT(BRIDGE_BLE_FF02_UUID16);
    ble_gattc_disc_chrs_by_uuid(conn, 1, 0xFFFF, &ff02.u, on_ff02_disc, NULL);
    return 0;
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    switch (event->type) {

    case BLE_GAP_EVENT_DISC: {
        struct ble_hs_adv_fields fields;
        if (ble_hs_adv_parse_fields(&fields, event->disc.data,
                                    event->disc.length_data) != 0) {
            return 0;
        }
        if (!name_matches(&fields)) {
            return 0;
        }
        ble_gap_disc_cancel();
        ble_addr_t addr = event->disc.addr;
        if (ble_gap_connect(BLE_OWN_ADDR_PUBLIC, &addr,
                            30000, NULL, gap_event, NULL) != 0) {
            start_scan();
        }
        return 0;
    }

    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status != 0) {
            ESP_LOGE(TAG, "connect failed status=%d", event->connect.status);
            start_scan();
            return 0;
        }
        s_conn_handle = event->connect.conn_handle;
        ESP_LOGI(TAG, "connected, conn=%u", s_conn_handle);
        ble_gattc_disc_all_svcs(s_conn_handle, on_disc_complete, NULL);
        ble_gattc_exchange_mtu(s_conn_handle, NULL, NULL);
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGW(TAG, "disconnected reason=%d", event->disconnect.reason);
        s_conn_handle = 0xFFFF;
        s_ff02_handle = 0;
        start_scan();
        return 0;

    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "mtu=%u", event->mtu.value);
        return 0;
    }
    return 0;
}

static void start_scan(void)
{
    if (s_conn_handle != 0xFFFF) {
        return;
    }
    uint8_t own = BLE_OWN_ADDR_PUBLIC;
    ble_hs_id_infer_auto(0, &own);

    struct ble_gap_disc_params dp = {0};
    dp.passive = 1;
    dp.itvl    = BLE_GAP_SCAN_ITVL_MS(100);
    dp.window  = BLE_GAP_SCAN_WIN_MS(50);
    if (ble_gap_disc(own, BLE_HS_FOREVER, &dp, gap_event, NULL) == 0) {
        ESP_LOGI(TAG, "scanning for '%s'", BRIDGE_BLE_TARGET_NAME);
    }
}

static void on_sync(void)
{
    start_scan();
}

static void on_reset(int reason)
{
    ESP_LOGE(TAG, "host reset reason=%d", reason);
}

static void host_task(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void bridge_ble_start(void)
{
    if (s_write_lock) {
        return;
    }
    s_write_lock = xSemaphoreCreateMutex();

    nimble_port_init();
    ble_hs_cfg.sync_cb  = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set("LaunchBridge");
    nimble_port_freertos_init(host_task);
}

bool bridge_ble_is_ready(void)
{
    return (s_conn_handle != 0xFFFF) && (s_ff02_handle != 0);
}

int bridge_ble_write(const void *data, size_t len)
{
    if (!bridge_ble_is_ready()) {
        return -1;
    }

    xSemaphoreTake(s_write_lock, portMAX_DELAY);
    const uint8_t *p = (const uint8_t *)data;
    int rc = 0;
    while (len) {
        size_t chunk = len > BRIDGE_BLE_CHUNK_SIZE
                       ? BRIDGE_BLE_CHUNK_SIZE : len;
        struct os_mbuf *om = ble_hs_mbuf_from_flat(p, chunk);
        if (!om) {
            rc = -2;
            break;
        }
        rc = ble_gattc_write_no_rsp(s_conn_handle, s_ff02_handle, om);
        if (rc != 0) {
            ESP_LOGE(TAG, "write rc=%d", rc);
            break;
        }
        p   += chunk;
        len -= chunk;
        vTaskDelay(BRIDGE_BLE_PACING_MS / portTICK_PERIOD_MS);
    }
    xSemaphoreGive(s_write_lock);
    return rc;
}
