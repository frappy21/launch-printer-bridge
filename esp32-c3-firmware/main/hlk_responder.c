#include "hlk_responder.h"
#include "bridge_config.h"

#include "esp_log.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"

#include <string.h>

static const char *TAG = "hlk";

static void format_reply(char *out, size_t n)
{
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    snprintf(out, n, BRIDGE_HLK_REPLY_TEMPLATE,
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

static void hlk_task(void *pv)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "socket() errno=%d", errno);
        vTaskDelete(NULL);
    }

    int yes = 1;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    struct sockaddr_in addr = {0};
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port        = htons(BRIDGE_HLK_PORT);
    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        ESP_LOGE(TAG, "bind(%d) errno=%d", BRIDGE_HLK_PORT, errno);
        close(sock);
        vTaskDelete(NULL);
    }

    struct ip_mreq mreq = {0};
    mreq.imr_multiaddr.s_addr = inet_addr(BRIDGE_HLK_GROUP);
    mreq.imr_interface.s_addr = htonl(INADDR_ANY);
    if (setsockopt(sock, IPPROTO_IP, IP_ADD_MEMBERSHIP,
                   &mreq, sizeof(mreq)) < 0) {
        ESP_LOGE(TAG, "IP_ADD_MEMBERSHIP errno=%d", errno);
        close(sock);
        vTaskDelete(NULL);
    }

    char reply[64];
    format_reply(reply, sizeof(reply));
    ESP_LOGI(TAG, "listening on %s:%d", BRIDGE_HLK_GROUP, BRIDGE_HLK_PORT);

    char rx[16];
    while (1) {
        struct sockaddr_in src;
        socklen_t src_len = sizeof(src);
        int n = recvfrom(sock, rx, sizeof(rx), 0,
                         (struct sockaddr *)&src, &src_len);
        if (n == 3 && memcmp(rx, BRIDGE_HLK_PROBE, 3) == 0) {
            sendto(sock, reply, strlen(reply), 0,
                   (struct sockaddr *)&src, src_len);
        }
    }
}

void bridge_hlk_start(void)
{
    xTaskCreate(hlk_task, "hlk", 4096, NULL, 5, NULL);
}
