#include "tcp_print_server.h"
#include "ble_printer.h"
#include "bridge_config.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#include <stdbool.h>
#include <string.h>

static const char *TAG = "tcp";

#ifdef CONFIG_BRIDGE_SENTINEL_AS_SEPARATOR

/* GS v 0 m=0 + 384/8=48 bytes-per-row + N rows + ESC J n */
static const uint8_t SEP_HEADER[8] = {
    0x1D, 0x76, 0x30, 0x00,
    0x30, 0x00,
    BRIDGE_SEPARATOR_ROWS & 0xFF, 0x00,
};
static const uint8_t SEP_FOOTER[3] = {
    0x1B, 0x4A, BRIDGE_SEPARATOR_FEED & 0xFF,
};
#define SEP_LINE_BYTES (48 * BRIDGE_SEPARATOR_ROWS)
static uint8_t SEP_LINE[SEP_LINE_BYTES];

static void sep_init_once(void)
{
    static bool inited = false;
    if (inited) {
        return;
    }
    memset(SEP_LINE, 0xFF, sizeof(SEP_LINE));
    inited = true;
}
#endif

static int forward_with_substitution(const uint8_t *data, size_t len)
{
    static const uint8_t SENTINEL[3] = { 0x1D, 0x7A, 0x31 };
    size_t start = 0;

    for (size_t i = 0; i + 3 <= len; ) {
        if (memcmp(&data[i], SENTINEL, 3) != 0) {
            i++;
            continue;
        }
        if (i > start) {
            if (bridge_ble_write(&data[start], i - start) != 0) {
                return -1;
            }
        }
#ifdef CONFIG_BRIDGE_SENTINEL_AS_SEPARATOR
        if (bridge_ble_write(SEP_HEADER, sizeof(SEP_HEADER)) != 0) return -1;
        if (bridge_ble_write(SEP_LINE,   sizeof(SEP_LINE))   != 0) return -1;
        if (bridge_ble_write(SEP_FOOTER, sizeof(SEP_FOOTER)) != 0) return -1;
#endif
        i += 3;
        start = i;
    }
    if (len > start) {
        if (bridge_ble_write(&data[start], len - start) != 0) {
            return -1;
        }
    }
    return 0;
}

static size_t build_status_reply(const uint8_t *data, size_t len, uint8_t *out)
{
    size_t r = 0;
    for (size_t j = 0; j + 2 < len; j++) {
        if (data[j] == 0x1D && data[j + 1] == 0x72) {
            out[r++] = 0x00;
        } else if (data[j] == 0x1B && data[j + 1] == 0x4A
                   && data[j + 2] == 0x40) {
            out[r++] = 0x00;
        } else if (data[j] == 0x10 && data[j + 1] == 0x04) {
            out[r++] = 0x12;
        }
    }
    return r;
}

static void handle_connection(int sock)
{
    ESP_LOGI(TAG, "client connected sock=%d", sock);

    struct timeval tv = { .tv_sec = BRIDGE_TCP_IDLE_TIMEOUT_S, .tv_usec = 0 };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    uint8_t rx[BRIDGE_TCP_BUF_SIZE];
    uint8_t reply[64];
    size_t  total = 0;

    while (1) {
        int n = recv(sock, rx, sizeof(rx), 0);
        if (n <= 0) {
            break;
        }
        total += n;

        if (forward_with_substitution(rx, n) != 0) {
            ESP_LOGW(TAG, "ble forward failed");
        }

        size_t rl = build_status_reply(rx, n, reply);
        if (rl) {
            send(sock, reply, rl, 0);
        }
    }

    ESP_LOGI(TAG, "client closed: rx=%u", (unsigned)total);
    close(sock);
}

static void tcp_task(void *pv)
{
#ifdef CONFIG_BRIDGE_SENTINEL_AS_SEPARATOR
    sep_init_once();
#endif

    int srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (srv < 0) {
        ESP_LOGE(TAG, "socket fail");
        vTaskDelete(NULL);
    }

    int yes = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    struct sockaddr_in addr = {0};
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port        = htons(BRIDGE_PRINT_PORT);
    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) < 0
            || listen(srv, 2) < 0) {
        ESP_LOGE(TAG, "bind/listen errno=%d", errno);
        close(srv);
        vTaskDelete(NULL);
    }
    ESP_LOGI(TAG, "listening on :%d", BRIDGE_PRINT_PORT);

    while (1) {
        struct sockaddr_in client;
        socklen_t cl = sizeof(client);
        int s = accept(srv, (struct sockaddr *)&client, &cl);
        if (s >= 0) {
            handle_connection(s);
        }
    }
}

void bridge_tcp_print_start(void)
{
    xTaskCreate(tcp_task, "tcp", 6144, NULL, 5, NULL);
}
