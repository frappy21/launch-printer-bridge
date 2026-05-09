#pragma once
#include <stdbool.h>
#include <stddef.h>

void bridge_ble_start(void);
bool bridge_ble_is_ready(void);
int  bridge_ble_write(const void *data, size_t len);
