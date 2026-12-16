#!/usr/bin/env python3
"""Closed-loop bot driver: runs the engine with OE_PIPE (src/main.c pipe_tick), reads the per-tick status
line and sends one command line per tick. Import it from scripts:

    from drv import Game, MapGrid, goto, route
    g = Game('mytest')                     # build/qa/mytest, data dir copied from the Entrance Hall save
    g.load_continue(); g.cmd('god')
    goto(g, MapGrid(1), 3, 7); g.shot('here')
    print(g.log, g.quit())

Status dict keys: tick st map x y ang hp maxhp xp lvl gold menu sel nitems wand ltyped ldone face msg
(ltyped/ldone: combination-lock digits typed / done flag). Canvas states: 2 menu, 3 playing, 4 attack/combat,
5 automap, 6 loading, 7 dialog, 8 combination lock, 9 story, 12 travel map, 13 dying, 18 saving, 19 error,
20 cinematic, 21 fade (ST_* below). Angles: 0 east, 256 north, 512 west, 768 south (y grows southwards).
Map numbers: 1..11 (debug Change Map order) or the resource id 6000..6010 (the status line's map)."""
import collections, os, re, subprocess
import common
from bsp import Map, map_id, entity_defs, MAP_FIRST

# Canvas states (Canvas+0x27c) and menu ids (MenuSystem.menuId) used by the bot
ST_LOGOS, ST_MENU, ST_PLAYING, ST_ATTACK, ST_AUTOMAP, ST_LOADING, ST_DIALOG, ST_LOCK, ST_STORY = 0, 2, 3, 4, 5, 6, 7, 8, 9
ST_TRAVEL, ST_DYING, ST_EPILOGUE, ST_CREDITS, ST_SAVING, ST_ERROR, ST_CINEMATIC, ST_FADE = 12, 13, 15, 17, 18, 19, 20, 21
M_MAIN, M_CONTINUE, M_LEVEL_STATS, M_SOUNDS, M_GAME, M_DEV = 1, 8, 10, 14, 100, 200
M_STORE_FIRST, M_STORE_LAST = 0x12e, 0x137   # Gaya's store menus
DEV_CHEATS, DEV_CHANGE_MAP = 1, 2        # developer menu: 0 Back, 1 Cheats, 2 Change Map, 3 Stats, 4 Developer

STRE = re.compile(r"S (\d+) st (-?\d+) map (-?\d+) x (-?\d+) y (-?\d+) ang (\d+) hp (-?\d+)/(\d+) xp (-?\d+) lvl (\d+) "
                  r"gold (-?\d+) menu (-?\d+) sel (-?\d+) nitems (-?\d+) wand (\d+) lock (\d+) (-?\d+) face '(.*)' msg '(.*)' w ([0-9a-f]{8})$")
FIELDS = ('tick st map x y ang hp maxhp xp lvl gold menu sel nitems wand ltyped ldone').split()
DIRS = {0: (1, 0), 256: (0, -1), 512: (-1, 0), 768: (0, 1)}


class Game:
    def __init__(self, out, save=common.DEFAULT_SAVE, asan=False, seed=1, args=(), keylog=False):
        """out: output dir (relative -> build/qa/out). save: save dir to start from (None = fresh boot).
        seed: OE_SEED for GETRAND (None = random). keylog: OE_KEYLOG=1 (key trace in OUT/stderr.txt)."""
        self.out = common.out_path(out)
        os.makedirs(self.out, exist_ok=True)
        data = common.make_data_dir(os.path.join(self.out, 'data'), save)
        env = common.engine_env(seed, OE_PIPE='1')
        if keylog:
            env['OE_KEYLOG'] = '1'
        self.err = open(os.path.join(self.out, 'stderr.txt'), 'w')
        self.p = subprocess.Popen([common.engine_bin(asan), '--data', data, *args], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=self.err, text=True, encoding='latin-1', bufsize=1, cwd=common.ENG,
                                  env=env)
        self.s = None
        self.nshot = 0
        self.log = []      # distinct HUD messages seen, in order
        self.history = []  # (state, msg) of the last 5000 status lines
        self.nstatus = 0   # status lines read
        self._read()

    def _read(self):
        while True:
            line = self.p.stdout.readline()
            if not line:
                raise RuntimeError('engine exited; see ' + self.out + '/stderr.txt')
            m = STRE.match(line.rstrip('\n'))
            if m:
                g = m.groups()
                self.s = dict(zip(FIELDS, map(int, g[:17])), face=g[17].replace('-', ''), msg=g[18].replace('-', ''), w=g[19])
                self.nstatus += 1
                self.history.append((self.s['st'], self.s['msg']))
                del self.history[:-5000]
                if self.s['msg'] and (not self.log or self.log[-1] != self.s['msg']):
                    self.log.append(self.s['msg'])
                return self.s

    def cmd(self, c):
        """Send one command line (keys, 'god', 'noclip', 'tp X Y', 'shot PATH'); one tick passes."""
        self.p.stdin.write(c + '\n')
        self.p.stdin.flush()
        return self._read()

    def tick(self, *keys):
        return self.cmd(' '.join(k for k in keys if k))

    def wait(self, n=1):
        for _ in range(n):
            self.tick()
        return self.s

    def shot(self, name=None):
        """Screenshot of the current frame to OUT/name.ppm (default s001, s002, ...)."""
        self.nshot += 1
        path = os.path.join(self.out, f'{name or "s%03d" % self.nshot}.ppm')
        self.cmd('shot ' + path)
        return path

    def until(self, cond, maxt=500, keys=()):
        for _ in range(maxt):
            if cond(self.s):
                return True
            self.tick(*keys)
        return cond(self.s)

    def quit(self):
        """End the run; returns the engine's stderr (check with common.sanitizer_errors)."""
        try:
            self.p.stdin.write('quit\n'); self.p.stdin.flush()
        except Exception:
            pass
        self.p.wait(timeout=60)
        self.err.close()
        return open(os.path.join(self.out, 'stderr.txt'), encoding='latin-1').read()

    # ---- high level
    def boot_menu(self):
        """From boot: answer "Enable sounds?" (menu 14, Yes) and wait for the main menu (1)."""
        self.until(lambda s: s['menu'] == M_SOUNDS, 900)
        self.wait(20); self.tick('select')
        return self.until(lambda s: s['menu'] == M_MAIN, 300)

    def enter_level(self, maxt=3000):
        """Story pages (state 9), travel map (12, select = Enter), loading/saving (6, 18) -> the level; skip the
        arrival dialogs. True when playing."""
        for i in range(maxt):
            st = self.s['st']
            if st in (ST_STORY, ST_TRAVEL) or (st == ST_MENU and self.s['menu'] == M_LEVEL_STATS):
                self.tick('select' if i % 40 == 39 else '')
            elif st in (ST_PLAYING, ST_DIALOG):
                break
            else:
                self.tick()
        return self.skip_dialogs() and self.settle()

    def new_game(self):
        """From a fresh boot (save=None): sounds Yes, Start Game, story, travel map -> Entrance Hall (map 6000),
        INTRODUCTION dialog skipped. True when playing."""
        self.boot_menu()
        self.wait(30); self.tick('select')          # Start Game (no save: straight to the story)
        if not self.until(lambda s: s['st'] == ST_STORY, 300):
            return False
        return self.enter_level() and self.s['map'] == MAP_FIRST

    def load_continue(self):
        """From boot with a save: sounds Yes, Start Game -> Continue (menu 8) -> travel map/loading -> playing."""
        self.boot_menu()
        self.wait(30); self.tick('select')          # Start Game -> Continue / New Game
        if not self.until(lambda s: s['menu'] == M_CONTINUE, 300):
            return False
        self.wait(30); self.menu_pick(0)            # Continue
        return self.enter_level()

    def settle(self, maxt=300):
        """Wait until in playing state and not moving (status unchanged for 12 ticks)."""
        last, same = None, 0
        for _ in range(maxt):
            k = (self.s['st'], self.s['x'], self.s['y'], self.s['ang'])
            same = same + 1 if k == last else 0
            if self.s['st'] == ST_PLAYING and same >= 12:
                return True
            last = k
            self.tick()
        return False

    def skip_dialogs(self, maxt=1500):
        """Close dialogs (7: select pages through, soft2 = Skip after a long time), leave Gaya's store, wait out
        cinematics, attack, travel map (select), loading and saving states until back in playing state (3). True when
        playing; False on timeout or when a combination lock (8, see solve_lock) or dying (13) needs the caller."""
        n = 0
        for i in range(maxt):
            st = self.s['st']
            store = st == ST_MENU and M_STORE_FIRST <= self.s['menu'] <= M_STORE_LAST
            if st in (ST_LOCK, ST_DYING) or (st == ST_MENU and self.s['menu'] != M_LEVEL_STATS and not store):
                return False
            if store:                        # Gaya's store (Dragon's Lair): leave it ("Done Shopping" / Back)
                self.tick(('up' if self.s['sel'] > 0 else 'select') if i % 15 == 0 else '')
                continue
            if st == ST_PLAYING:
                self.wait(5)
                if self.s['st'] == ST_PLAYING:
                    return True
                continue
            if st == ST_DIALOG:
                n += 1
                self.tick('select' if n % 15 == 0 else 'soft2' if n > 400 and n % 50 == 0 else '')
            elif st == ST_TRAVEL or (st == ST_MENU and self.s['menu'] == M_LEVEL_STATS):
                self.tick('select' if i % 40 == 39 else '')
            else:
                self.tick()
        return False

    def use(self):
        """Press select (use / attack / talk) and handle what follows: dialogs, a combination lock (typed from
        the map, see solve_lock), dialogs again. Help dialogs that facing something opens are closed first.
        True when back in playing state."""
        self.wait(10); self.skip_dialogs()
        self.tick('select'); self.wait(30)
        for _ in range(4):
            if self.s['st'] == ST_LOCK:
                solve_lock(self, Map(self.s['map']))
            elif self.skip_dialogs():
                return True
        return self.s['st'] == ST_PLAYING

    def open_menu(self):
        """In-game menu (soft1): menu 100 (0 Resume, 1 Items, 2 Quest Log, 3 Save Game, 4 Load Game, 5 View Map,
        6 Status, 7 Help/About, 8 Options, 9 Restart Level, 10 Main Menu)."""
        self.tick('soft1')
        return self.until(lambda s: s['menu'] == M_GAME, 60)

    def menu_cheat(self, code='3666'):
        """Open the in-game menu and type a cheat code (digits in typed order; the engine accumulates them
        least-significant first): 3666 developer menu (200), 3366 benchmark, 43629 health 999, 4332 weapons."""
        if self.s['st'] != ST_MENU:
            self.open_menu()
        self.wait(10)
        for k in code:
            self.tick(k); self.wait(4)
        self.wait(10)

    def menu_pick(self, index):
        """Move the current menu selection to `index` and select it."""
        for _ in range(100):
            if self.s['sel'] == index:
                break
            self.tick('down' if self.s['sel'] < index else 'up'); self.wait(4)
        self.tick('select'); self.wait(12)

    def save_game(self):
        """In-game menu -> Save Game. True if the game went through the saving state (18) and showed "Game Saved"
        (both may pass within the ticks of the menu selection, so the status history is checked)."""
        self.open_menu(); self.wait(10)
        mark = self.nstatus
        self.menu_pick(3)
        self.until(lambda s: s['st'] == ST_PLAYING, 600)
        self.settle()
        hist = self.history[-(self.nstatus - mark):]
        return any(st == ST_SAVING for st, msg in hist) and any(msg == 'Game Saved' for st, msg in hist)

    def warp(self, m, maxt=3000):
        """Developer menu (3666) -> Change Map -> map m (1..11 or 6000..6010), through the autosave and the
        travel map into the level; True when playing on that map."""
        mid = map_id(m)
        self.menu_cheat('3666')
        if self.s['menu'] != M_DEV:
            return False
        self.menu_pick(DEV_CHANGE_MAP)
        self.menu_pick(mid - MAP_FIRST + 1)
        self.until(lambda s: s['map'] == mid, 300)
        return self.enter_level(maxt) and self.s['map'] == mid

    def cheat_item(self, index):
        """Developer menu -> Cheats -> item `index` (1 noclip, 2 disable AI, 3 help, 4 equip for map, 5 level up,
        6 god mode, 7 give all, 8 give map, 9 money, 10 ammo, 11 gems, 12 notes, ... 18 kill all); back to
        the game. The cheats menu remembers its selection."""
        self.menu_cheat('3666')
        if self.s['menu'] != M_DEV:
            return False
        self.menu_pick(DEV_CHEATS)
        self.menu_pick(index)
        for _ in range(4):
            if self.s['st'] != ST_MENU:
                break
            self.tick('clr'); self.wait(12)
        return self.settle()

    def face(self, ang):
        for _ in range(4):
            if self.s['ang'] == ang:
                return True
            diff = (ang - self.s['ang']) & 0x3ff
            self.tick('left' if diff == 256 or diff == 512 else 'right')
            self.wait(12)
        return self.s['ang'] == ang

    def step(self, ang):
        """Face ang and try to move one tile. Returns True if moved."""
        self.face(ang)
        x, y = self.s['x'], self.s['y']
        self.tick('up')
        for _ in range(30):
            self.tick()
            if (self.s['x'], self.s['y']) != (x, y) or self.s['st'] != ST_PLAYING:
                break
        self.wait(10)
        return (self.s['x'], self.s['y']) != (x, y)


class MapGrid:
    """Tile grid of a map for BFS path finding. Solid tiles (map flag bit 0, where the engine links the world
    entity) block; door tiles (line entities of type 5) count as passable; tiles the bot failed to enter are
    added to `blocked`."""
    def __init__(self, m):
        mp = Map(m)
        self.map = mp
        self.doors = {(x, y) for (x, y, t, d, info) in mp.entities() if d['type'] == 5}
        self.solid = {(x, y) for y in range(32) for x in range(32) if mp.solid(x, y)} - self.doors
        self.blocked = set()

    def wall(self, x, y, nx, ny):
        return (nx, ny) in self.solid

    def path(self, s, t, avoid=()):
        """List of tiles from s (exclusive) to t (inclusive), or None. t itself may be solid (an entity to
        walk up to)."""
        prev = {s: None}
        q = collections.deque([s])
        while q:
            c = q.popleft()
            if c == t:
                break
            for ang, (dx, dy) in DIRS.items():
                n = (c[0] + dx, c[1] + dy)
                if not (0 <= n[0] < 32 and 0 <= n[1] < 32) or n in prev:
                    continue
                if n != t and (n in self.blocked or n in avoid or self.wall(c[0], c[1], n[0], n[1])):
                    continue
                prev[n] = c
                q.append(n)
        if t not in prev:
            return None
        out = []
        c = t
        while c != s:
            out.append(c)
            c = prev[c]
        return out[::-1]


def face_type(name):
    """Entity def type of a faced entity name (status line 'face'), or None (see bsp.ETYPES)."""
    global _FACE_TYPES
    if _FACE_TYPES is None:
        _FACE_TYPES = {}
        for d in entity_defs():
            _FACE_TYPES.setdefault(d['name'], d['type'])
    return _FACE_TYPES.get(name)


_FACE_TYPES = None


def goto(g, grid, tx, ty, maxsteps=200, fight=True, stop_adjacent=False):
    """Walk to (tx,ty) (or next to it, facing it, with stop_adjacent). Opens doors (select), and, if fight,
    attacks monsters and breakables (barricades, ...) that block the way. Returns True when there."""
    fails = {}
    for _ in range(maxsteps):
        g.skip_dialogs()
        s = (g.s['x'], g.s['y'])
        if os.environ.get('DRVDBG'):
            print('goto at', s, g.s['st'], g.s['ang'], g.s['face'], g.s['tick'], flush=True)
        if s == (tx, ty):
            return True
        p = grid.path(s, (tx, ty))
        if not p:
            print('no path', s, '->', (tx, ty)); return False
        n = p[0]
        ang = [a for a, d in DIRS.items() if (s[0] + d[0], s[1] + d[1]) == n][0]
        if stop_adjacent and len(p) == 1:
            g.face(ang)
            return True
        if g.step(ang):
            continue
        g.skip_dialogs()
        if (g.s['x'], g.s['y']) != s:
            continue
        face = g.s['face']
        ft = face_type(face)
        fails[n] = fails.get(n, 0) + 1
        if fails[n] > 3:
            grid.blocked.add(n)
            continue
        if fight and ft in (2, 10):               # monster / breakable: hit it until it is gone
            for _ in range(12):
                if 'Ammo' in g.s['msg'] or 'ammo' in g.s['msg']:
                    g.tick('7'); g.wait(20)       # out of ammo: next weapon
                g.tick('select'); g.wait(20); g.skip_dialogs()
                if g.s['face'] != face:
                    break
            if g.s['face'] == face:
                grid.blocked.add(n)
        elif ft == 5 or (not face and fails[n] <= 2):  # door (or nothing visible): use it
            g.tick('select'); g.wait(60); g.skip_dialogs()
        elif g.s['st'] == ST_LOCK:
            solve_lock(g, grid.map)
            g.skip_dialogs()
        else:
            grid.blocked.add(n)
    return (g.s['x'], g.s['y']) == (tx, ty)


def route(g, grid, pts):
    """goto each point in turn; stops at the first failure."""
    for (x, y) in pts:
        ok = goto(g, grid, x, y)
        print('route', (x, y), ok, (g.s['x'], g.s['y']), 'hp', g.s['hp'], flush=True)
        if not ok:
            return False
    return True


LOCK_KEYS = {'1': 'up', '2': 'down', '3': 'left', '4': 'right'}


def lock_code(mp, x, y, ang):
    """Combination of the rune lock in front of (x, y) facing ang: the EV_PASSWORD (op 0x0a) command of that
    tile's event names a map string of digits 1..4 (= up, down, left, right). None if there is none."""
    dx, dy = DIRS[ang]
    t = (y + dy) * 32 + (x + dx)
    for (et, ev) in mp.events:
        if et == t:
            for (op, a1, a2) in mp.event_cmds(ev):
                if op == 0x0a and (a1 & 0xff) < len(mp.strings):
                    return mp.strings[a1 & 0xff]
    return None


def solve_lock(g, mp):
    """In the combination-lock state (8): type the combination read from the map (see lock_code). True when
    the lock took all digits and the game is back in playing state."""
    code = lock_code(mp, g.s['x'], g.s['y'], g.s['ang'])
    if g.s['st'] != ST_LOCK:
        return False
    if not code:                     # unknown lock: give up (select leaves the lock without a try)
        g.tick('select'); g.wait(20)
        return False
    for ch in code:
        g.tick(LOCK_KEYS.get(ch, 'up')); g.wait(10)
    g.wait(30)
    return g.skip_dialogs()


if __name__ == '__main__':
    # Smoke test: drv.py [OUT]  -> load the default save, print status, take a screenshot.
    import sys
    g = Game(sys.argv[1] if len(sys.argv) > 1 else 'drv_smoke')
    print('continue', g.load_continue())
    print(g.s)
    print(g.shot('smoke'))
    print('sanitizer', common.sanitizer_errors(g.quit()))
