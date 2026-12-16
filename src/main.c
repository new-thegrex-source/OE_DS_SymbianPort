/*
 * Orcs & Elves (BREW, 1049 build) — engine reimplementation.
 * Host loop: plays the role of the BREW shell around the applet. Keys become
 * EVT_KEY events and the applet's 15 ms timer is re-armed after every tick,
 * exactly as the phone did (App_tick 0x1208 calls ISHELL_SetTimer(15) at its end).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"

#define TICK_MS 15
#define FAST_TICK_MS 5 /* --fast: three times the phone's rate */

/* Held keys repeat the way the BREW shell repeated them, not at the desktop's rate: the applet sees one
 * EVT_KEY on press, then (if still held) one every KEY_REPEAT_RATE ms after KEY_REPEAT_START ms. Only the
 * most recently pressed key repeats. The values are the commonly cited BREW shell defaults; handsets
 * could differ and they are not confirmed from an SDK header. */
#define KEY_REPEAT_START 1500
#define KEY_REPEAT_RATE  100
#define KB_AUTOREPEAT    0x40 /* dwParam flag on repeated EVT_KEYs; App_handleEvent ignores dwParam */

/* ---- headless test hooks (developer use) ----
 * OE_TICKS=N             quit after N ticks
 * OE_KEYS=t:k,t:k,...    press BREW key k (hex AVK or name: up,down,left,right,select,soft1,soft2,clr,
 *                         star,pound,0..9) at tick t
 * OE_SHOT=dir            write dir/tickNNNNN.ppm at every tick listed in OE_SHOT_AT (t,t,...) and at exit
 * OE_VCLOCK=1            virtual clock: 15 ms of game time per tick, no sleeping (deterministic timing)
 * OE_PIPE=1              lock-step control over stdin/stdout for test bots (implies OE_VCLOCK), see pipe_tick
 * OE_SEED=N              fixed GETRAND seed (brew_shim.c); OE_KEYLOG=1 logs keys (canvas_input.c) */
typedef struct { int tick, key; } ScriptKey;
static ScriptKey scriptKeys[4096];
static int nScriptKeys;
static int shotTicks[256], nShotTicks;

static int key_by_name(const char *s)
{
	static const struct { const char *n; int k; } t[] = {
		{"up", AVK_UP}, {"down", AVK_DOWN}, {"left", AVK_LEFT}, {"right", AVK_RIGHT}, {"select", AVK_SELECT},
		{"soft1", AVK_SOFT1}, {"soft2", AVK_SOFT2}, {"clr", AVK_CLR}, {"star", AVK_STAR}, {"pound", AVK_POUND},
	};
	for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++)
		if (!strcmp(s, t[i].n))
			return t[i].k;
	if (s[0] >= '0' && s[0] <= '9' && s[1] == 0)
		return AVK_0 + (s[0] - '0');
	return (int)strtol(s, NULL, 16);
}

static void parse_hooks(void)
{
	const char *k = getenv("OE_KEYS"), *a = getenv("OE_SHOT_AT");
	static char buf[65536];
	char *tok, *save;
	if (k) {
		snprintf(buf, sizeof(buf), "%s", k);
		for (tok = strtok_r(buf, ",", &save); tok && nScriptKeys < 4096; tok = strtok_r(NULL, ",", &save)) {
			char *c = strchr(tok, ':');
			if (!c)
				continue;
			*c = 0;
			scriptKeys[nScriptKeys].tick = atoi(tok);
			scriptKeys[nScriptKeys].key = key_by_name(c + 1);
			nScriptKeys++;
		}
	}
	if (a) {
		snprintf(buf, sizeof(buf), "%s", a);
		for (tok = strtok_r(buf, ",", &save); tok && nShotTicks < 256; tok = strtok_r(NULL, ",", &save))
			shotTicks[nShotTicks++] = atoi(tok);
	}
}

static void write_ppm(const char *path)
{
	IBitmap *scr = Brew_screen();
	FILE *f;
	if (!scr)
		return;
	f = fopen(path, "wb");
	if (!f)
		return;
	fprintf(f, "P6\n%d %d\n255\n", scr->width, scr->height);
	for (int y = 0; y < scr->height; y++)
		for (int x = 0; x < scr->width; x++) {
			unsigned c = scr->px[y * scr->pitch + x];
			unsigned char rgb[3] = { (unsigned char)(((c >> 11) & 31) * 255 / 31),
			                         (unsigned char)(((c >> 5) & 63) * 255 / 63), (unsigned char)((c & 31) * 255 / 31) };
			fwrite(rgb, 1, 3, f);
		}
	fclose(f);
}

static void write_shot(int tick)
{
	const char *dir = getenv("OE_SHOT");
	char path[1024];
	if (!dir)
		return;
	snprintf(path, sizeof(path), "%s/tick%05d.ppm", dir, tick);
	write_ppm(path);
}

/* OE_PIPE: before every tick, print one status line on stdout, then read one command line from stdin and
 * run it; then the tick runs. One input line = one tick. Status line (one line):
 *   S <tick> st <Canvas.state> map <mapId> x <tileX> y <tileY> ang <destAngle 0..1023, 0=east 256=north>
 *   hp <hp>/<max> xp <xp> lvl <level> gold <gold> menu <MenuSystem.menuId> sel <selected>
 *   nitems <numItems> wand <has the wand> lock <digits typed> <lockDone>
 *   face '<name of the faced entity's def>' msg '<first HUD message>' w <world_hash, 8 hex digits>
 * Commands: empty line = just tick; key names as in OE_KEYS separated by spaces (pressed in order);
 * "shot PATH" (PPM of the current screen); "god" (Player.god = 1); "noclip" (toggle Player.noclip);
 * "tp X Y" (move the player to tile X,Y keeping the angle); "ents PATH" (monster/NPC list into PATH);
 * "raise C V" (entity V dies if alive and monster C raises its corpse, Combat_raiseDead);
 * "quit" or EOF ends the run.
 * Developer/QA use only (re/tools/qa/drv.py); the debug commands only set existing engine fields. */
/* FNV-1a over the state the game rules act on: the random pool, every sprite's position and flags, and every
 * entity's info, parameter, tile link and health. One changed draw, step or hit anywhere changes it, which is
 * what the golden traces (re/tools/qa/golden.py) pin down. Pointers are left out (they differ per run). */
static uint32_t fnv(uint32_t h, const void *p, size_t n)
{
	const uint8_t *b = p;
	while (n--)
		h = (h ^ *b++) * 16777619u;
	return h;
}

static uint32_t world_hash(void)
{
	Applet *a = g_app;
	Render *r = a->render;
	Game *g = a->game;
	uint32_t h = 2166136261u;
	h = fnv(h, a->random.pool, sizeof(a->random.pool));
	h = fnv(h, &a->random.index, sizeof(a->random.index));
	for (int i = 0; i <= r->numSprites && i < 1000; i++) { /* 1-based */
		const Sprite *s = &r->sprites[i];
		int32_t v[4] = { s->x, s->y, s->z, (int32_t)s->info };
		h = fnv(h, v, sizeof(v));
	}
	for (int i = 0; i < g->numEntities && i < 400; i++) {
		const Entity *e = &g->entities[i];
		int32_t v[4] = { (int32_t)e->info, e->param, e->linkIndex, e->monster ? e->monster->ce.health : 0 };
		h = fnv(h, v, sizeof(v));
	}
	return h;
}

static void pipe_status(int tick)
{
	Applet *a = g_app;
	Canvas *c = a->canvas;
	Hud *h = a->hud;
	Player *p = a->player;
	Entity *f = p->facing;
	const char *face = f && f->def && f->def->name ? f->def->name : "";
	const char *msg = h->numMessages > 0 ? h->messages : "";  /* 5 x 0x40 buffers, first one */
	printf("S %d st %d map %d x %d y %d ang %d hp %d/%d xp %d lvl %d gold %d menu %d sel %d nitems %d wand %d "
	       "lock %d %d face '%s' msg '%.*s' w %08x\n",
	       tick, c->state, c->mapId, c->destX >> 6, c->destY >> 6, c->destAngle & 0x3ff,
	       p->ce.health, p->ce.maxHealth, p->xp, p->level, p->gold,
	       a->menuSystem->menuId, a->menuSystem->selected, a->menuSystem->numItems, (int)(p->weapons & 1),
	       (int)strnlen(c->lockTyped, sizeof(c->lockTyped)), c->lockDone, face, 0x40, msg, world_hash());
	fflush(stdout);
}

/* "ents PATH": one line per live monster / NPC entity (QA): index, def name, linked tile, health,
 * Entity.info, goal type/param, monster flags. */
static void write_ents(const char *path)
{
	Game *g = g_app->game;
	FILE *f = fopen(path, "w");
	if (!f)
		return;
	for (int i = 0; i < g->numEntities; i++) {
		Entity *e = &g->entities[i];
		if (!e->def || (e->def->eType != 2 && e->def->eType != 3))
			continue;
		fprintf(f, "%d %s tile %d %d info %#x", i, e->def->name ? e->def->name : "?", e->linkIndex % 32,
		        e->linkIndex / 32, e->info);
		if (e->monster)
			fprintf(f, " hp %d/%d goal %d param %d at %d %d flags %#x", e->monster->ce.health,
			        e->monster->ce.maxHealth, e->monster->goal.type, e->monster->goal.param,
			        e->monster->goal.x, e->monster->goal.y, e->monster->flags);
		fputc('\n', f);
	}
	fclose(f);
}

static int pipe_tick(int tick)
{
	char line[4096], *tok, *save;
	pipe_status(tick);
	if (!fgets(line, sizeof(line), stdin))
		return 0;
	line[strcspn(line, "\r\n")] = 0;
	if (!strcmp(line, "quit"))
		return 0;
	if (!strcmp(line, "god")) {
		g_app->player->god = 1;
	} else if (!strcmp(line, "noclip")) {
		g_app->player->noclip = !g_app->player->noclip;
	} else if (!strncmp(line, "shot ", 5)) {
		write_ppm(line + 5);
	} else if (!strncmp(line, "ents ", 5)) {
		write_ents(line + 5);
	} else if (!strncmp(line, "raise ", 6)) {
		/* "raise C V": entity V dies (if alive) and monster C raises its corpse through the game's own
		 * Combat_raiseDead, as a necromancer's spell would (regression test for raised shadow names). */
		Game *g = g_app->game;
		int c, v;
		if (sscanf(line + 6, "%d %d", &c, &v) == 2 && c >= 0 && v >= 0 && c != v && c < g->numEntities &&
		    v < g->numEntities && g->entities[c].monster && g->entities[v].monster) {
			if (g->entities[v].monster->ce.health > 0)
				Entity_died(&g->entities[v], 0); /* not by the player: no XP or kill stats */
			Combat_raiseDead(&g->entities[c], v);
		}
	} else if (!strncmp(line, "tp ", 3)) {
		Canvas *cv = g_app->canvas;
		int tx, ty;
		if (sscanf(line + 3, "%d %d", &tx, &ty) == 2) {
			cv->viewX = cv->destX = tx * 64 + 32;
			cv->viewY = cv->destY = ty * 64 + 32;
			cv->viewAngle = cv->destAngle;
			Game_unlinkPlayerEntity(g_app->player);
			Canvas_finishRotation(cv);
			Game_relinkEntity(g_app->player);
		}
	} else {
		for (tok = strtok_r(line, " ", &save); tok; tok = strtok_r(NULL, " ", &save))
			App_handleEvent(g_app, EVT_KEY, key_by_name(tok), 0);
	}
	return 1;
}

static void usage(const char *argv0)
{
	printf("usage: %s [--data DIR] [--screen WxH] [--fast]\n"
	       "  --data DIR     folder holding orcsandelves.bar and orcsandelves.mod (default: gamedata)\n"
	       "  --screen WxH   phone screen size (default 176x220)\n"
	       "  --fast         run a tick every 5 ms (three times the phone's rate) instead of its 15 ms timer\n",
	       argv0);
}

int main(int argc, char **argv)
{
	const char *data = "gamedata";
	int w = 176, h = 220, fast = 0;
	Applet *app;
	uint32_t nextTick;

	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--data") && i + 1 < argc) {
			data = argv[++i];
		} else if (!strcmp(argv[i], "--screen") && i + 1 < argc) {
			if (sscanf(argv[++i], "%dx%d", &w, &h) != 2 || w < 128 || h < 128 || w > 640 || h > 640) {
				usage(argv[0]);
				return 2;
			}
		} else if (!strcmp(argv[i], "--fast")) {
			fast = 1;
		} else {
			usage(argv[0]);
			return strcmp(argv[i], "--help") ? 2 : 0;
		}
	}

	if (Brew_init(data, w, h) != 0) {
		fprintf(stderr, "Put orcsandelves.bar and orcsandelves.mod in %s/ (see %s/README.txt).\n", data, data);
		return 1;
	}
	if (Plat_init(w, h, "Orcs & Elves") != 0)
		return 1;
	Audio_init();

	app = App_create(w, h);
	if (!app) {
		fprintf(stderr, "Engine startup failed.\n");
		Plat_shutdown();
		Brew_shutdown();
		return 1;
	}
	App_handleEvent(app, EVT_APP_START, 0, 0);

	parse_hooks();
	int tick = 0, maxTicks = getenv("OE_TICKS") ? atoi(getenv("OE_TICKS")) : -1;
	int pipeMode = getenv("OE_PIPE") != NULL;
	int vclock = pipeMode || getenv("OE_VCLOCK") != NULL; /* 15 ms of game time per tick, no sleeping */
	if (vclock)
		Plat_setVirtualClock(1, 1000);
	nextTick = Plat_uptimeMs();
	int heldKey = 0, suspended = 0;
	uint32_t nextRepeat = 0;
	for (;;) {
		PlatKeyEvent ev[32];
		int n;
		if (!Plat_pollEvents(ev, 32, &n))
			break;
		/* A minimised window is the PC's version of the phone interrupting the app (call, flip closed):
		 * the shell sent EVT_APP_SUSPEND, delivered no keys while suspended, then EVT_APP_RESUME. */
		if (Plat_isMinimized() != suspended) {
			suspended = !suspended;
			heldKey = 0;
			App_handleEvent(app, suspended ? EVT_APP_SUSPEND : EVT_APP_RESUME, 0, 0);
			/* An interruption silenced the phone; here the sounds pause and carry on afterwards. The channels
			 * stay "playing", so no sound is reported as finished while minimised. EVT_APP_SUSPEND has already
			 * cleared the loop flags (Sound_clearChannelFlags, as the original did), so a looping track plays
			 * to its end after the restore and is not repeated. */
			Audio_pauseAll(suspended);
		}
		for (int i = 0; i < n && !suspended; i++) {
			if (ev[i].repeat)
				continue; /* the desktop's auto-repeat; the shell's is emulated below */
			if (ev[i].down) {
				App_handleEvent(app, EVT_KEY, ev[i].avk, 0);
				heldKey = ev[i].avk;
				nextRepeat = Plat_uptimeMs() + KEY_REPEAT_START;
			} else if (ev[i].avk == heldKey) {
				heldKey = 0;
			}
		}
		if (heldKey && (int32_t)(Plat_uptimeMs() - nextRepeat) >= 0) {
			/* one repeat per due time; after a stall (map load, save) the shell did not send a burst */
			App_handleEvent(app, EVT_KEY, heldKey, KB_AUTOREPEAT);
			nextRepeat += KEY_REPEAT_RATE;
			if ((int32_t)(Plat_uptimeMs() - nextRepeat) >= 0)
				nextRepeat = Plat_uptimeMs() + KEY_REPEAT_RATE;
		}
		Brew_flushDisplay();
		if (Brew_quitRequested())
			break;
		if (vclock || (int32_t)(Plat_uptimeMs() - nextTick) >= 0) {
			if (vclock)
				Plat_setVirtualClock(1, 1000 + (uint32_t)tick * TICK_MS);
			if (pipeMode && !pipe_tick(tick))
				break;
			for (int i = 0; i < nScriptKeys; i++)
				if (scriptKeys[i].tick == tick)
					App_handleEvent(app, EVT_KEY, scriptKeys[i].key, 0);
			App_tick(app);
			/* App_tick re-armed the 15 ms timer at its end (ISHELL_SetTimer in 0x1208); the shell's deferred
			 * screen update happened after that, inside those 15 ms, so the present must not delay the next tick. */
			nextTick = Plat_uptimeMs() + (fast ? FAST_TICK_MS : TICK_MS);
			Brew_flushDisplay();
			for (int i = 0; i < nShotTicks; i++)
				if (shotTicks[i] == tick)
					write_shot(tick);
			if (++tick == maxTicks) {
				write_shot(tick);
				break;
			}
		} else {
			Plat_delay(1);
		}
	}

	App_handleEvent(app, EVT_APP_STOP, 0, 0);
	App_destroy(app);
	Brew_shutdown();
	Plat_shutdown();
	return 0;
}
