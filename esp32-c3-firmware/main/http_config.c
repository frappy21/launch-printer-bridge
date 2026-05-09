#include "http_config.h"
#include "bridge_config.h"
#include "nvs_creds.h"

#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "http";
static httpd_handle_t s_server = NULL;

static size_t urldecode(char *dst, size_t n, const char *src)
{
    size_t o = 0;
    while (*src && o + 1 < n) {
        char c = *src++;
        if (c == '+') {
            c = ' ';
        } else if (c == '%' && isxdigit((unsigned char)src[0])
                            && isxdigit((unsigned char)src[1])) {
            char hex[3] = { src[0], src[1], 0 };
            c = (char)strtol(hex, NULL, 16);
            src += 2;
        }
        dst[o++] = c;
    }
    dst[o] = '\0';
    return o;
}

static bool form_get(const char *body, const char *key, char *out, size_t n)
{
    size_t klen = strlen(key);
    const char *p = body;
    while (p && *p) {
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            const char *v = p + klen + 1;
            const char *end = strchr(v, '&');
            char tmp[256];
            size_t l = end ? (size_t)(end - v) : strlen(v);
            if (l >= sizeof(tmp)) {
                l = sizeof(tmp) - 1;
            }
            memcpy(tmp, v, l);
            tmp[l] = '\0';
            urldecode(out, n, tmp);
            return true;
        }
        p = strchr(p, '&');
        if (p) {
            p++;
        }
    }
    return false;
}

static void deferred_restart_cb(void *arg)
{
    (void)arg;
    esp_restart();
}

static void schedule_restart_after(int ms)
{
    esp_timer_handle_t t;
    esp_timer_create_args_t args = {
        .callback = deferred_restart_cb,
        .name     = "restart",
    };
    esp_timer_create(&args, &t);
    esp_timer_start_once(t, (uint64_t)ms * 1000);
}

static esp_err_t goform_handler(httpd_req_t *req)
{
    char auth[160];
    if (httpd_req_get_hdr_value_str(req, "Authorization",
                                    auth, sizeof(auth)) != ESP_OK
            || strcmp(auth, BRIDGE_GOFORM_BASIC_AUTH) != 0) {
        ESP_LOGW(TAG, "auth fail");
        httpd_resp_set_status(req, "401 Unauthorized");
        httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic realm=\"HLK-RM04\"");
        httpd_resp_send(req, "unauthorized\r\n", HTTPD_RESP_USE_STRLEN);
        return ESP_OK;
    }

    if (req->content_len <= 0 || req->content_len > 1024) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad content-length");
        return ESP_OK;
    }
    char body[1025];
    int got = httpd_req_recv(req, body, req->content_len);
    if (got <= 0) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "recv fail");
        return ESP_OK;
    }
    body[got] = '\0';
    ESP_LOGI(TAG, "config post: %s", body);

    char wifi_conf[256] = {0};
    if (!form_get(body, "wifi_conf", wifi_conf, sizeof(wifi_conf))) {
        httpd_resp_send(req, "missing wifi_conf\r\n", HTTPD_RESP_USE_STRLEN);
        return ESP_OK;
    }

    char ssid[64] = {0}, enc[32] = {0}, pwd[64] = {0};
    char *t1 = strchr(wifi_conf, ',');
    char *t2 = t1 ? strchr(t1 + 1, ',') : NULL;
    if (!t1 || !t2) {
        httpd_resp_send(req, "bad wifi_conf\r\n", HTTPD_RESP_USE_STRLEN);
        return ESP_OK;
    }
    *t1 = '\0';
    *t2 = '\0';
    strncpy(ssid, wifi_conf, sizeof(ssid) - 1);
    strncpy(enc,  t1 + 1,    sizeof(enc) - 1);
    strncpy(pwd,  t2 + 1,    sizeof(pwd) - 1);
    char *amp = strchr(pwd, '&');
    if (amp) {
        *amp = '\0';
    }

    bridge_creds_save(ssid, pwd, enc);

    httpd_resp_set_type(req, "text/plain");
    httpd_resp_send(req, "ok\r\nrebooting...\r\n", HTTPD_RESP_USE_STRLEN);

    schedule_restart_after(500);
    return ESP_OK;
}

static esp_err_t root_handler(httpd_req_t *req)
{
    static const char *body =
        "<html><body><h1>Launch Printer Bridge</h1>"
        "<p>HLK-RM04 emulation</p></body></html>";
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, body, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

void bridge_http_start(void)
{
    if (s_server) {
        return;
    }
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port      = BRIDGE_HTTP_PORT;
    cfg.lru_purge_enable = true;
    if (httpd_start(&s_server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        return;
    }
    httpd_uri_t goform = {
        .uri     = BRIDGE_GOFORM_URI,
        .method  = HTTP_POST,
        .handler = goform_handler,
    };
    httpd_register_uri_handler(s_server, &goform);

    httpd_uri_t root = {
        .uri     = "/",
        .method  = HTTP_GET,
        .handler = root_handler,
    };
    httpd_register_uri_handler(s_server, &root);

    ESP_LOGI(TAG, "http server up on :%d", BRIDGE_HTTP_PORT);
}
