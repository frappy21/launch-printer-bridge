# ESP32-C3 firmware

Standalone implementation of the bridge for any ESP32-C3 dev board. Same
behaviour as the Mac Python bridge, but runs autonomously on a $5
microcontroller — no host computer required during operation.

## Hardware

Any ESP32-C3 module works:

* Seeed XIAO ESP32-C3
* WeAct ESP32-C3 SuperMini
* Espressif ESP32-C3-DevKitM-1

You only need 3.3V power. The C3 has WiFi and BLE built in; nothing else
to add.

If you want the firmware to drive a thermal printer not over BLE but over
USB instead, use an ESP32-S3 board (which has USB Host) and replace
`ble_printer.c` with a USB Printer Class driver. The TCP/HTTP/HLK side of
the firmware stays the same.

## Build & flash

ESP-IDF v5.1 or newer required.

```sh
. $IDF_PATH/export.sh
cd esp32-c3-firmware
idf.py set-target esp32c3
idf.py menuconfig            # optional: tune settings under "Launch Printer Bridge"
idf.py build
idf.py -p /dev/cu.usbmodemXXX flash monitor
```

## Configuration

Default values are sensible. To change anything, run `idf.py menuconfig`
and look for the **Launch Printer Bridge** menu. Available knobs:

* AP password (default `12345678` — required to match the X-431 app)
* AP channel and max client count
* HLK multicast group/port
* HTTP server port (default 80)
* TCP print port (default 7001)
* BLE peripheral name to scan for (default `MPT-II`)
* BLE chunk size and inter-chunk pacing
* Reset button GPIO (default 9, the BOOT button on most C3 boards)
* Sentinel substitution: separator vs drop, line thickness, paper feed

Saved home WiFi credentials are kept in the NVS partition; they survive
power cycles. To wipe them, hold the BOOT button for 3 seconds. The
device reboots back into AP-only wizard mode.

## How it boots

```
power on
   │
   ├─ no saved WiFi creds  →  AP-only mode
   │                          SSID: X-431PRINTER-XXXX
   │                          password: 12345678
   │
   └─ creds present       →  AP + STA simultaneously
                              AP stays available for re-config
                              STA joins the saved home WiFi
```

In either mode the firmware runs:

* UDP multicast HLK responder on port 988
* HTTP server on port 80 (handles `/goform/ser2netconfigAT` for the wizard)
* TCP print server on port 7001
* NimBLE central scanning for the configured peripheral name

When TCP data arrives on port 7001 the firmware:

1. Forwards each chunk to the BLE peripheral over GATT FF02 (in 200-byte
   chunks with 25 ms pacing)
2. Replaces the HLK-specific buffer-flush opcode (`1D 7A 31`) with a
   horizontal separator line, or drops it if disabled in menuconfig
3. Replies `0x00` to the X-431 app's two readByte points so the print
   job is reported as successful

## Pinout (ESP32-C3-DevKitM-1)

Default usage requires only USB-C (power + flashing) and GPIO 9 (BOOT
button, used as factory reset). All other GPIOs are free.

If you want a status LED, attach a WS2812 to any free GPIO and add a
small driver task — not implemented in the stock firmware.

## Memory footprint

Built with `idf.py size`:

* Flash: ~750 KB
* RAM: ~30 KB heap free at idle

Comfortably fits on any 4 MB ESP32-C3 module.

## Source layout

```
main/
  bridge_config.h        constants from Kconfig
  Kconfig.projbuild      menuconfig integration
  main.c                 entry, init order
  nvs_creds.{c,h}        WiFi creds in NVS
  wifi_mode.{c,h}        AP / AP+STA control
  hlk_responder.{c,h}    UDP multicast responder
  http_config.{c,h}      :80 /goform handler
  tcp_print_server.{c,h} :7001 forwarder + sentinel substitution
  ble_printer.{c,h}      NimBLE central + chunked write
  button_reset.{c,h}     BOOT button monitor
```

## Known issues

* If the BLE peripheral disconnects during a print job, the bridge does
  not currently signal an error to the X-431 app — the print is reported
  as successful even though the BLE half died. To fix, return a non-zero
  status byte from `tcp_print_server.c::build_status_reply()` when
  `bridge_ble_is_ready()` is false.
* No OTA self-update is implemented. Re-flashing requires USB.
