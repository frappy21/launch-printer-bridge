/* Compile-time settings.
 * All adjustable values come from Kconfig (see `idf.py menuconfig`). */
#pragma once

#include "sdkconfig.h"

/* AP setup */
#define BRIDGE_AP_SSID_PREFIX     "X-431PRINTER-"
#define BRIDGE_AP_PASSWORD        CONFIG_BRIDGE_AP_PASSWORD
#define BRIDGE_AP_CHANNEL         CONFIG_BRIDGE_AP_CHANNEL
#define BRIDGE_AP_MAX_CLIENTS     CONFIG_BRIDGE_AP_MAX_CLIENTS

/* HLK multicast discovery */
#define BRIDGE_HLK_GROUP          CONFIG_BRIDGE_HLK_GROUP
#define BRIDGE_HLK_PORT           CONFIG_BRIDGE_HLK_PORT
#define BRIDGE_HLK_PROBE          "HLK"
#define BRIDGE_HLK_REPLY_TEMPLATE "HLK-RM04(MAC=%02x:%02x:%02x:%02x:%02x:%02x,Bridge)"

/* HTTP /goform/ser2netconfigAT — auth header is hardcoded in the client app */
#define BRIDGE_HTTP_PORT          CONFIG_BRIDGE_HTTP_PORT
#define BRIDGE_GOFORM_URI         "/goform/ser2netconfigAT"
#define BRIDGE_GOFORM_BASIC_AUTH  "Basic bGF1bmNoX3lpZHN1bjpsYXV5aWQyMDEzMDgxOA=="

/* TCP print socket */
#define BRIDGE_PRINT_PORT         CONFIG_BRIDGE_PRINT_PORT
#define BRIDGE_TCP_BUF_SIZE       2048
#define BRIDGE_TCP_IDLE_TIMEOUT_S 30

/* HLK-specific opcode that prints a stray '1' on standard ESC/POS firmware */
#define BRIDGE_SENTINEL_OPCODE    "\x1D\x7A\x31"
#define BRIDGE_SENTINEL_LEN       3

/* BLE central */
#define BRIDGE_BLE_TARGET_NAME    CONFIG_BRIDGE_BLE_TARGET_NAME
#define BRIDGE_BLE_FF02_UUID16    0xFF02
#define BRIDGE_BLE_FF03_UUID16    0xFF03
#define BRIDGE_BLE_CHUNK_SIZE     CONFIG_BRIDGE_BLE_CHUNK_SIZE
#define BRIDGE_BLE_PACING_MS      CONFIG_BRIDGE_BLE_PACING_MS

/* Reset button */
#define BRIDGE_RESET_BUTTON_GPIO  CONFIG_BRIDGE_RESET_GPIO
#define BRIDGE_RESET_HOLD_MS      CONFIG_BRIDGE_RESET_HOLD_MS

/* Sentinel substitution params */
#ifdef CONFIG_BRIDGE_SENTINEL_AS_SEPARATOR
  #define BRIDGE_SEPARATOR_ROWS   CONFIG_BRIDGE_SEPARATOR_ROWS
  #define BRIDGE_SEPARATOR_FEED   CONFIG_BRIDGE_SEPARATOR_FEED
#endif

/* NVS keys */
#define NVS_NAMESPACE             "bridge"
#define NVS_KEY_HOME_SSID         "home_ssid"
#define NVS_KEY_HOME_PWD          "home_pwd"
#define NVS_KEY_HOME_ENC          "home_enc"
