#!/usr/bin/env python3
"""Print eight sample blocks on the BLE target printer, each preceded by a
different ESC/POS density-control opcode. After running, look at the tape
to decide which command (if any) actually darkens the output. Useful when
calibrating an unfamiliar thermal printer.

Usage:  python scripts/density-test.py [-c ../config.yaml]
"""
from __future__ import annotations

import argparse
import asyncio
import pathlib
import sys

import yaml
from bleak import BleakClient, BleakScanner

# Same payload as the bridge's separator, drawn at default density.
BAR = (b"\x1d\x76\x30\x00\x30\x00\x02\x00"
       + b"\xff" * 96
       + b"\x1b\x4a\x10")

INIT  = b"\x1b\x40"
RESET = b"\x1b\x21\x00\x1b\x47\x00"
LF    = b"\n"

TESTS = [
    ("baseline (no command)",         b"",                              b""),
    ("ESC ! 0x08 emphasized",         b"\x1b\x21\x08",                  b"\x1b\x21\x00"),
    ("ESC G 1 double-strike",         b"\x1b\x47\x01",                  b"\x1b\x47\x00"),
    ("ESC | 9 darkness",              b"\x1b\x7c\x09",                  b"\x1b\x7c\x05"),
    ("DC2 # 9 HPRT density",          b"\x12\x23\x09",                  b"\x12\x23\x05"),
    ("GS ( K density-by-class",       b"\x1d\x28\x4b\x02\x00\x32\x09",  b""),
    ("GS ( L 31 35 density",          b"\x1d\x28\x4c\x06\x00\x30\x49\x4f\x52\x09\x32", b""),
    ("ESC ! 0x18 emphasized+strike",  b"\x1b\x21\x18",                  b"\x1b\x21\x00"),
]


async def write_chunked(client: BleakClient, write_uuid: str,
                        data: bytes, chunk: int, pacing: float) -> None:
    offset = 0
    while offset < len(data):
        block = data[offset:offset + chunk]
        await client.write_gatt_char(write_uuid, block, response=False)
        offset += len(block)
        await asyncio.sleep(pacing)


async def main(config_path: pathlib.Path) -> None:
    cfg = yaml.safe_load(open(config_path))
    address    = cfg["printer"]["address"]
    write_uuid = cfg["printer"]["write_uuid"]
    chunk      = int(cfg["printer"]["chunk_size"])
    pacing     = float(cfg["printer"]["pacing_ms"]) / 1000.0

    print(f"connecting to {address}")
    devs = await BleakScanner.discover(timeout=8.0)
    target = next((d for d in devs
                   if d.address == address
                   or (d.name and "MPT" in d.name.upper())), None)
    if target is None:
        print("printer not found in BLE scan")
        sys.exit(1)

    async with BleakClient(target, timeout=20.0) as c:
        print(f"connected: {c.is_connected}")
        await write_chunked(c, write_uuid, INIT, chunk, pacing)
        await asyncio.sleep(0.2)

        for i, (label, set_cmd, clear_cmd) in enumerate(TESTS, 1):
            print(f"  block {i}: {label}")
            await write_chunked(c, write_uuid,
                                f"{i}) {label}\n".encode(), chunk, pacing)
            if set_cmd:
                await write_chunked(c, write_uuid, set_cmd, chunk, pacing)
            await write_chunked(c, write_uuid, BAR, chunk, pacing)
            await write_chunked(c, write_uuid,
                                clear_cmd or RESET, chunk, pacing)
            await write_chunked(c, write_uuid, b"\n\n", chunk, pacing)

        # final paper feed
        await write_chunked(c, write_uuid, b"\x1b\x4a\x60", chunk, pacing)

    print("done. read the tape and pick the cleanest, darkest sample.")


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("-c", "--config", default="../config.yaml")
    args = p.parse_args()
    asyncio.run(main(pathlib.Path(args.config)))
