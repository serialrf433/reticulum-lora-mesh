#!/usr/bin/env python3
"""One file for a whole ESP32 board, to flash at address 0x0:

    esptool write-flash 0x0 <board>-full.bin

Joins the files the web installer writes one by one, at the addresses its manifest gives, with
0xFF (empty flash) between them. It ends where the application ends, so a node's settings, which
lie behind it, stay. Its Bluetooth pairings (nvs, at 0x9000) are blanked.

    python3 scripts/full_image.py <board>.manifest.json <out.bin>
"""
import json, os, sys


def join(parts):
    """[(offset, bytes)] -> one image from address 0. Raises ValueError when two overlap."""
    out = bytearray()
    for at, data in sorted(parts):
        if at < len(out):
            raise ValueError(f"the file for {at:#x} starts inside the one before it, which ends at {len(out):#x}")
        out += b"\xff" * (at - len(out)) + data
    return bytes(out)


def main(manifest, out):
    with open(manifest) as f:
        parts = json.load(f)["builds"][0]["parts"]
    here = os.path.dirname(manifest)
    image = join([(p["offset"], open(os.path.join(here, p["path"]), "rb").read()) for p in parts])
    with open(out, "wb") as f:
        f.write(image)
    print(f"{out}: {len(image)} bytes")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(*sys.argv[1:])
