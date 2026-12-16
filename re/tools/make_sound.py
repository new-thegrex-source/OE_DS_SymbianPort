#!/usr/bin/env python3
"""Build a Symbian Orcs & Elves sound.zip with Python 3 and PyAV (pip install av).

Run python re/tools/make_sound.py [input.bar] [output.zip] from any directory.
Each file is named after its original BREW resource ID (for example 5500.wav).
The game accepts mono 16-bit PCM, 8000 Hz.
"""

import argparse
import array
from ctypes import c_float
import io
from pathlib import Path
import struct
import wave
import zipfile
import zlib

try:
    import av
except ImportError:
    raise SystemExit("Install PyAV first with python -m pip install av") from None


ROOT = Path(__file__).resolve().parents[2]
SOUND_COUNT = 126
# Bytes including the QCELP rate byte (see src/pmd.c).
PACKET_LENGTH = {0: 1, 0x0E: 1, 1: 4, 2: 8, 5: 8, 3: 17, 4: 35}


def resources(bar):
    # Same supported OE build 1049 as src/bar.h.
    if len(bar) != 2099797 or zlib.crc32(bar) != 0x063544A5:
        raise ValueError("Unsupported or damaged orcsandelves.bar")
    count, directory = struct.unpack_from("<HI", bar, 6)
    table, _, end = struct.unpack_from("<III", bar, 16)
    offsets = [offset for offset, in struct.iter_unpack("<I", bar[table:end])]
    offsets.append(len(bar))
    for k in range(count):
        kind, first, span, index = struct.unpack_from("<4H", bar, directory + 8*k)
        if kind != 6:
            continue
        for j in range(span + 1):
            start, end = offsets[index+j:index+j+2]
            header, = struct.unpack_from("<H", bar, start)
            data = bar[start+header:end]
            # OE1 interleaves raw CMF audio with other resource types.
            if data.startswith(b"cmid"):
                yield first+j, data


def track(cmf):
    """Read the wave events and per-track volume as in the desktop decoder."""
    if cmf[:4] != b"cmid":
        raise ValueError("Missing CMF header")
    p = cmf.index(b"trac", 8) + 8
    end = p + struct.unpack_from(">I", cmf, p-4)[0]
    volume = 63
    packets = []
    while p < end:
        p += 1  # delta
        if cmf[p] != 0xFF:
            p += 3  # note, gate and velocity
            continue
        command = cmf[p+1]
        p += 2
        if command == 0xDF:
            break
        if 0xF1 <= command <= 0xF4:
            length, = struct.unpack_from(">H", cmf, p)
            p += 2
            limit = p + length
            if command == 0xF1:
                if length < 7 or cmf[p:p+2] != b"\x00D" or limit > end:
                    raise ValueError("Invalid CMF wave event")
                p += 7  # codec, total and sequence
                while p < limit:
                    size = PACKET_LENGTH[cmf[p]]
                    if p + size > limit:
                        raise ValueError("Truncated QCELP packet")
                    packets.append(cmf[p:p+size])
                    p += size
            p = limit
        else:
            if command == 0xE8:
                volume = cmf[p] & 63
            p += 1
    return packets, volume


def wav_bytes(cmf):
    packets, volume = track(cmf)
    codec = av.CodecContext.create("qcelp", "r")
    pcm = array.array("h")
    for packet in packets + [None]:
        for frame in codec.decode(av.Packet(packet) if packet else None):
            if (frame.sample_rate, frame.layout.name, frame.format.name) != (8000, "mono", "flt"):
                raise ValueError(f"Unexpected QCELP output: {frame}")
            for sample in memoryview(frame.planes[0]).cast("f")[:frame.samples]:
                # Match the float32 multiplication in Pmd_decode before truncation.
                s = int(c_float(max(-1.0, min(1.0, sample)) * 32767).value)
                pcm.append(int(s * volume / 63))
    if not pcm or len(pcm) != 160 * len(packets):
        raise ValueError("Missing decoded audio")
    out = io.BytesIO()
    with wave.open(out, "wb") as w:
        w.setparams((1, 2, 8000, len(pcm), "NONE", "not compressed"))
        w.writeframes(pcm.tobytes())
    return out.getvalue()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bar", type=Path, nargs="?", default=ROOT / "gamedata/orcsandelves.bar")
    parser.add_argument("output", type=Path, nargs="?", default=ROOT / "build/brew/sound.zip")
    args = parser.parse_args()
    if args.bar.resolve() == args.output.resolve():
        parser.error("Choose a separate output path")
    archive = io.BytesIO()
    # Stored entries allow a phone to fetch an individual track without inflating it.
    with zipfile.ZipFile(archive, "w", zipfile.ZIP_STORED) as z:
        for index, cmf in resources(args.bar.read_bytes()):
            info = zipfile.ZipInfo(f"{index}.wav")
            z.writestr(info, wav_bytes(cmf))
    with zipfile.ZipFile(archive) as z:
        if len(set(z.namelist())) != SOUND_COUNT or z.testzip() is not None:
            raise ValueError("Incomplete sound archive")
    args.output.parent.mkdir(exist_ok=True, parents=True)
    args.output.write_bytes(archive.getvalue())
    print(f"{args.output}: {SOUND_COUNT} WAVs, {args.output.stat().st_size} bytes")


if __name__ == "__main__":
    main()
