#!/usr/bin/env python3
"""Bridge between LAUNCH X-431 mobile app and a generic ESC/POS thermal printer.

The bridge presents itself on the network as a LAUNCH WiFi Mini Printer:
multicast HLK responder on UDP 224.0.0.1:988, HTTP /goform/ser2netconfigAT
endpoint on port 80, and a TCP print socket on port 7001. Print bytes that
arrive on TCP 7001 are forwarded over BLE to the configured target printer.

Configuration lives in config.yaml; see config.yaml.example for keys.
"""
from __future__ import annotations

import argparse
import asyncio
import datetime
import json
import pathlib
import socket
import struct
import sys

import yaml
from bleak import BleakClient, BleakScanner


def now_iso() -> str:
    return datetime.datetime.now().isoformat(timespec="microseconds")


def hexdump(data: bytes, limit: int = 64) -> str:
    return " ".join(f"{b:02x}" for b in data[:limit])


# ── config loading ──────────────────────────────────────────────────────
def load_config(path: pathlib.Path) -> dict:
    if not path.exists():
        raise FileNotFoundError(
            f"config file not found: {path}\n"
            f"copy config.yaml.example to config.yaml and edit it"
        )
    with open(path) as f:
        cfg = yaml.safe_load(f)
    cfg["_path"] = path
    return cfg


# ── event log ───────────────────────────────────────────────────────────
class EventLog:
    """Append-only newline-delimited JSON log plus stdout mirroring."""

    def __init__(self, log_path: pathlib.Path):
        self.path = log_path
        self.lock = asyncio.Lock()

    async def write(self, event: dict) -> None:
        line = json.dumps(event, ensure_ascii=False, default=str)
        print(line, flush=True)
        async with self.lock:
            with open(self.path, "a") as f:
                f.write(line + "\n")


# ── BLE side ────────────────────────────────────────────────────────────
class BLEPrinter:
    """Connection to the target BLE printer.

    A single GATT write characteristic carries print data. We chunk writes
    to stay under the typical 247-byte ATT MTU and add a small inter-chunk
    delay so the BT chip's UART buffer can drain.
    """

    def __init__(self, cfg: dict, log: EventLog):
        self.address     = cfg["printer"]["address"]
        self.write_uuid  = cfg["printer"]["write_uuid"]
        self.notify_uuid = cfg["printer"]["notify_uuid"]
        self.chunk       = int(cfg["printer"]["chunk_size"])
        self.pacing      = float(cfg["printer"]["pacing_ms"]) / 1000.0
        self.verbose     = bool(cfg["log"].get("verbose_ble", False))
        self.log         = log
        self.client: BleakClient | None = None
        self.write_lock  = asyncio.Lock()

    async def connect(self) -> None:
        await self.log.write({"t": now_iso(), "ev": "ble_connect_start",
                              "addr": self.address})
        try:
            self.client = BleakClient(self.address, timeout=20.0)
            await self.client.connect()
        except Exception:
            devs = await BleakScanner.discover(timeout=10.0)
            for d in devs:
                if d.address == self.address \
                        or (d.name and "MPT" in d.name.upper()):
                    self.client = BleakClient(d, timeout=20.0)
                    await self.client.connect()
                    break

        if not self.client or not self.client.is_connected:
            raise RuntimeError(f"cannot reach BLE peripheral {self.address}")

        await self.log.write({"t": now_iso(), "ev": "ble_connected",
                              "addr": self.address})

        def on_notify(_h, data: bytearray) -> None:
            if self.verbose:
                asyncio.create_task(self.log.write({
                    "t": now_iso(), "ev": "ble_notify",
                    "len": len(data), "data": hexdump(bytes(data)),
                }))

        try:
            await self.client.start_notify(self.notify_uuid, on_notify)
        except Exception:
            pass

    async def write(self, data: bytes) -> None:
        async with self.write_lock:
            offset = 0
            while offset < len(data):
                chunk = data[offset:offset + self.chunk]
                await self.client.write_gatt_char(
                    self.write_uuid, chunk, response=False)
                offset += len(chunk)
                await asyncio.sleep(self.pacing)
            if self.verbose:
                await self.log.write({
                    "t": now_iso(), "ev": "ble_write_done",
                    "len": len(data),
                })

    async def close(self) -> None:
        if self.client and self.client.is_connected:
            try:
                await self.client.stop_notify(self.notify_uuid)
            except Exception:
                pass
            await self.client.disconnect()


# ── HLK discovery responder (UDP multicast) ─────────────────────────────
class HLKResponder(asyncio.DatagramProtocol):
    def __init__(self, log: EventLog, reply_payload: bytes):
        self.log = log
        self.reply = reply_payload
        self.transport = None

    def connection_made(self, transport) -> None:
        self.transport = transport

    def datagram_received(self, data: bytes, addr) -> None:
        asyncio.create_task(self.log.write({
            "t": now_iso(), "ev": "udp_rx",
            "peer": f"{addr[0]}:{addr[1]}",
            "len": len(data), "data": hexdump(data),
        }))
        if data == b"HLK":
            self.transport.sendto(self.reply, addr)
            asyncio.create_task(self.log.write({
                "t": now_iso(), "ev": "hlk_reply",
                "to": f"{addr[0]}:{addr[1]}",
                "data": hexdump(self.reply),
            }))


# ── HTTP /goform/ser2netconfigAT handler ────────────────────────────────
async def handle_http(reader: asyncio.StreamReader,
                      writer: asyncio.StreamWriter,
                      cfg: dict, log: EventLog) -> None:
    """Minimal HTTP/1.1 server.

    The X-431 wizard sends one POST to /goform/ser2netconfigAT carrying the
    home WiFi credentials. The bridge accepts it (verifying the hardcoded
    Basic auth) and replies as a real Hi-Link module would.
    """
    try:
        request_line = await reader.readline()
        if not request_line:
            writer.close()
            return

        # parse headers
        headers = {}
        while True:
            line = await reader.readline()
            if line in (b"", b"\r\n"):
                break
            try:
                key, value = line.decode("iso-8859-1").rstrip("\r\n").split(":", 1)
                headers[key.strip().lower()] = value.strip()
            except ValueError:
                continue

        method, path, *_ = request_line.decode("iso-8859-1").split()
        body_len = int(headers.get("content-length", "0") or 0)
        body = await reader.readexactly(body_len) if body_len else b""

        await log.write({
            "t": now_iso(), "ev": "http_request",
            "method": method, "path": path,
            "auth": headers.get("authorization", ""),
            "body_len": len(body),
        })

        if method == "POST" and path.startswith("/goform/ser2netconfigAT"):
            expected = cfg["http"]["expected_auth"]
            if headers.get("authorization") != expected:
                writer.write(b"HTTP/1.1 401 Unauthorized\r\n"
                             b"WWW-Authenticate: Basic realm=\"HLK-RM04\"\r\n"
                             b"Content-Length: 14\r\n\r\nunauthorized\r\n")
            else:
                # Real printer would write creds to flash and reboot.
                # We just acknowledge.
                response_body = b"ok\r\nrebooting...\r\n"
                writer.write(b"HTTP/1.1 200 OK\r\n"
                             b"Server: HLK-RM04\r\n"
                             b"Content-Type: text/plain\r\n"
                             b"Content-Length: " + str(len(response_body)).encode() +
                             b"\r\n\r\n" + response_body)
        else:
            writer.write(b"HTTP/1.1 200 OK\r\n"
                         b"Content-Type: text/html\r\n"
                         b"Content-Length: 27\r\n\r\n"
                         b"<html>bridge online</html>\n")

        await writer.drain()
    except Exception as e:
        await log.write({"t": now_iso(), "ev": "http_error", "err": str(e)})
    finally:
        try:
            writer.close()
            await writer.wait_closed()
        except Exception:
            pass


# ── Sentinel substitution ───────────────────────────────────────────────
def build_separator(cfg: dict) -> bytes:
    """Compose an ESC/POS sequence that prints a horizontal line + feed.

    Uses GS v 0 (raster bit image) which is the most universally supported
    bitmap opcode across thermal printer firmwares.
    """
    width_dots = int(cfg["sentinel"]["separator_width_dots"])
    rows       = int(cfg["sentinel"]["separator_height_rows"])
    feed       = int(cfg["sentinel"]["separator_feed_dots"])

    bytes_per_row = (width_dots + 7) // 8
    header = (b"\x1d\x76\x30\x00"                                # GS v 0 m=0
              + bytes([bytes_per_row & 0xFF, bytes_per_row >> 8])
              + bytes([rows & 0xFF, rows >> 8]))
    raster = b"\xff" * (bytes_per_row * rows)
    footer = bytes([0x1B, 0x4A, feed & 0xFF])                    # ESC J n
    return header + raster + footer


def transform_chunk(data: bytes, cfg: dict, separator: bytes) -> bytes:
    """Replace or drop the HLK-specific sentinel inside a print chunk."""
    trigger = bytes.fromhex(cfg["sentinel"]["trigger"])
    if trigger not in data:
        return data
    mode = cfg["sentinel"]["mode"]
    replacement = b"" if mode == "drop" else separator
    return data.replace(trigger, replacement)


# ── TCP print server ────────────────────────────────────────────────────
async def handle_print(reader: asyncio.StreamReader,
                       writer: asyncio.StreamWriter,
                       printer: BLEPrinter,
                       cfg: dict,
                       log: EventLog,
                       separator: bytes,
                       capture_dir: pathlib.Path,
                       session_ts: str) -> None:
    peer = writer.get_extra_info("peername")
    sock_id = f"{peer[0]}-{peer[1]}-{datetime.datetime.now().strftime('%H%M%S%f')}"
    raw_path = capture_dir / f"print-{session_ts}-{sock_id}.bin"

    await log.write({"t": now_iso(), "ev": "tcp_connect", "peer": str(peer),
                     "sock": sock_id})

    timeout_s = int(cfg["network"]["print_idle_timeout_s"])
    total_rx = 0
    raw_file = open(raw_path, "ab")

    try:
        while True:
            try:
                chunk = await asyncio.wait_for(
                    reader.read(4096), timeout=timeout_s)
            except asyncio.TimeoutError:
                break
            if not chunk:
                break

            total_rx += len(chunk)
            raw_file.write(chunk)
            raw_file.flush()

            forward = transform_chunk(chunk, cfg, separator)
            try:
                await printer.write(forward)
            except Exception as e:
                await log.write({"t": now_iso(), "ev": "ble_write_failed",
                                 "err": str(e), "sock": sock_id})

            # Synthesise status replies expected by the X-431 app.
            reply = bytearray()
            for j in range(len(chunk) - 2):
                a, b, c = chunk[j], chunk[j + 1], chunk[j + 2]
                if a == 0x1D and b == 0x72:
                    reply.append(0x00)                  # GS r — per-band
                elif a == 0x1B and b == 0x4A and c == 0x40:
                    reply.append(0x00)                  # ESC J 64 — final
                elif a == 0x10 and b == 0x04:
                    reply.append(0x12)                  # DLE EOT — generic
            if reply:
                writer.write(bytes(reply))
                await writer.drain()
    except Exception as e:
        await log.write({"t": now_iso(), "ev": "tcp_error",
                         "err": str(e), "sock": sock_id})
    finally:
        raw_file.close()
        try:
            writer.close()
            await writer.wait_closed()
        except Exception:
            pass
        await log.write({"t": now_iso(), "ev": "tcp_close",
                         "sock": sock_id, "total_rx": total_rx})


# ── main entry ──────────────────────────────────────────────────────────
async def scan_and_exit() -> None:
    """List nearby BLE peripherals and exit. Useful for picking an address."""
    print("scanning BLE for 6 seconds...")
    devs = await BleakScanner.discover(timeout=6.0)
    for d in devs:
        print(f"  {d.address}  {d.name or '?'}")


async def run(cfg: dict) -> None:
    capture_dir = pathlib.Path(cfg["log"]["capture_dir"])
    capture_dir.mkdir(parents=True, exist_ok=True)
    session_ts = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    log = EventLog(capture_dir / f"session-{session_ts}.jsonl")

    print(f"launch printer bridge | session {session_ts}", flush=True)
    print(f"log file: {log.path}", flush=True)

    separator = build_separator(cfg)

    printer = BLEPrinter(cfg, log)
    print("connecting to target printer over BLE...", flush=True)
    await printer.connect()
    print("ble link up", flush=True)

    loop = asyncio.get_running_loop()

    # UDP multicast HLK
    sk = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sk.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        sk.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)
    except OSError:
        pass
    sk.bind(("0.0.0.0", int(cfg["network"]["hlk_port"])))
    mreq = struct.pack("4sl",
                       socket.inet_aton(cfg["network"]["hlk_group"]),
                       socket.INADDR_ANY)
    sk.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, mreq)
    sk.setblocking(False)
    udp_transport, _ = await loop.create_datagram_endpoint(
        lambda: HLKResponder(log, cfg["network"]["hlk_reply"].encode()),
        sock=sk)
    print(f"udp hlk responder on {cfg['network']['hlk_group']}:"
          f"{cfg['network']['hlk_port']}", flush=True)

    # HTTP server
    http_server = await asyncio.start_server(
        lambda r, w: handle_http(r, w, cfg, log),
        host="0.0.0.0", port=int(cfg["http"]["port"]))
    print(f"http server on :{cfg['http']['port']}", flush=True)

    # TCP print server
    print_server = await asyncio.start_server(
        lambda r, w: handle_print(r, w, printer, cfg, log,
                                  separator, capture_dir, session_ts),
        host="0.0.0.0", port=int(cfg["network"]["print_port"]))
    print(f"tcp print server on :{cfg['network']['print_port']}", flush=True)
    print(flush=True)
    print("ready. point the X-431 app's printer wizard at this host.",
          flush=True)

    try:
        async with print_server, http_server:
            await print_server.serve_forever()
    finally:
        udp_transport.close()
        await printer.close()


def main() -> None:
    parser = argparse.ArgumentParser(
        description="Bridge X-431 LAUNCH printer protocol to a BLE thermal printer")
    parser.add_argument("-c", "--config", default="config.yaml",
                        help="path to YAML config (default: config.yaml)")
    parser.add_argument("--scan", action="store_true",
                        help="list nearby BLE peripherals and exit")
    args = parser.parse_args()

    if args.scan:
        asyncio.run(scan_and_exit())
        return

    cfg = load_config(pathlib.Path(args.config))
    try:
        asyncio.run(run(cfg))
    except KeyboardInterrupt:
        print("\nstopped.", flush=True)


if __name__ == "__main__":
    main()
