"""Readers for the unpacked O&E 1 (1049) level data: maps (res 6000..6010 = NNNN_*.bsp) and entity defs
(5001_entities.bin). Byte layout as re/tools/oe1fmt.py (Render_beginLoadMap 0x59b0 header,
Render_beginLoadMapData 0x11898 body); entity placement as Game_loadMapEntities 0x18f30.
Tile coordinates are world/64 on the 32x32 grid (the x, y of the OE_PIPE status line).

Map numbers: the tools take 1..11 (index in the debug Change Map menu: 1..8 = m01..m08, 9 hub "Dragon's Lair",
10 menu map, 11 items map) or the resource id 6000..6010; Map.id is the resource id (the status line's map)."""
import glob, os, struct
from common import assets_dir

MAP_FIRST = 6000
MAP_NAMES = {6000: 'm01', 6001: 'm02', 6002: 'm03', 6003: 'm04', 6004: 'm05', 6005: 'm06', 6006: 'm07',
             6007: 'm08', 6008: 'hub', 6009: 'ui', 6010: 'itm'}

# map flags (Render.mapFlags, u8 per tile)
TILE_SOLID = 1          # blocked: the world entity is linked here (unless a line entity is)
TILE_EVENT = 8          # owns a tile event
# line flags
LINE_MOVING = 0x80000   # moving wall/door line (marks the tile it faces solid)
LINE_FACE = {0x800: (0, -1), 0x2000: (1, 0), 0x1000: (0, 1), 0x4000: (-1, 0)}   # facing bits -> tile offset (N E S W)
# sprite info flags
SPR_HIDDEN = 0x10000
SPR_HAS_ENTITY = 0x20000
SPR_WALLTEX = 0x40000   # wall-texture sprite: entity def tile = tile + 0x101
SPR_NO_ENTITY = 0x8000000
# entity def types (entities.bin eType)
ETYPES = {0: 'world', 1: 'player', 2: 'monster', 3: 'npc', 4: 'seal', 5: 'door', 6: 'item', 7: 'deco',
          8: 'fire', 9: 'tier', 10: 'breakable', 11: 'food', 12: 'spritewall', 13: 'nonobspritewall', 14: 'lever',
          15: 'fireportal'}
BLOCKING_TYPES = (0, 2, 4, 5, 7, 10, 12, 13, 14)   # Canvas_attemptMove trace mask 0x74b5


def map_id(m):
    """1..11 or 6000..6010 -> resource id."""
    m = int(m)
    if 1 <= m <= 11:
        return MAP_FIRST + m - 1
    if MAP_FIRST <= m <= MAP_FIRST + 10:
        return m
    raise SystemExit(f'no map {m} (1..11 or 6000..6010)')


def entity_defs():
    """All defs in file order: dict(index, tile, icon, name, longname, desc, type, subtype, parm). Names without
    the '-' hyphenation points (as drv.py reports the faced entity)."""
    E = open(os.path.join(assets_dir(), '5001_entities.bin'), 'rb').read()
    n = struct.unpack_from('<H', E, 0)[0]
    p, out = 2, []
    for i in range(n):
        tile, icon = struct.unpack_from('<HB', E, p); p += 3
        ln = E[p]; name = E[p + 1:p + 1 + ln]; p += 1 + ln
        ln = E[p]; lname = E[p + 1:p + 1 + ln] or name; p += 1 + ln
        q = E.index(b'\0', p); desc = E[p:q]; p = q + 1
        et, est = E[p], E[p + 1]; parm = struct.unpack_from('<i', E, p + 2)[0]; p += 6
        dec = lambda b: b.decode('latin1')
        out.append(dict(index=i, tile=tile, icon=icon, name=dec(name).replace('-', ''),
                        longname=dec(lname).replace('-', ''), desc=dec(desc),
                        type=et, subtype=est, parm=parm))
    return out


def defs_by_tile():
    """tile -> first def with that tile (EntityDef_lookup)."""
    res = {}
    for d in entity_defs():
        res.setdefault(d['tile'], d)
    return res


class Map:
    def __init__(self, m):
        self.id = map_id(m)
        self.m = self.id - MAP_FIRST + 1
        files = glob.glob(os.path.join(assets_dir(), f'{self.id}_*.bsp'))
        if not files:
            raise SystemExit(f'map resource {self.id} not found in {assets_dir()}')
        self.file = os.path.basename(files[0])
        d = self.raw = open(files[0], 'rb').read()
        p = 0

        def u8():
            nonlocal p; p += 1; return d[p - 1]

        def u16():
            nonlocal p; p += 2; return struct.unpack_from('<H', d, p - 2)[0]

        def u32():
            nonlocal p; p += 4; return struct.unpack_from('<I', d, p - 4)[0]
        if u8() != 7:
            raise SystemExit(f'{self.file}: not a version 7 map')
        self.save_key = u32()
        self.name = d[p:p + 16].split(b'\0')[0].decode('latin1'); p += 16
        self.floor_rgb = (u8(), u8(), u8()); self.ceil_rgb = (u8(), u8(), u8()); self.intro_rgb = (u8(), u8(), u8())
        u8()
        st = u16()
        self.start = (st % 32, st // 32)
        self.start_dir = u8()                       # Dir_toAngle: 0 W, 1 E, 2 N, 3 S
        self.start_ang = {0: 512, 1: 0, 2: 256, 3: 768, 4: 128, 5: 384, 6: 896, 7: 640}.get(self.start_dir, 0)
        mt = u16()
        self.menu_start = (mt % 32, mt // 32)
        self.floor_h, self.ceil_h, self.flag_bits = u8(), u8(), u8()
        nn = u16(); p += nn * 10                    # BSP nodes
        self.lines = []                             # (x1, y1, x2, y2, texture, flags), world units, door nudge
        for _ in range(u16()):
            x1, y1, x2, y2 = u8() << 3, u8() << 3, u8() << 3, u8() << 3
            tex, fl = u8(), u32()
            if fl & 0x200:
                dx = 3 if fl & 8 else -3 if fl & 0x10 else 0; x1 += dx; x2 += dx
            elif fl & 0x100:
                dy = 3 if fl & 8 else -3 if fl & 0x10 else 0; y1 += dy; y2 += dy
            self.lines.append((x1, y1, x2, y2, tex, fl))
        na, nb = u16(), u16()
        self.sprites = []                           # (x, y, z, info), world units, wall nudge applied
        for i in range(na + nb):
            if i < na:
                x, y, z, info = u8() << 3, u8() << 3, 0x20, u8()
            else:
                x, y, z = u8() << 3, u8() << 3, u8(); info = u8(); info |= u8() << 8
            info |= u16() << 16
            if info & 0x800000:
                if info & 0x100000: y += 1
                elif info & 0x80000: y -= 1
                elif info & 0x200000: x += 1
                elif info & 0x400000: x -= 1
            self.sprites.append((x, y, z, info))
        self.events = []                            # (tile index y*32+x, event word)
        for _ in range(u16()):
            ev = u32(); self.events.append((ev & 0x3ff, ev))
        self.commands = []                          # (op, arg1, arg2)
        for _ in range(u16()):
            self.commands.append((u8(), u32(), u32()))
        self.strings = []
        for _ in range(u16()):
            ln = u16(); self.strings.append(d[p:p + ln].decode('latin1')); p += ln
        self.flags = bytearray(1024)
        for i in range(0x100):
            b = d[p + i]
            for k in range(4):
                self.flags[i * 4 + k] |= (b >> (2 * k)) & 3
        p += 0x100
        self.floor_tex = d[p:p + 0x400]; self.ceil_tex = d[p + 0x400:p + 0x800]; p += 0x800
        if p != len(d):
            raise SystemExit(f'{self.file}: parsed {p} of {len(d)} bytes')
        for (t, ev) in self.events:
            if (ev & 0x7ffffff) >> 20:
                self.flags[t] |= TILE_EVENT
        for (x1, y1, x2, y2, tex, fl) in self.lines:   # Render_markDynamicLineTiles
            if fl & LINE_MOVING:
                t = self._line_tile(x1, y1, x2, y2, fl, 0x20)
                if t:
                    self.flags[t[1] * 32 + t[0]] |= TILE_SOLID

    @staticmethod
    def _line_tile(x1, y1, x2, y2, fl, shift):
        mx, my = (x1 + x2) // 2, (y1 + y2) // 2
        for bit, (dx, dy) in LINE_FACE.items():
            if fl & bit:
                return ((mx + dx * shift) >> 6, (my + dy * shift) >> 6)
        return None

    def solid(self, x, y):
        return not (0 <= x < 32 and 0 <= y < 32) or bool(self.flags[y * 32 + x] & TILE_SOLID)

    def event_cmds(self, ev):
        """Commands of a tile event word: list of (op, arg1, arg2)."""
        first, cnt = (ev & 0xfffff) >> 10, (ev & 0x7ffffff) >> 20
        return self.commands[first:first + cnt]

    def entities(self):
        """Entities as Game_loadMapEntities places them: list of (tx, ty, tile, def, info). Sprite entities use
        the sprite info; line entities (doors, ...) get info = line index | 0x200000 and the def of
        texture + 0x101, placed on the tile the line faces. Sprites flagged hidden (info & SPR_HIDDEN) are included:
        most maps place their monsters/items hidden and show them from the map-start script (tile 0,0 event,
        op 0x07); some stay hidden until a script shows them."""
        defs = defs_by_tile()
        res = []
        for (x, y, z, info) in self.sprites:
            if info & SPR_NO_ENTITY:
                continue
            tile = (info & 0xff) + (0x101 if info & SPR_WALLTEX else 0)
            side = (info & 0x7fffff) >> 19
            if side not in (0, 3, 0xc):
                if info & 0x200000: x -= 0x40
                elif info & 0x100000: y -= 0x40
                elif info & 0x80000: y += 0x20
                elif info & 0x400000: x += 0x20
            d = defs.get(tile)
            if d is None:
                continue          # (sprites flagged SPR_HAS_ENTITY get the anonymous type-12/13 def)
            res.append((x >> 6, y >> 6, tile, d, info))
        for i, (x1, y1, x2, y2, tex, fl) in enumerate(self.lines):
            d = defs.get(tex + 0x101)
            if d is None:
                continue
            x, y = (x2 - x1) // 2 + x1, (y2 - y1) // 2 + y1
            for bit, (dx, dy) in LINE_FACE.items():
                if fl & bit:
                    x += dx; y += dy
                    break
            res.append((x >> 6, y >> 6, tex + 0x101, d, (i + 1) | 0x200000))
        return res
