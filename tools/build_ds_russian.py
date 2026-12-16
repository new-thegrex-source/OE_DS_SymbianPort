#!/usr/bin/env python3
"""Add DS RU_V6 localized strings to the BREW UI archive. Neither input ROM is changed."""
from pathlib import Path
import argparse
import io
import os
import re
import tempfile
import zipfile

from build_ds_audio import files
from build_russian import ROOT, encode

# RU_V6 shares some Latin letterforms with Cyrillic. The remaining forms
# occupy the cartridge font's accented and special character cells.
LETTERS = dict(zip(b"ABCEHKMOPTXYacekopxy", "АВСЕНКМОРТХУасекорху"))
LETTERS.update(enumerate("бвгдёжзийлмнптфцчшщъыьэюяБГДдЖ", 192))
LETTERS.update(zip(b"}~\x60<>$G]^bgjqz{[@s", "ЛПИЬЭЯ-ЫЗФЦЧШЩЙЪЮО"))
LETTERS[127] = "..."
# Miniature DS button captions use a separate set of letterforms.
CAPTIONS = {
    "CodeStrings": {40: "Пропустить", 45: "Войти", 46: "Назад", 47: "Далее", 48: "Продолжить"},
    "MenuStrings": {19: "Помощь", 21: "Назад", 52: "Загрузить", 55: "Назад",
                    226: "Далее", 227: "Войти", 228: "Пропустить", 236: "Далее", 239: "Закрыть"},
}

def unpack(data):
    if data[0] != 16:
        raise ValueError("Expected Nintendo LZ10")
    size = int.from_bytes(data[1:4], "little")
    if not 0 < size < 65536:
        raise ValueError("Invalid DS string group size")
    out = bytearray()
    src = iter(data[4:])
    while len(out) < size:
        flags = next(src)
        for mask in (128, 64, 32, 16, 8, 4, 2, 1):
            if flags & mask:
                a, b = next(src), next(src)
                distance = 1 + 256 * (a & 15) + b
                if distance > len(out):
                    raise ValueError("Invalid back-reference")
                for _ in range(3 + (a >> 4)):
                    out.append(out[-distance])
            else:
                out.append(next(src))
            if len(out) >= size:
                break
    if len(out) != size or out[-1]:
        raise ValueError("Truncated string table")
    return bytes(out[:-1]).split(b"\0")

def decode(group, i, data):
    if i in CAPTIONS.get(group, {}):
        return CAPTIONS[group][i]
    data = data.replace(b"GG", b"-").replace(b"\\n", b"|").replace(b"\\%", b"%")
    # The single unused status legend references DS-specific pictograms.
    if group == "MenuStrings" and i == 307:
        data = bytes(c for c in data if c != 34 and not 0xb3 <= c <= 0xbe)
    result = "".join(LETTERS.get(c, chr(c)) for c in data)
    return result.replace("SТАRТ", "START").replace("SЕLЕСТ", "SELECT").replace("FРS", "FPS")

def build(original, translated, base, output):
    en = files(original.read_bytes(), all_files=True)
    ru = files(translated.read_bytes(), all_files=True)
    tables = {}
    count = 0
    for name in sorted(k for k in en if k.startswith("strings/English/") and k.endswith(".bin.lz")):
        group = Path(name).name[:-7]
        expected, localized = unpack(en[name]), unpack(ru[name])
        if len(expected) != len(localized):
            raise ValueError(f"{group} has different string counts")
        block = bytearray()
        for i, (src, dst) in enumerate(zip(expected, localized)):
            value = encode(decode(group, i, dst))
            if (bool(src) != bool(value) or
                (src.isdigit() and src != value) or
                re.findall(rb"%[1-9]|[\x81-\x84]", value) != re.findall(rb"%[1-9]|[\x81-\x84]", src) or
                any(c > 0xbf for c in value)):
                raise ValueError(f"Unexpected control code or rune sequence in {group}[{i}]")
            block.extend(value + b"\0")
        count += len(expected)
        tables["ds/" + group + ".bin"] = bytes(block)
    if len(tables) != 19:
        raise ValueError("Missing DS translation tables")
    result = io.BytesIO()
    with zipfile.ZipFile(base) as old, zipfile.ZipFile(result, "w") as new:
        for entry in old.infolist():
            if not entry.filename.startswith("ds/"):
                new.writestr(entry, old.read(entry))
        for key, block in tables.items():
            new.writestr(zipfile.ZipInfo(key), block, zipfile.ZIP_DEFLATED, 9)
    with zipfile.ZipFile(result) as check:
        if check.testzip() or any(check.read(k) != v for k, v in tables.items()):
            raise ValueError("Localization verification failed")
    output.parent.mkdir(exist_ok=True, parents=True)
    with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as tmp:
        tmp.write(result.getvalue())
    try:
        os.replace(tmp.name, output)
    finally:
        Path(tmp.name).unlink(missing_ok=True)
    print(f"{output}: {count} DS strings in {len(tables)} groups plus the BREW interface")

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("translated_rom", type=Path)
    parser.add_argument("--rom", type=Path, default=ROOT / "gamedata/rom.nds")
    parser.add_argument("--base", type=Path, default=ROOT / "build/brew/russian.zip")
    parser.add_argument("--output", type=Path, default=ROOT / "Internal/oeds/russian.zip")
    args = parser.parse_args()
    if args.output.resolve() in (args.rom.resolve(), args.translated_rom.resolve()):
        parser.error("Choose a separate output archive")
    build(args.rom, args.translated_rom, args.base, args.output)
