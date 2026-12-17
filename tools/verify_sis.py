"""Validate a full OE DS SISX or a one-file Symbian partial upgrade.
Run with OpenSSL on PATH (or set OPENSSL) for independent DSA verification.
"""
import binascii
import hashlib
import io
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
import zipfile
import wave

ROOT = Path(__file__).resolve().parents[1]
SIS = ROOT / "sis"


def fields(buf, array=False):
    pos = 0
    if array:
        kind, = struct.unpack_from("<I", buf)
        pos = 4
    while pos < len(buf):
        off = pos
        if not array:
            kind, = struct.unpack_from("<I", buf, pos)
            pos += 4
        size, = struct.unpack_from("<I", buf, pos)
        pos += 4
        end = pos + size
        pos = (end + 3) & ~3
        if pos > len(buf):
            raise ValueError(f"Oversized SIS field at {off}")
        yield kind, (buf[off:pos], buf[end-size:end], off)


def child(buf, kind):
    return dict(fields(buf))[kind][1]


def decompress(blob):
    method, size = struct.unpack_from("<IQ", blob)
    raw = blob[12:] if method == 0 else zlib.decompress(blob[12:])
    if len(raw) != size:
        raise ValueError("Invalid SIS compressed field")
    return raw


def verify_executable(payloads):
    exe = payloads["!:\\sys\\bin\\oeds.exe"]
    if struct.unpack_from("<3I", exe) != (0x1000007A, 0x100039CE, 0xE0D5E003):
        raise ValueError("Unexpected OEDS application UID")
    # Check the shipped E32ImageHeader, even if ABLD reused an old binary.
    stack, = struct.unpack_from("<i", exe, 0x40)
    if exe[16:20] != b"EPOC" or not 0 < stack <= 0x14000:
        raise ValueError(f"Invalid S60 3rd FP1 executable or stack size ({stack} bytes, max 81920)")
    print(f"OEDS E32 stack validated: {stack} bytes.")


def verify_game_data(payloads):
    """Check all game assets in the signed container, not just filenames."""
    game = "!:\\data\\oeds\\"
    bar = payloads[game + "orcsandelves.bar"]
    mod = payloads[game + "orcsandelves.mod"]
    if (zlib.crc32(bar), zlib.crc32(mod)) != (0x063544A5, 0xAC062B45):
        raise ValueError("This port uses OE BREW build 1049")
    rom = payloads[game+"rom.nds"]
    if len(rom)!=16777216 or hashlib.sha256(rom).hexdigest()!="0e495c91cc3689d583c73a0fdf6c11cc395bb4d367acee261680e20504c98f01":
        raise ValueError("Unexpected DS cartridge")
    # OE1 audio IDs are not consecutive. Derive the names from the BAR directory.
    count, directory = struct.unpack_from("<HI", bar, 6)
    table, = struct.unpack_from("<I", bar, 16)
    expected = set()
    for i in range(count):
        kind, first, span, index = struct.unpack_from("<4H", bar, directory + i * 8)
        if kind != 6:
            continue
        for j in range(span + 1):
            start, = struct.unpack_from("<I", bar, table + 4*(index+j))
            length, = struct.unpack_from("<H", bar, start)
            if bar.startswith(b"cmid", start + length):
                expected.add(f"{first + j}.wav")
    expected.update(f"{i}.wav" for i in range(10000, 10292))
    with zipfile.ZipFile(io.BytesIO(payloads[game + "sound.zip"])) as sounds:
        if set(sounds.namelist()) != expected or len(sounds.namelist()) != 418:
            raise ValueError("Missing or duplicate sound resources")
        for name in expected:
            with wave.open(io.BytesIO(sounds.read(name)), "rb") as wav:
                if wav.getparams()[:3] != (1, 2, 8000) or not wav.getnframes():
                    raise ValueError(f"Incorrect PCM format in {name}")
                if len(wav.readframes(wav.getnframes())) != wav.getnframes() * 2:
                    raise ValueError(f"Incomplete WAV in {name}")
    with zipfile.ZipFile(io.BytesIO(payloads[game + "russian.zip"])) as ru:
        if not ru.read("labels.bin").startswith(b"OER1"):
            raise ValueError("Invalid language labels")
        strings, = struct.unpack_from("<I", ru.read("strings.bin"))
        if strings < 1000:
            raise ValueError("Missing Russian strings")
        ds_tables = [n for n in ru.namelist() if n.startswith("ds/") and n.endswith(".bin")]
        if len(set(ds_tables)) != 19 or sum(ru.read(n).count(b"\0") for n in ds_tables) != 1689:
            raise ValueError("Missing or incomplete translated DS tables")
        for name, dims in [("Font.bmp", (144, 120)), ("Font_LG.bmp", (208, 170)),
                           ("intro.bmp", (176, 704)), ("ending.bmp", (176, 880))]:
            if struct.unpack_from("<ii", ru.read(name), 18) != dims:
                raise ValueError(f"Incorrect BMP dimensions in {name}")
    print(f"OEDS YOEE + OE 1049, {len(expected)} PCM tracks, {strings} BREW + 1689 DS strings, both fonts and nine story pages verified.")


def verify(package):
    raw = package.read_bytes()
    uid1, uid2, uid3, check = struct.unpack_from("<4I", raw)
    crc = binascii.crc_hqx
    if (uid1, uid2, uid3) != (0x10201A7A, 0, 0xE0D5E003) or check != crc(raw[0:12:2], 0) | (crc(raw[1:12:2], 0) << 16):
        raise ValueError("Invalid SIS UID")
    parts = dict(fields(child(raw[16:], 12)))
    for kind, checksum in [(3, 34), (30, 35)]:
        if crc(parts[kind][0], 0) != int.from_bytes(parts[checksum][1], "little"):
            raise ValueError(f"Bad CRC for field {kind}")
    control = child(decompress(parts[3][1]), 13)
    _, chain, boundary = dict(fields(control))[39]
    signed = control[:boundary]
    cert = child(child(chain, 22), 37)
    sig = child(child(chain, 2)[8:], 37)
    # SignSIS pads short DER DSA signatures to a multiple of four.
    sig = sig[:2 + sig[1]]
    openssl = os.environ.get("OPENSSL") or shutil.which("openssl")
    if openssl:
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp)
            (path / "cert.der").write_bytes(cert)
            (path / "signature.der").write_bytes(sig)
            (path / "payload").write_bytes(signed)
            subprocess.run([openssl, "x509", "-inform", "DER", "-in", "cert.der", "-noout",
                            "-pubkey", "-out", "pubkey.pem"], cwd=temp, check=True)
            subprocess.run([openssl, "dgst", "-sha1", "-verify", "pubkey.pem",
                            "-signature", "signature.der", "payload"], cwd=temp, check=True)
    else:
        print("OpenSSL unavailable. Skipped independent signature check.")
    info = child(control, 14)
    if info[-2] not in (0, 2) or child(info[:-2], 9) != struct.pack("<I", uid3):
        raise ValueError("Unexpected installation type or controller UID")
    patch = info[-2] == 2
    version = struct.unpack("<iii", child(info[:-2], 4))
    if patch and (version != (1, 0, 2) or child(info[:-2], 1).decode("utf-16le") != "Orcs & Elves DS"):
        raise ValueError("Wrong upgrade version or vendor")
    manifest = SIS / ("oeds_patch.pkg" if patch else "oeds.pkg")
    paths = re.findall(r'^"(.+?)"-"(.+?)"', manifest.read_text(), re.M)
    units = list(fields(child(parts[30][1], 2), array=True))
    files = list(fields(child(units[0][1][1], 2), array=True))
    if len(units) != 1 or len(files) != len(paths) or len(files) != (1 if patch else 10):
        raise ValueError("Unexpected installation manifest")
    payloads = {}
    for (_, (_, data, _)), (source, target) in zip(files, paths):
        payload = decompress(child(data, 3))
        if (payload != (SIS / source.replace("\\", "/")).read_bytes()
                or hashlib.sha1(payload).digest() not in signed
                or target.encode("utf-16le") not in signed):
            raise ValueError(f"Payload mismatch: {source}")
        payloads[target] = payload
    verify_executable(payloads)
    if patch:
        if set(payloads) != {r"!:\sys\bin\oeds.exe"}:
            raise ValueError("A partial upgrade may only replace the executable")
        print("Verified TYPE=PU, OEDS 1.0.2. Only sys/bin/oeds.exe will be replaced.")
    else:
        verify_game_data(payloads)
    print(f"SIS UIDs, both CRCs and {len(files)} payload(s) match the project and signed controller.")


if __name__ == "__main__":
    verify(Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "Internal/OEDS.sisx")
