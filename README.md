# launch-printer-bridge

Drop-in replacement for the LAUNCH X-431 WiFi Mini Printer (model SO118).
Lets a tablet running LAUNCH X-431 diagnostic software print to any
ESC/POS-compatible thermal printer instead of the original $90 device.

Two implementations are included. Pick one:

* **`mac-bridge/`** — Python script that runs on macOS or Linux. Forwards
  print jobs to a BLE thermal printer. Useful for testing, or as a
  permanent setup if a host machine is always on.
* **`esp32-c3-firmware/`** — embedded firmware for any ESP32-C3 board.
  Standalone, no host required. Power it from USB and it pretends to be
  the printer on its own WiFi access point.

Both implementations behave identically as far as the X-431 app is
concerned. The reason for two is hardware preference, not feature
difference.

[README на русском](README.ru.md)

## Background

LAUNCH sells a WiFi-only thermal printer ($90+ retail) as an accessory
for X-431 OBD-II diagnostic tablets. Internally it is a 2014-era Hi-Link
HLK-RM04 module — a Ralink RT5350F MIPS SoC running OpenWrt — wired to a
58 mm thermal mechanism. The X-431 application speaks to it through three
network channels:

* UDP multicast on `224.0.0.1:988` for discovery (probe payload `"HLK"`,
  reply must contain the substring `"HLK-"` and a `"("` character).
* TCP port 80 with one HTTP POST endpoint `/goform/ser2netconfigAT`,
  used during the setup wizard to push the home WiFi credentials. The
  endpoint is gated by HTTP Basic auth with credentials hardcoded in the
  app (`launch_yidsun:lauyid20130818`).
* TCP port 7001 for the actual print job — standard ESC/POS bytes plus
  one Hi-Link-specific opcode (`GS z 0x31`) that prints a stray `1`
  character on standard printers if not filtered.

The app's read paths and status-byte mapping were reverse-engineered by
decompiling the production APK (`com.cnlaunch.x431`) with jadx. Full
byte-level protocol documentation is in [`docs/protocol.md`](docs/protocol.md).

## Why bother

If you already own a B58G-platform thermal printer (HPRT MPT-II, Hanyin
N41, Autel BT608, Zjiang ZJ-5805, GOOJPRT MTP-II, and several other
clones — all under $40), you can avoid buying the LAUNCH device. You'll
need either:

* a small computer running the Mac bridge over BLE (free if you already
  have a laptop), or
* an ESP32-C3 dev board (around $5) for a standalone setup.

## Architecture

```
                   WiFi
[X-431 tablet] ────────────► [bridge] ────────► [thermal printer]
                                │           BLE
                                ├─ HLK responder    (UDP :988)
                                ├─ HTTP /goform     (TCP :80)
                                └─ TCP print server (TCP :7001)
```

On startup the bridge opens a BLE GATT link to the configured target
printer. Then it serves the three network endpoints concurrently. When
the X-431 app posts a print job:

1. The TCP socket on port 7001 receives ESC/POS bytes.
2. The bridge inspects each chunk for the HLK-specific sentinel
   (`1D 7A 31`) and either drops it or replaces it with a horizontal
   separator line, depending on configuration.
3. The transformed bytes are written to the BLE peripheral in chunks
   below the typical 247-byte ATT MTU, with a small inter-chunk delay.
4. The bridge synthesises the status replies the app's `readByte()`
   calls expect (`0x00` after a `GS r` query and `0x00` after the final
   `ESC J 0x40`), so the app reports the print as successful.

For the wizard configuration step the bridge accepts the HTTP POST,
verifies the Basic auth header, "saves" the credentials (a no-op on the
Mac side, real persistence on the ESP32 side), and replies as a real
Hi-Link module would.

## Hardware support

Confirmed working as the BLE target:

* HPRT MPT-II
* Hanyin (HPRT) N41
* Autel BT608 / BT608E thermal block

Should also work, same B58G platform, not personally verified:

* Zjiang ZJ-5805
* GOOJPRT MTP-II / MTP-3
* Caysn T-series
* GOOJPRT PT-210

If your printer exposes ESC/POS over a write-without-response GATT
characteristic (commonly UUID `FF02`), it should work after editing one
config field. If it uses different UUIDs, run a GATT discovery (e.g.
nRF Connect on a phone) and put the right UUIDs in the config.

For the ESP32-C3 firmware, any C3 module works:

* Seeed XIAO ESP32-C3
* WeAct ESP32-C3 SuperMini
* Espressif ESP32-C3-DevKitM-1

You can also flash any other Espressif chip with built-in WiFi+BLE
(C6, S3) — the `wifi_mode.c` and `ble_printer.c` modules are
target-agnostic. The S3 additionally has USB Host capability if you'd
rather forward print data over USB Printer Class instead of BLE; that's
not in this repo but the integration point is one file (`tcp_print_server.c`'s
forward call).

## Quick start

For the Python bridge:

```sh
cd mac-bridge
python3 -m venv .venv && source .venv/bin/activate
pip install -r requirements.txt
cp config.yaml.example config.yaml
python bridge.py --scan          # find your printer's BLE address
# edit config.yaml and put the address into printer.address
sudo python bridge.py            # sudo needed for privileged port 80
```

For the ESP32-C3 firmware:

```sh
cd esp32-c3-firmware
. $IDF_PATH/export.sh
idf.py set-target esp32c3
idf.py build
idf.py -p /dev/cu.usbmodemXXX flash monitor
```

After either is running, on the X-431 tablet:

1. Open LAUNCH app, go to **Settings → Printer Set**.
2. Tap **Reset → Scan**.
3. Select the bridge from the list (Mac bridge: it's the host running
   the script; ESP32: it's an SSID called `X-431PRINTER-XXXX`).
4. Connect, then complete step 2 of the wizard with home WiFi
   credentials.
5. Print.

Detailed instructions are in [`mac-bridge/README.md`](mac-bridge/README.md)
and [`esp32-c3-firmware/README.md`](esp32-c3-firmware/README.md).

## Configuration

Both implementations expose every protocol-level constant as a config
key:

* **Mac bridge** — YAML file `mac-bridge/config.yaml`.
* **ESP32 firmware** — `idf.py menuconfig` → "Launch Printer Bridge".

Every magic value mentioned in the protocol document (UUIDs, ports,
sentinel bytes, MAC reply template, hardcoded auth string) is exposed
as configuration so you can adapt to a different target printer or a
different X-431 firmware revision without touching the source.

## Security note

The credentials `launch_yidsun:lauyid20130818` are baked into the
factory APK — every Launch printer in the wild accepts them, and they're
visible as a base64 string by simply opening the APK. The WPA2 password
`12345678` is similarly hardcoded into all factory Launch printers'
hotspots. Anyone in WiFi range of an unmodified Launch printer can join
its hotspot and reconfigure it. This is documented behaviour, not a
vulnerability we introduced; the bridge merely mirrors it.

## License

MIT. See [LICENSE](LICENSE).

## Acknowledgments

* The LAUNCH app reverse engineering used jadx for APK decompilation.
* Hi-Link HLK-RM04 documentation and OpenWrt forum threads helped
  identify the underlying printer architecture.
* The published Barrot bootloader tools at github.com/tryger/barrot-tools
  helped clarify the BR-series chip family used in some target printers.

This project does not contain any code or assets from LAUNCH, Hi-Link or
any other commercial vendor. Everything in this repo is original
implementation work based on the public network protocol observed on the
wire.
