# Mac bridge

Python implementation of the LAUNCH X-431 WiFi Mini Printer protocol. Runs
on macOS or Linux. Forwards print jobs to a BLE thermal printer.

## Requirements

* Python 3.10+
* A BLE adapter (built-in on Macs and most Linux laptops)
* A target BLE thermal printer that accepts ESC/POS on a write-without-response
  GATT characteristic (HPRT MPT-II is the reference target; B58G-platform
  clones work the same way)
* The X-431 tablet on the same WiFi network as the host running the bridge

## Install

```sh
python3 -m venv .venv
source .venv/bin/activate
pip install -r requirements.txt
cp config.yaml.example config.yaml
```

## Configure

Edit `config.yaml`. The minimum you need to change is `printer.address`:

```sh
python bridge.py --scan
```

This lists nearby BLE peripherals. Pick the one matching your printer (on
macOS it's a UUID; on Linux it's a `xx:xx:xx:xx:xx:xx` MAC) and put it in
the config file under `printer.address`.

The defaults for `write_uuid` and `notify_uuid` (`FF02`/`FF03`) match HPRT
MPT-II and most B58G-platform clones. For other printers, run a GATT dump
(e.g. nRF Connect on a phone) to find the right write characteristic.

If port 80 conflicts with something else on the host or you don't want to
run the bridge with sudo, change `http.port`. The X-431 wizard hits port
80 by default; you'd need a NAT rule or a different firmware on the
client side to use anything else.

## Run

```sh
sudo python bridge.py
```

`sudo` is needed because port 80 is privileged on macOS/Linux. If you set
`http.port` to a value above 1024 in the config, sudo isn't required.

The bridge listens on three sockets at once:

* UDP 224.0.0.1:988 (multicast HLK discovery)
* TCP :80 (HTTP /goform/ser2netconfigAT)
* TCP :7001 (ESC/POS print stream)

It also opens a BLE GATT connection to the configured target printer at
startup. If the printer is asleep, wake it before starting the bridge.

## Use

On the X-431 tablet, open the LAUNCH app and go to
**Settings → Printer Set**. If the wizard hasn't been run before:

1. Tap **Reset** then **Scan**. The tablet scans nearby WiFi APs.
2. Pick the bridge's host (you'll see it as the SSID the host laptop
   created earlier, or just the home WiFi if the bridge sits on the LAN).
3. Tap **Connect**. The wizard moves to step 2.
4. Enter the home WiFi credentials and confirm. The bridge accepts and
   "reboots" (no-op).

After this, every **Test Print** or report-print from the X-431 app goes
through the bridge.

If the printer was already configured against a different setup before,
just tap **Connect to Printer** rather than running the wizard.

## Captures

Every TCP print connection is logged twice:

* `captures/session-<ts>.jsonl` — newline-delimited JSON event log,
  including HLK probes, HTTP requests, BLE writes, status replies
* `captures/print-<ts>-<peer>.bin` — raw bytes received from the tablet
  for that connection

`scripts/render-preview.py captures/print-XXX.bin` renders a captured job
as ASCII art so you can inspect the bitmap without printing it again.

`scripts/density-test.py` cycles through eight common ESC/POS density
opcodes; useful when calibrating an unfamiliar printer.

## Configuration reference

See `config.yaml.example` for inline documentation of every key. The most
useful overrides:

* `sentinel.mode`: `drop` to remove the HLK-specific buffer-flush opcode,
  `separator` to replace it with a horizontal line
* `sentinel.separator_height_rows`: thickness in dots of the separator
  line. The default is 2; set higher for low-density thermal heads
* `printer.chunk_size` and `printer.pacing_ms`: BLE write tuning. Lower
  pacing speeds up large prints but risks dropped frames if your printer
  has a small UART buffer
* `network.hlk_reply`: only matters if you're targeting a non-LAUNCH app
  that expects a different banner format

## Troubleshooting

The X-431 app shows "connect printer to wifi first" right after a Test Print
: This means the bridge dropped the TCP connection too early or returned
  a non-zero `b11` status byte. Check the latest `session-*.jsonl` for
  `tcp_close` and `tcp_error` events. The most common cause is the BLE
  link to the target printer dying mid-job.

Test Print spins forever
: The bridge isn't responding to one of the status query points. Look
  for `1d 72 49` and `1b 4a 40` in the capture file; the bridge should
  have written `00` immediately after each.

A "1" character prints at the end of every receipt
: The sentinel substitution isn't running. Either the trigger bytes in
  `config.yaml` don't match, or `sentinel.mode` is set to neither
  `drop` nor `separator`.

BLE connection drops every few minutes
: Common with cheap BT chips and macOS 14+. Restart the bridge to
  reconnect; the X-431 app will rediscover via HLK on the next print.
