#!/usr/bin/env python3
"""Render a captured ESC/POS print job as ASCII art for inspection.

Reads a binary file containing the byte stream that was forwarded to the
printer (captures/print-*.bin) and prints a side-by-side ASCII view of
each 24-dot raster band, plus an indication of the inserted separator
where the bridge replaced the HLK sentinel.

Usage:  python scripts/render-preview.py path/to/capture.bin
"""
from __future__ import annotations

import sys
import pathlib


def render_band(raster: bytes, width_dots: int) -> list[str]:
    """ESC * m=0x21: 24-dot single density. 3 bytes per dot column,
    top byte first, MSB at top."""
    rows = []
    for r in range(24):
        line = []
        for col in range(width_dots):
            triplet = raster[col * 3:col * 3 + 3]
            if len(triplet) < 3:
                line.append(" ")
                continue
            byte_idx = r // 8
            bit_idx  = 7 - (r % 8)
            line.append("#" if (triplet[byte_idx] >> bit_idx) & 1 else " ")
        rows.append("".join(line))
    return rows


def main(path: pathlib.Path) -> None:
    data = path.read_bytes()
    print(f"file: {path}  size: {len(data)} bytes\n")

    i = 0
    band_n = 0
    while i < len(data):
        if i + 1 < len(data) and data[i] == 0x1b and data[i+1] == 0x33:
            i += 3
            continue
        if i + 2 < len(data) and data[i] == 0x1b and data[i+1] == 0x4a:
            n = data[i+2]
            if n > 0:
                print(f"  [feed {n} dots / ~{n/8:.1f} mm]")
            i += 3
            continue
        if (i + 4 < len(data)
                and data[i] == 0x1b and data[i+1] == 0x2a and data[i+2] == 0x21):
            nL, nH = data[i+3], data[i+4]
            width = nL | (nH << 8)
            band_bytes = width * 3
            raster = data[i+5:i+5+band_bytes]
            i += 5 + band_bytes
            band_n += 1
            print(f"\n[band #{band_n}  {width}x24 dots]")
            for line in render_band(raster, width):
                print(f"  {line}")
            continue
        if i + 2 < len(data) and data[i] == 0x1d and data[i+1] == 0x72:
            print(f"  [GS r 0x{data[i+2]:02x} status query]")
            i += 3
            continue
        if i + 2 < len(data) and data[i] == 0x1d and data[i+1] == 0x7a:
            print(f"  [GS z 0x{data[i+2]:02x} sentinel - "
                  "replaced by separator on the bridge]")
            i += 3
            continue
        i += 1

    print(f"\ntotal bands: {band_n}")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(1)
    main(pathlib.Path(sys.argv[1]))
