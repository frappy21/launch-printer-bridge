#pragma once
#include <stdbool.h>
#include "nvs_creds.h"

void bridge_wifi_init(void);
void bridge_wifi_start_ap_only(void);
bool bridge_wifi_start_ap_sta(const bridge_creds_t *creds, int wait_ms);
void bridge_wifi_get_active_ip(char *out_ip);
