"""Convert an OE ru-atlas-v1 localization PK3 to native BREW resources.

Requires Python 3 and Pillow. From the project root:
  python tools/build_russian.py <path-to-ru-RU.localization.pk3>
"""
import argparse
import hashlib
import io
import json
from pathlib import Path
import re
import struct
import zipfile
import zlib

from PIL import Image, ImageFilter

ROOT = Path(__file__).resolve().parents[1]
# ru-atlas-v1 shares Latin lookalikes. Slots 0xc0..0xff are in-line icons.
ALPHABET = "АБВГДЕЁЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯ"
SAME = dict(zip("АВЕКМНОРСТХУаеорсху", "ABEKMHOPCTXYaeopcxy"))
GLYPH = {c: ord(g) for c, g in SAME.items()}
GLYPH.update(zip((c for c in ALPHABET + ALPHABET.lower() if c not in SAME),
                 range(0x91, 0xc0)))
assert len(GLYPH) == 66 and len(set(GLYPH.values())) == 66


def encode(s):
    if "\0" in s:
        raise ValueError("Unexpected NUL in localized text")
    return bytes(GLYPH.get(c, ord(c)) for c in s)


def resource(bar, rid):
    """Read one gzip resource from the verified BREW data."""
    count, directory = struct.unpack_from("<HI", bar, 6)
    table, = struct.unpack_from("<I", bar, 0x10)
    for i in range(count):
        kind, first, span, pos = struct.unpack_from("<4H", bar, directory + i*8)
        if kind == 6 and first <= rid <= first + span:
            pos, = struct.unpack_from("<I", bar, table + 4*(pos + rid - first))
            header, = struct.unpack_from("<H", bar, pos)
            return zlib.decompress(bar[pos + header:], 31)
    raise ValueError(f"Missing BAR resource {rid}")


def map_strings(buf):
    """Skip the fixed-sized records at the start of an original BREW BSP."""
    pos = 39

    def short():
        nonlocal pos
        value, = struct.unpack_from("<H", buf, pos)
        pos += 2
        return value

    yield "name", buf[5:21].split(b"\0")[0]
    for stride in (10, 9):
        count = short()
        pos += count * stride
    small, large = short(), short()
    pos += small * 5 + large * 7
    for stride in (4, 9):
        count = short()
        pos += count * stride
    for i in range(short()):
        n = short()
        yield str(i), buf[pos:pos+n]
        pos += n


def tokens(s):
    return re.findall(r"%[-+0#]*\d*(?:\.\d+)?[hl]*[diuoxXfFeEgGcs%]|[|\x7f-\xff]", s)


def string_table(bar, mod, strings):
    """Sorted (key, absolute offset) pairs followed by NUL-terminated text."""
    rows = {}

    def add(key, rid, data):
        old = data.decode("latin-1")
        new = strings[key]
        if tokens(old) != tokens(new):
            raise ValueError(f"Changed placeholders or layout in {key}")
        if rid in rows:
            raise ValueError(f"Duplicate key {key}")
        rows[rid] = encode(new) + b"\0"

    for key, value in strings.items():
        if re.fullmatch(r"mod\.[a-f0-9]{8}", key):
            off = int(key[4:], 16)
            old = mod[off:mod.index(b"\0", off)]
            if old.decode("latin-1") != value:
                add(key, off, old)
        elif key.startswith("bar.text."):
            rid = int(key.split(".")[2])
            add(key, rid, resource(bar, rid))
    for rid in range(6000, 6011):
        for i, (name, old) in enumerate(map_strings(resource(bar, rid))):
            key = f"map.{rid}.{name}"
            if i >= 256 or (not i and len(strings[key]) > 16):
                raise ValueError(f"Unexpected BSP text size in {key}")
            add(key, 0x40000000 + (rid-6000)*1024 + i, old)

    # Entity names and descriptions come from the supplied DS translation.
    directory = bytearray(struct.pack("<I", len(rows)))
    body = bytearray()
    for rid, text in sorted(rows.items()):
        directory.extend(struct.pack("<II", rid, 4 + 8*len(rows) + len(body)))
        body.extend(text)
    return bytes(directory + body)


def glyph_mask(letter, coverage):
    """Snap subpixel accents and narrow counters to the small font grid."""
    mask = coverage.point(lambda v: 255 if v >= 120 else 0)
    if mask.size != (9, 12):
        return mask
    if letter in "ёЙй":
        # There are only two pixels above the x-height. At 4:1 reduction
        # one of the two dots and the tips of the breve can disappear.
        for x in range(9):
            mask.putpixel((x, 1), 255 if coverage.getpixel((x, 1)) >= 60 else 0)
            if letter == "ё":
                mask.putpixel((x, 2), 0)
    if letter in "Щщ":
        # The middle stroke straddles a pixel boundary. Keep one white
        # column and open up the gap on each side of the stroke.
        for y in range(1 if letter == "Щ" else 3, 7):
            mask.putpixel((3, y), 0)
            mask.putpixel((4, y), 255 if coverage.getpixel((4, y)) >= 60 else 0)
            mask.putpixel((5, y), 0)
    return mask


def font(original, png, w, h):
    """Keep the seven original rows pixel-exact, append 47 Cyrillic cells.

    Reduce only each new glyph's white mask. Restore a native one-pixel
    outline, pure white for in-game recolouring and magenta transparency.
    """
    base = Image.open(io.BytesIO(original)).convert("RGB")
    atlas = Image.open(io.BytesIO(png)).convert("RGBA")
    if base.size != (16*w, 7*h) or atlas.size != (64*w, 40*h):
        raise ValueError("Unexpected OE font metrics")
    out = Image.new("RGB", (w*16, h*10), (255, 0, 255))
    out.paste(base)
    ink = Image.new("L", atlas.size)
    ink.paste(atlas.getchannel("R"), mask=atlas.getchannel("A"))
    for letter, code in GLYPH.items():
        if code < 0x91:
            continue
        row, col = divmod(code - 33, 16)
        x, y = col*w, row*h
        cell = ink.crop((4*x, 4*y, 4*(x+w), 4*(y+h)))
        mask = glyph_mask(letter, cell.resize((w, h), Image.Resampling.BOX))
        if not mask.getbbox():
            raise ValueError(f"Missing Cyrillic glyph 0x{code:x}")
        out.paste((0, 0, 0), (x, y, x+w, y+h), mask.filter(ImageFilter.MaxFilter(3)))
        out.paste((255, 255, 255), (x, y, x+w, y+h), mask)
    buf = io.BytesIO()
    out.convert("P", palette=Image.Palette.ADAPTIVE, colors=256).save(buf, "BMP")
    if Image.open(buf).convert("RGB").tobytes() != out.tobytes():
        raise ValueError("Palette changed while packing font")
    return buf.getvalue()


def story_pages(font_bmp, text, count):
    """The BREW story is a strip of paper-sized multiply-blended bitmaps.
    Typeset PK3 text with the same resized glyphs as the rest of the game.
    """
    atlas = Image.open(io.BytesIO(font_bmp)).convert("RGB").getchannel("G")
    glyphs = {}
    text = text.strip().replace("--", "-")
    for code in set(encode(text)) - {10, 32}:
        y, x = divmod(code - 33, 16)
        mask = atlas.crop((x*9, y*12, x*9+9, y*12+12))
        left, _, right, _ = mask.getbbox()
        glyphs[code] = mask.crop((left, 0, right, 12))

    def width(line):
        return sum(4 if c == 32 else glyphs[c].width + 1 for c in line)

    lines = []
    for para in text.split("\n\n"):
        line = b" "
        for word in encode(para).split():
            if width(line + b" " + word) > 140:
                lines.append(line)
                line = b""
            line += (b" " if line else b"") + word
        lines.append(line)

    pages = Image.new("L", (176, 176*count), 255)
    for page in range(count):
        # Prefer page breaks after sentences or paragraphs.
        left = count-page
        limits = range(max(1, len(lines)-left*10+10), min(len(lines)-left+1, 10)+1)
        if not limits:
            raise ValueError(f"Story exceeds {count} pages")
        n = min(limits, key=lambda i: abs(i-len(lines)/left) -
                (1.1 if lines[i-1].endswith((b".", b"!", b"?")) else 0))
        y = 176*page + 88 - 11*n//2
        for line in lines[:n]:
            x = 18
            for code in line:
                if code == 32:
                    x += 4
                else:
                    glyph = glyphs[code]
                    pages.paste(0, (x, y, x+glyph.width, y+12), glyph)
                    x += glyph.width + 1
            y += 11
        del lines[:n]
    buf = io.BytesIO()
    pages.save(buf, "BMP")
    return buf.getvalue()


def labels(strings):
    # Versioned header followed by Unicode U+0410..U+044F, Ё, ё and
    # zero-terminated chooser/setting labels, see oe_lang.c.
    glyphs = encode("".join(chr(c) for c in range(0x410, 0x450)) + "Ёё")
    values = [strings["ui." + k] for k in ("language", "russian", "english", "back", "original")]
    values.extend(["Выберите язык", "Масштаб HUD"])
    return b"OER1" + glyphs + b"".join(encode(s) + b"\0" for s in values)


def build(pk3, data, output):
    bar = (data / "orcsandelves.bar").read_bytes()
    mod = (data / "orcsandelves.mod").read_bytes()
    with zipfile.ZipFile(pk3) as source:
        lang = json.loads(source.read("localization/ru-RU.lang"))
        if lang["language"] != "ru-RU" or lang["glyphEncoding"] != "ru-atlas-v1":
            raise ValueError("Expected a Russian ru-atlas-v1 localization")
        for ext, raw in (("bar", bar), ("mod", mod)):
            if hashlib.sha256(raw).hexdigest() != lang["sources"]["orcsandelves." + ext]:
                raise ValueError(f"Wrong BREW {ext} version")
        strings = {**lang["modCandidates"], **lang["strings"]}
        resources = {
            "strings.bin": string_table(bar, mod, strings),
            "Font.bmp": font(resource(bar, 5022), source.read("ui/font.png"), 9, 12),
            "Font_LG.bmp": font(resource(bar, 5038), source.read("ui/larger_font.png"), 13, 17),
            "labels.bin": labels(strings),
        }
        resources["intro.bmp"] = story_pages(resources["Font.bmp"], strings["bar.text.5114"], 4)
        resources["ending.bmp"] = story_pages(resources["Font.bmp"], strings["bar.text.5115"], 5)
    output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(output, "w") as archive:
        for name, payload in resources.items():
            archive.writestr(zipfile.ZipInfo(name), payload, zipfile.ZIP_DEFLATED, 9)
    with zipfile.ZipFile(output) as archive:
        for name, payload in resources.items():
            if archive.read(name) != payload:
                raise ValueError(f"Corrupt output file {name}")
    count, = struct.unpack_from("<I", resources["strings.bin"])
    print(f"{output}: {count} strings, 2 fonts with {len(GLYPH)} Russian letters each")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pk3", type=Path)
    parser.add_argument("--data", type=Path, default=ROOT / "gamedata")
    parser.add_argument("--output", type=Path, default=ROOT / "build/brew/russian.zip")
    args = parser.parse_args()
    build(args.pk3, args.data, args.output)
