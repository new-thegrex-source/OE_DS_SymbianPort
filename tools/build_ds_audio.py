"""Add all 292 DS samples to an OE BREW sound archive for Symbian.

Usage: python tools/build_ds_audio.py ROM.nds BREW-sound.zip [output.zip]
Python 3, standard library only. Use re/tools/make_sound.py to prepare the
BREW archive first. Re-running on the combined archive replaces only the DS
entries. Each DS WAV uses 10000 + its physical sample ID. The mixer selects
the sample variant and applies the logical cue's volume at playback.
"""
import argparse
import array
import copy
import functools
import io
import math
import os
from pathlib import Path
import struct
import sys
import tempfile
import wave
import zipfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
OUT_RATE = 8000
BASE_ID = 10000
BREW_COUNT = 126
DS_COUNT = 292


def files(rom, all_files=False):
    """NitroFS files used by the converter, without extracting anything."""
    if len(rom) < 0x60 or rom[12:16] != b"YOEE":
        raise ValueError("Expected the USA Orcs & Elves DS ROM (YOEE)")
    fnt, fsize, fat, asize = struct.unpack_from("<4I", rom, 0x40)
    if fnt + fsize > len(rom) or fat + asize > len(rom) or asize % 8:
        raise ValueError("Invalid NitroFS bounds")
    result = {}
    seen = set()

    def visit(folder, base):
        if folder in seen or folder * 8 + 8 > fsize or len(base) > 256:
            raise ValueError("Invalid NitroFS directory")
        seen.add(folder)
        pos, first = struct.unpack_from("<IH", rom, fnt + folder * 8)
        pos += fnt
        while pos < fnt + fsize:
            tag = rom[pos]
            pos += 1
            if not tag:
                return
            end = pos + (tag & 127)
            if end + (2 if tag & 128 else 0) > fnt + fsize:
                raise ValueError("Truncated NitroFS filename")
            path = base + rom[pos:end].decode("ascii")
            pos = end
            if tag & 128:
                child, = struct.unpack_from("<H", rom, pos)
                pos += 2
                visit(child & 4095, path + "/")
            else:
                if (first + 1) * 8 > asize:
                    raise ValueError("Missing NitroFS entry")
                a, b = struct.unpack_from("<II", rom, fat + first * 8)
                first += 1
                if a > b or b > len(rom):
                    raise ValueError("Invalid NitroFS file range")
                if all_files or path in ("sounds/headers.bin", "sounds/data.bin") or (
                        path.startswith("maps/") and path.endswith(".bsp")):
                    result[path] = memoryview(rom)[a:b]
        raise ValueError("Unterminated NitroFS directory")

    visit(0, "")
    return result


def map_cues(bsp):
    """Skip DS v7 nodes, lines, sprites, emitters and events to the commands."""
    if len(bsp) < 27 or bsp[0] != 7:
        raise ValueError("Expected DS BSP version 7")
    pos = 25

    def read(fmt):
        nonlocal pos
        size = struct.calcsize(fmt)
        if pos + size > len(bsp):
            raise ValueError("Truncated BSP section")
        values = struct.unpack_from(fmt, bsp, pos)
        pos += size
        return values

    for _ in range(2):
        count, = read("<H")
        pos += 10 * count
    small, large = read("<HH")
    pos += 6 * small + 7 * large
    count, = read("<I")
    pos += 8 * count
    count, = read("<H")
    pos += 6 * count
    commands, = read("<H")
    if pos + 9 * commands + 512 > len(bsp):
        raise ValueError("Truncated BSP command list")
    for _ in range(commands):
        op, arg, flags = read("<BII")
        if op == 0x2a:
            yield arg & 65535


def _script_ids(resources):
    maps = [buf for key, buf in resources.items() if key.endswith(".bsp")]
    cues = sorted({cue for bsp in maps for cue in map_cues(bsp)})
    if len(maps) != 14 or len(cues) != 65:
        raise ValueError("Unexpected map or EV_PLAYSOUND count")
    return cues


def script_ids(rom):
    """Return unique raw DS sound IDs for validation of an installer."""
    return _script_ids(files(rom))


# Nitro hardware ADPCM (IMA, low nibble first). One initial decoder state per
# sample stream, independent of the game's 16 KiB cartridge cache boundaries.
STEPS = (
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31,
    34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
    157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544,
    598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707,
    1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
    5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635,
    13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
)
INDEX = (-1, -1, -1, -1, 2, 4, 6, 8)


def transition(index, value):
    step = STEPS[index]
    delta = (step >> 3) + ((step >> 2) if value & 1 else 0)
    delta += ((step >> 1) if value & 2 else 0) + (step if value & 4 else 0)
    return (-delta if value & 8 else delta), min(88, max(0, index + INDEX[value & 7]))


IMA = [[transition(i, code) for code in range(16)] for i in range(len(STEPS))]


def decode(data):
    sample, index = struct.unpack_from("<hH", data)
    if index > 88:
        raise ValueError("Invalid DS ADPCM state")
    out = array.array("h")
    for byte in data[4:]:
        for code in (byte & 15, byte >> 4):
            delta, index = IMA[index][code]
            sample += delta
            if sample > 32767:
                sample = 32767
            elif sample < -32767:
                sample = -32767
            out.append(sample)
    return out


@functools.lru_cache(maxsize=3)
def filter_table(rate):
    """Polyphase low-pass filter to suppress aliasing on the 8 kHz mixer."""
    divisor = math.gcd(rate, OUT_RATE)
    up = OUT_RATE // divisor
    down = rate // divisor
    radius = 16
    cutoff = 0.94 * up / down
    bank = []
    for phase in range(up):
        weights = []
        for j in range(1-radius, radius+1):
            t = math.pi * (j - phase / up)
            sinc = math.sin(cutoff * t) / t if t else cutoff
            window = 0.42 + 0.5 * math.cos(t/radius) + 0.08 * math.cos(2*t/radius)
            weights.append(sinc * window)
        scale = 1.0 / sum(weights)
        bank.append(tuple(v * scale for v in weights))
    return bank, down, up, radius


def convert(pcm, rate):
    if rate == OUT_RATE:
        return pcm
    bank, down, up, radius = filter_table(rate)
    frames = (len(pcm) * up + down//2) // down
    samples = [0] * (radius-1) + pcm.tolist() + [0] * radius
    out = array.array("h")
    for i in range(frames):
        pos, phase = divmod(i * down, up)
        value = sum(map(float.__mul__, bank[phase], samples[pos:pos+2*radius]))
        out.append(min(32767, max(-32768, round(value))))
    return out


def wav_bytes(pcm):
    if sys.byteorder == "big":
        pcm.byteswap()
    out = io.BytesIO()
    with wave.open(out, "wb") as w:
        w.setparams((1, 2, OUT_RATE, len(pcm), "NONE", "not compressed"))
        w.writeframes(pcm.tobytes())
    return out.getvalue()


def extract(resources):
    # ARM9 0x02052bcc selects a physical record, reads adjacent end offsets
    # and plays that whole range using timing from the same record.
    h = resources["sounds/headers.bin"]
    data = resources["sounds/data.bin"]
    if (zlib.crc32(h), zlib.crc32(data)) != (0xf50b00e9, 0x215bab1b):
        raise ValueError("Unsupported or damaged DS sound bank")
    count, = struct.unpack_from("<I", h)
    if count != DS_COUNT or len(h) != 4 + 24 * count:
        raise ValueError("Invalid DS sound header table")
    pos = 0
    for i in range(count):
        off = 4 + i * 24
        flags, volume, last, *variants = struct.unpack_from("<IBB4H", h, off)
        rate, end = struct.unpack_from("<II", h, off + 16)
        if end > len(data) or end <= pos + 4 or end % 4 or rate not in (8000, 11025, 16000):
            raise ValueError(f"Bad DS sound record {i}")
        if volume > 128 or max(variants[:1 + (flags >> 30)]) >= count:
            raise ValueError(f"Invalid volume or DS sound variant {i}")
        yield i, wav_bytes(convert(decode(data[pos:end]), rate))
        pos = end
    if pos != len(data):
        raise ValueError("Truncated DS sound bank")


def build(rom, base, output):
    if output.resolve() == rom.resolve():
        raise ValueError("The output must be separate from the DS ROM")
    resources = files(rom.read_bytes())
    cues = _script_ids(resources)
    if max(cues) >= DS_COUNT:
        raise ValueError("Out-of-range EV_PLAYSOUND cue")
    archive = io.BytesIO()
    ds_names = {f"{BASE_ID + i}.wav" for i in range(DS_COUNT)}
    with zipfile.ZipFile(base) as old, zipfile.ZipFile(archive, "w") as z:
        original = [n for n in old.namelist() if n not in ds_names]
        if (len(original) != BREW_COUNT or len(set(original)) != BREW_COUNT or
                any(not n.endswith(".wav") or not n[:-4].isdigit() or
                    int(n[:-4]) >= BASE_ID for n in original)):
            raise ValueError("Expected an OE sound.zip containing 126 BREW WAVs")
        for name in original:
            z.writestr(copy.copy(old.getinfo(name)), old.read(name))
        for cue, wav in extract(resources):
            z.writestr(zipfile.ZipInfo(f"{BASE_ID + cue}.wav"), wav, zipfile.ZIP_STORED)
    with zipfile.ZipFile(archive) as z:
        if set(z.namelist()) != set(original) | ds_names or z.testzip() is not None:
            raise ValueError("Invalid merged sound archive")
        for name in z.namelist():
            with wave.open(io.BytesIO(z.read(name)), "rb") as wav:
                if wav.getparams()[:3] != (1, 2, OUT_RATE) or not wav.getnframes():
                    raise ValueError(f"Invalid PCM output for {name}")
    output.parent.mkdir(exist_ok=True, parents=True)
    # Never truncate the previous archive if conversion or validation fails.
    with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as tmp:
        tmp.write(archive.getvalue())
    try:
        os.replace(tmp.name, output)
    finally:
        if os.path.exists(tmp.name):
            os.unlink(tmp.name)
    print(f"{output}: {BREW_COUNT} BREW + {DS_COUNT} DS WAVs, {len(cues)} script cues, "
          f"{output.stat().st_size} bytes")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom", type=Path)
    parser.add_argument("base", type=Path)
    parser.add_argument("output", nargs="?", type=Path,
                        default=ROOT / "Internal/oeds/sound.zip")
    args = parser.parse_args()
    build(args.rom, args.base, args.output)
