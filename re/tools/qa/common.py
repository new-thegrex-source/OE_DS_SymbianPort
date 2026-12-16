"""Shared paths and helpers for the QA tools (see README.md).

All outputs (data dirs, saves, screenshots, logs) go under build/qa/ by default; nothing here writes to
gamedata/ or to the source tree."""
import os, shutil, struct, subprocess, sys, zlib

ENG = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
GAMEDATA = os.path.join(ENG, 'gamedata')
QA_OUT = os.path.join(ENG, 'build', 'qa')
BIN = {'rel': os.path.join(ENG, 'build', 'src', 'oe'), 'asan': os.path.join(ENG, 'build-asan', 'src', 'oe')}
DEFAULT_SAVE = os.path.join(QA_OUT, 'saves', 'l1')   # made by mksave.py new (start of the Entrance Hall, map 6000)


def out_path(p):
    """Relative output names land under build/qa/; absolute paths are used as given."""
    return p if os.path.isabs(p) else os.path.join(QA_OUT, p)


def engine_bin(asan=False):
    """OE_BIN overrides; otherwise build/src/oe or build-asan/src/oe."""
    b = os.environ.get('OE_BIN') or BIN['asan' if asan else 'rel']
    if not os.path.exists(b):
        raise SystemExit(f'{b} not found: build it first (cmake --build {os.path.dirname(os.path.dirname(b))})')
    return b


def assets_dir():
    """Unpacked .bar resources (.bsp maps, entities, strings): re/assets, else extracted once into build/qa/assets."""
    a = os.path.join(ENG, 're', 'assets')
    if os.path.exists(os.path.join(a, '5001_entities.bin')):
        return a
    a = os.path.join(QA_OUT, 'assets')
    if not os.path.exists(os.path.join(a, '5001_entities.bin')):
        subprocess.run([sys.executable, os.path.join(ENG, 're', 'tools', 'barextract.py'),
                        os.path.join(GAMEDATA, 'orcsandelves.bar'), a], check=True)
    return a


def make_data_dir(data, save=None):
    """Fresh private data dir: a copy of save dir `save` (Config + SaveData), or empty; links to the gamedata bar/mod."""
    if os.path.exists(data):
        shutil.rmtree(data)
    if save:
        if not os.path.isdir(save):
            raise SystemExit(f'save dir {save} not found (make it with re/tools/qa/mksave.py new)')
        shutil.copytree(save, data, symlinks=True)
    else:
        os.makedirs(data)
    for f in ('orcsandelves.bar', 'orcsandelves.mod', 'rom.nds'):
        dst = os.path.join(data, f)
        if os.path.lexists(dst):
            os.remove(dst)
        shutil.copyfile(os.path.join(GAMEDATA, f), dst)
    for f in ('russian.zip','sound.zip'):
        shutil.copyfile(os.path.join(ENG, 'Internal', 'oeds', f), os.path.join(data, f))
    return data


def engine_env(seed=None, **extra):
    """Headless env: dummy SDL drivers, virtual clock, sanitizer options, fixed GETRAND seed (OE_SEED)."""
    env = dict(os.environ, SDL_VIDEODRIVER=os.environ.get('OEDS_VIDEO','windows' if os.name=='nt' else 'x11'), OEDS_HIDDEN='1', SDL_RENDER_DRIVER='software', SDL_AUDIODRIVER='dummy', OE_VCLOCK='1')
    env.setdefault('ASAN_OPTIONS', 'detect_leaks=0')
    env.setdefault('UBSAN_OPTIONS', 'print_stacktrace=1')
    if seed is not None:
        env['OE_SEED'] = str(seed)
    env.update({k: str(v) for k, v in extra.items()})
    return env


def run_script(out, ticks, keys, shots, asan=False, save=None, seed=None, keylog=False, timeout=3000):
    """Run the engine with an OE_KEYS script (list of 't:key') for `ticks` ticks, screenshots at `shots` (+ the
    last tick), in a private data dir out/data (copy of `save`). Writes out/log.txt (stderr) and out/sheet.png.
    Returns (exit code or 'timeout', stderr)."""
    os.makedirs(out, exist_ok=True)
    data = make_data_dir(os.path.join(out, 'data'), save)
    env = engine_env(seed, OE_TICKS=ticks, OE_KEYS=','.join(keys), OE_SHOT=out,
                     OE_SHOT_AT=','.join(map(str, shots)))
    if keylog:
        env['OE_KEYLOG'] = '1'
    try:
        r = subprocess.run([engine_bin(asan), '--data', data], cwd=ENG, env=env, capture_output=True, text=True,
                           timeout=timeout)
        code, err = r.returncode, r.stderr
    except subprocess.TimeoutExpired as e:
        code, err = 'timeout', (e.stderr or b'').decode('latin1', 'replace')
    open(os.path.join(out, 'log.txt'), 'w').write(err)
    ppms = [os.path.join(out, f'tick{t:05d}.ppm') for t in sorted(set(shots) | {ticks})]
    ppms = [p for p in ppms if os.path.exists(p)]
    if ppms:
        contact_sheet(os.path.join(out, 'sheet.png'), ppms)
    return code, err


def sanitizer_errors(text):
    return [l for l in text.splitlines() if 'runtime error' in l or 'ERROR: AddressSanitizer' in l
            or 'ERROR: LeakSanitizer' in l]


# ---- fixed-tick key scripts (OE_KEYS) for the fuzzers / sweep / warp. One tick = 15 ms. The engine is
# deterministic with OE_SEED and the virtual clock, so these timings hold as long as the boot sequence and the
# menus do not change; check them with a screenshot (warp.py) after menu or timing changes.
# New game from boot: "Enable sounds?" (~tick 405) Yes, main menu Start Game, story pages, travel map Enter,
# Entrance Hall loads (~tick 720), INTRODUCTION dialog paged through with select (closed ~1040; the
# extra selects are attacks into the air). Playing by INTRO_PLAY.
INTRO_KEYS = ['440:select', '500:select'] + [f'{t}:select' for t in range(560, 1121, 40)]
INTRO_PLAY = 1200
# From a save: sounds Yes, Start Game -> Continue/New Game (menu 8) -> Continue, travel map Enter. Playing by
# CONTINUE_PLAY.
CONTINUE_KEYS = ['440:select', '500:select', '560:select', '640:select']
CONTINUE_PLAY = 760


def dev_menu_keys(t):
    """In-game menu (soft1) at tick t, then the cheat 3666 -> developer menu (200), open by t + 50."""
    return [f'{t}:soft1', f'{t + 20}:3', f'{t + 25}:6', f'{t + 30}:6', f'{t + 35}:6']


def warp_keys(m, t):
    """Developer menu at tick t, Change Map (item 2), map m (item m = 1..11), then the autosave, the travel map
    (select = Enter) and the arrival dialogs (4 x soft2 = Skip; in the playing state soft2 toggles the automap,
    so an even count leaves it closed). Playing on map m by t + WARP_PLAY."""
    keys = dev_menu_keys(t)
    keys += [f'{t + 60}:down', f'{t + 65}:down', f'{t + 80}:select']                 # Change Map
    keys += [f'{t + 100 + 5 * i}:down' for i in range(m)] + [f'{t + 170}:select']   # map m
    keys += [f'{t + 300}:select']                                                   # travel map: Enter
    keys += [f'{t + 500 + 60 * i}:soft2' for i in range(4)]                          # arrival dialogs
    return keys


WARP_PLAY = 760


def cheat_keys(t, item):
    """Developer menu at tick t -> Cheats (item 1) -> cheat `item` (6 God mode, 3 Help on/off, 4 Equip for map,
    ...; see drv.Game.cheat_item) -> clr x3 back to the game, by t + 200. Assumes the cheats menu opens at its
    first item (it remembers the last selection within a run: use one cheat_keys per run)."""
    keys = dev_menu_keys(t) + [f'{t + 60}:down', f'{t + 80}:select']
    keys += [f'{t + 100 + 5 * i}:down' for i in range(item)] + [f'{t + 140}:select']
    keys += [f'{t + 160}:clr', f'{t + 175}:clr', f'{t + 190}:clr']
    return keys


def god_keys(t):
    return cheat_keys(t, 6)


def expand_keys(spec):
    """Key script shorthand -> list of 't:key'. Tokens: 't:key'; 't:key*n/step' (n presses, every step ticks);
    '@intro' (new game from boot to the Entrance Hall, playing by INTRO_PLAY); '@continue' (from a save,
    playing by CONTINUE_PLAY); '@warpM:T' (developer-menu warp to map M = 1..11 at tick T, playing by
    T + WARP_PLAY); '@god:T' (god mode cheat at tick T, done by T + 200); '@cheatN:T' (cheat item N,
    e.g. @cheat3:T toggles the help dialogs)."""
    keys = []
    for tok in spec.split():
        if tok == '@intro':
            keys += INTRO_KEYS
            continue
        if tok == '@continue':
            keys += CONTINUE_KEYS
            continue
        if tok.startswith('@warp'):
            m, t = tok[5:].split(':')
            keys += warp_keys(int(m), int(t))
            continue
        if tok.startswith('@god:'):
            keys += god_keys(int(tok[5:]))
            continue
        if tok.startswith('@cheat'):
            item, t = tok[6:].split(':')
            keys += cheat_keys(int(t), int(item))
            continue
        t, k = tok.split(':')
        if '*' in k:
            k, rep = k.split('*')
            n, step = rep.split('/')
            keys += [f'{int(t) + i * int(step)}:{k}' for i in range(int(n))]
        else:
            keys.append(tok)
    return keys


def parse_maps(s):
    """'1-11' / '1,3,5-7' -> list of map numbers."""
    out = []
    for part in s.split(','):
        lo, _, hi = part.partition('-')
        out += list(range(int(lo), int(hi or lo) + 1))
    return out


def expand_ticks(spec):
    """'t t a-b/s ...' -> list of ints (a-b/s = every s ticks from a to b)."""
    out = []
    for tok in spec.split():
        if '-' in tok:
            a, b, s = tok.replace('/', '-').split('-')
            out += list(range(int(a), int(b) + 1, int(s)))
        else:
            out.append(int(tok))
    return out


def read_ppm(path):
    """Binary PPM (P6, maxval 255) -> (w, h, rgb bytes). The header ends after exactly one whitespace byte."""
    d = open(path, 'rb').read()
    fields, p = [], 0
    while len(fields) < 4:
        while d[p:p + 1].isspace():
            p += 1
        q = p
        while not d[q:q + 1].isspace():
            q += 1
        fields.append(d[p:q]); p = q
    w, h = int(fields[1]), int(fields[2])
    return w, h, d[p + 1:p + 1 + w * h * 3]


def write_png(path, w, h, rgb):
    raw = b''.join(b'\x00' + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))
    chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
                           chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


def contact_sheet(out_png, paths, cols=5, scale=1):
    """PNG grid of PPM screenshots (4 px gaps), each upscaled by `scale`."""
    imgs = [read_ppm(p) for p in paths]
    if not imgs:
        raise SystemExit('no screenshots')
    w, h = imgs[0][0] * scale, imgs[0][1] * scale
    cols = min(cols, len(imgs)); rows = (len(imgs) + cols - 1) // cols
    W, H = w * cols + 4 * (cols - 1), h * rows + 4 * (rows - 1)
    buf = bytearray(b'\x40' * (W * H * 3))
    for k, (iw, ih, px) in enumerate(imgs):
        ox, oy = (k % cols) * (w + 4), (k // cols) * (h + 4)
        for y in range(ih * scale):
            row = px[(y // scale) * iw * 3:(y // scale + 1) * iw * 3]
            if scale > 1:
                row = b''.join(row[x * 3:x * 3 + 3] * scale for x in range(iw))
            buf[((oy + y) * W + ox) * 3:((oy + y) * W + ox + iw * scale) * 3] = row
    write_png(out_png, W, H, buf)
    return out_png
