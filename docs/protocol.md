# Protocol reference

This document describes the network protocol used between the LAUNCH
X-431 mobile application (`com.cnlaunch.x431`) and the LAUNCH WiFi Mini
Printer (model SO118). It was reconstructed from a decompiled APK and
verified on-the-wire.

The bridge implements every endpoint listed here. If you want to write
your own implementation, this is everything you need.

## Overview

The X-431 app contacts the printer over three channels:

| Channel              | Purpose                                       |
|----------------------|-----------------------------------------------|
| UDP 224.0.0.1:988    | Discovery                                     |
| TCP :80              | Wizard configuration (set home WiFi)          |
| TCP :7001            | Print job (ESC/POS bytes plus status reads)   |

Behind the scenes the original printer is a Hi-Link HLK-RM04 module
running OpenWrt on a Ralink RT5350F MIPS SoC, wired to a 58 mm thermal
mechanism. We don't emulate the OpenWrt side — only the network protocol
the app actually exercises.

## Phase 1: discovery (UDP multicast)

The app joins the multicast group `224.0.0.1` and sends a probe packet
once per second:

```
TX  app -> 224.0.0.1:988
    payload: "HLK"  (3 bytes)
```

The printer replies with a unicast packet to the sender's address+port.
The app reads `DatagramPacket.getAddress()` to learn the printer's IP
and the payload contents to confirm it's a real Hi-Link device.

The reply must satisfy two checks in the app:

1. The payload contains the substring `"HLK-"`.
2. The payload contains the character `"("`.

The bridge replies with:

```
"HLK-RM04(MAC=44:33:AC:8B:1C:10,Bridge)"
```

Anything containing `HLK-` and `(` works — the MAC inside the parentheses
is decorative. After parsing, the app sets the device name to
`X-431Printer` followed by everything from the `"("` onward.

Source in the app: `com.cnlaunch.wifiprinter.e$c.run` (sender) and
`e$C0172e.run` (receiver).

## Phase 2: configuration (HTTP POST)

This phase only happens during the printer-setup wizard, not for every
print. The user picks a home WiFi network in step 2 of the wizard, and
the app POSTs the credentials to the printer's HTTP admin endpoint:

```http
POST /goform/ser2netconfigAT HTTP/1.1
Host: <printer_ip>
Connection: keep-alive
Authorization: Basic bGF1bmNoX3lpZHN1bjpsYXV5aWQyMDEzMDgxOA==
Content-Type: application/x-www-form-urlencoded
Content-Length: <length>

netmode=2&dhcpd=0&wifi_conf=<HOME_SSID>,<ENC>,<HOME_PWD>&dhcpc=1&net_commit=1&reconn=1
```

The Basic auth header decodes to `launch_yidsun:lauyid20130818`. This
is hardcoded in the app — every Launch printer in the wild accepts the
same credentials. The encryption type field (`<ENC>`) is one of `OPEN`,
`WEP`, `WPA`, `WPA2`, `WPA/WPA2_AES`.

Real printer behaviour:

1. Validate the `Authorization` header.
2. Save the credentials to its config flash.
3. Reply 200 OK with body `ok\r\nrebooting...\r\n`.
4. About 500 ms later, soft-reboot into STA mode joined to the home
   WiFi.

The bridge mirrors this exactly. On the bridge, "saving credentials" is
a no-op — we just need the app to think the printer rebooted, so it
continues the wizard.

Source in the app: `com.cnlaunch.wifiprinter.k::P0`.

## Phase 3: app-side handshake (TCP, optional)

After the wizard finishes, the app sometimes sends a short text packet
to TCP port 7001 of the printer:

```
*** PRINTERINFO IP:<app_ip> ***
```

Followed immediately by a TCP close. The app does *not* read any
response and ignores I/O errors here. The bridge silently absorbs this
and does nothing — no acknowledgment is required.

Source in the app: `com.cnlaunch.wifiprinter.e$g.run`.

## Phase 4: print job (TCP, with status reads)

The substantive part. Print jobs flow over the same TCP port (7001) as
the optional handshake, distinguished by content (binary ESC/POS instead
of the text marker).

### Stream layout

```
ESC 3 0                              line spacing 0

  for band = 0 .. height/24:
      ESC * 0x21 nL nH                24-dot bitmap header (width = nL|nH<<8)
      <bytes_per_band>                3 bytes per column, top byte first

      if band % 10 == 0:
          GS r 0x49                   status query
          << app reads 1 byte >>
          if byte == 0:
              ESC J 0                 feed 0 dots

GS z 0x31                             HLK-RM04-specific buffer flush
ESC J 0x40                            final paper feed (64 dots)
<< app reads 1 byte = b11 >>
[app closes socket]
```

`bytes_per_band` is `width * 3` because each column covers 24 vertical
dots (3 × 8 bits).

The app uses a fixed width of 384 dots (= 48 mm at 8 dots/mm) on every
band, sending `nL=0x80, nH=0x01`.

### Bridge response to status reads

There are two readBytes per print job:

1. After every `1D 72 49`, while emitting bands. The app expects a
   single byte. If it reads `0x00`, it inserts an `ESC J 0` between
   bands; otherwise it skips that feed. Either way, the print continues.
2. After the final `1B 4A 0x40`. The byte is stored as `b11` and used
   directly to drive the UI.

The bridge replies `0x00` for both. That maps to the `print_success`
string in the app.

The full `b11` to UI mapping (from
`com.cnlaunch.wifiprinter.f::run` and `y9.e::a::run`):

| `b11`   | UI text                              |
|---------|--------------------------------------|
| 0x00    | Print successful                     |
| 0x01    | Paper jam                            |
| 0x02    | Paper near end                       |
| 0x03    | (PDF parse failure, synthetic only)  |
| 0x04    | No paper                             |
| 0x08    | Actuator fault                       |
| 0x80    | Head overheating                     |
| 0x0FFE  | Communication error (no reply read)  |
| 0x0FFF  | Connect printer to wifi first        |
| other   | (no UI message)                      |

### Sentinel `1D 7A 31`

`GS z` is not a standard ESC/POS opcode. Hi-Link's firmware uses it to
flush its internal print buffer; for our purposes it carries no semantic
meaning. Standard ESC/POS firmwares (HPRT, Epson, Star) ignore the
`1D 7A` prefix as an unknown 2-byte GS command but then print the
trailing `0x31` as the literal character `1`, leaving a stray digit at
the bottom of every receipt.

The bridge handles this two ways, configurable:

* `drop` — skip the 3 bytes silently.
* `separator` — replace with a clean `GS v 0` raster line + paper feed,
  giving a visual divider at the end of every print job.

## Wireshark filter

Useful capture filter for diagnosing problems on the network:

```
udp port 988 or tcp port 80 or tcp port 7001
```

In Wireshark on macOS use the `lo0` interface or your active WiFi
interface. The print job opcodes are visible as raw bytes in the TCP
stream — Wireshark has no protocol dissector for ESC/POS.

## Deviations from the real printer

Things the real Launch printer does that the bridge ignores:

* **Reboot after `/goform/ser2netconfigAT`** — Real printer actually
  drops the WiFi link and re-associates as a station. Bridge skips this.
* **Persistent WiFi credentials** — Real printer remembers them across
  power cycles. The Mac bridge re-reads `config.yaml` each launch; the
  ESP32 firmware does persist creds in NVS, matching the original.
* **HTTP admin pages other than /goform/ser2netconfigAT** — Real Hi-Link
  module exposes a web UI, status pages etc. Bridge serves only the
  endpoint the app uses.

These deviations don't matter to the X-431 application, which is the
only known client.
