#!/usr/bin/env python3
"""Read the two indexed ARM9 tables from a local YOEE dump before compiling."""

import argparse
from pathlib import Path
import struct
import zlib

ROOT = Path(__file__).resolve().parents[1]
LAYOUTS = (
    ("dsAttacks", 0x6F138, "<9B", 0x5A078D85),
    ("dsMonsterSounds", 0x6F35C, "<12H", 0x393D916C),
)


def generate(rom, output):
    output.mkdir(exist_ok=True, parents=True)
    with rom.open("rb") as source:
        source.seek(12)
        if source.read(4) != b"YOEE":
            raise ValueError("This port uses the US cartridge (YOEE)")
        for name, pos, fmt, crc in LAYOUTS:
            source.seek(pos)
            raw = source.read(22 * struct.calcsize(fmt))
            if zlib.crc32(raw) != crc:
                raise ValueError(f"{name} does not match the supported ROM")
            rows = ["\t{ " + ", ".join(map(str, row)) + " },\n"
                    for row in struct.iter_unpack(fmt, raw)]
            contents = "".join(rows).encode("ascii")
            path = output / (name + ".inc")
            if not path.is_file() or path.read_bytes() != contents:
                path.write_bytes(contents)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rom", type=Path, default=ROOT / "gamedata/rom.nds")
    parser.add_argument("--output", type=Path, default=ROOT / "build")
    options = parser.parse_args()
    generate(options.rom, options.output)
