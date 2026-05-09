#pragma once
#include <stddef.h>
#include <stdbool.h>

typedef struct {
    char ssid[33];
    char password[65];
    char enc_type[16];
    bool valid;
} bridge_creds_t;

void bridge_creds_init(void);
bool bridge_creds_load(bridge_creds_t *out);
void bridge_creds_save(const char *ssid, const char *pwd, const char *enc);
void bridge_creds_erase(void);
