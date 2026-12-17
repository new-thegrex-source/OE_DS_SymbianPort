/*
 * Orcs & Elves DS: the cartridge's map table and texts.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ds_local.h"
#include "nds.h"
#include "oe_zip.h"
#include "oe_lang.h"
#include "core_local.h"

/* DS Render_beginLoadMap (0x02042364): name = table[mapId - 6000] (0x0206d84c), and the map's
 * string group (0x0206b6bc), the index of strings/<language>/map_<name>.bin among the groups */
static const struct {
	const char	*name;
	int			group;
} dsMaps[DS_NUM_MAPS] = {
	{ "map_m01", 7 }, { "map_m02", 8 }, { "map_m03", 9 }, { "map_lava", 6 }, { "map_bug", 3 },
	{ "map_m04", 10 }, { "map_m05", 11 }, { "map_forge", 4 }, { "map_m06", 12 }, { "map_m07", 13 },
	{ "map_m08", 14 }, { "map_hub", 5 }, { "map_menu", 15 }, { "map_test", 16 },
};

const char *DsMap_name(int mapId)
{
	int i = mapId - DS_MAP_FIRST;
	return i >= 0 && i < DS_NUM_MAPS ? dsMaps[i].name : NULL;
}

int DsMap_stringGroup(int mapId)
{
	int i = mapId - DS_MAP_FIRST;
	return i >= 0 && i < DS_NUM_MAPS ? dsMaps[i].group : -1;
}

/* Nds_read handles NitroFS and optional LZ10. The InputStream owns the
 * returned block and releases it on InputStream_close. */
int DsFile_open(InputStream *is, const char *path)
{
	size_t size = 0;
	InputStream_close(is);
	is->size = 0;
	if (Nds_read(path, &is->data, &size) || !size) {
		InputStream_close(is);
		App_setErrorStr(is->app, "Missing DS file %s", path);
		return 0;
	}
	is->size = (int)size;
	return 1;
}

/* ------------------------------------------------------------ script commands */

/* The DS numbers its script commands (DS ScriptThread_executeEvent 0x0204d388, which logs their
 * names "EV_...") like the BREW game up to 0x38; it put a data command at 0x39, so from 0x3a on
 * each is the BREW one plus 1; 0x67 is a SHOW that wakes its monster and 0x77 a sprite move with
 * a flag of its own; 0x69..0x76 are new. The map's commands are turned into the BREW numbers when
 * loaded (the BREW code, which also looks for some by number, then runs them); the new ones keep
 * theirs (DS_OP_*). */
int DsScript_brewOp(int op)
{
	if (op <= 0x38)
		return op;					/* (0x35, 0x36, 0x38: the cinematic camera, both) */
	if (op == 0x39)
		return DS_OP_DATA;			/* a DS data command, not run */
	if (op <= 0x66)
		return op - 1;				/* (0x62 EV_SHOWHAMMERCUES is BREW's 0x61 "timestamp") */
	if (op == 0x67)
		return DS_OP_SHOWWAKE;
	if (op == 0x68)
		return DS_OP_DATA;
	if (op == 0x76)
		return DS_OP_REQITEM_DLG; /* same range as 0x26, with dialog on failure */
	if (op == 0x77)
		return DS_OP_LERPSPRITE77;
	return op;						/* 0x69..0x75: the DS's own */
}

/* ------------------------------------------------------------ texts */

/* a loaded group: its bytes (the strings, NUL-terminated one after the other) and where each starts */
typedef struct {
	char		name[32];
	int russian;
	char		*data;
	const char	**strings;
	int			count;
} dsStringGroup_t;

#define DS_MAX_GROUPS 48 /* 14 maps plus UI and entity text. Strings may be retained by the UI. */

static dsStringGroup_t	dsGroups[DS_MAX_GROUPS];

/* The DS marks where words may break with '-' inside them ("En-trance"); the BREW text code would
 * print it. A '-' between two letters goes; "--" stays as one real hyphen. */
static int ds_letter(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static void ds_unhyphenate(char *s)
{
	char *start = s, *o = s;
	for (; *s; s++) {
		if (s[0] == '-' && s[1] == '-') {
			*o++ = '-';
			s++;
			continue;
		}
		if (s[0] == '-' && o > start && ds_letter(o[-1]) && ds_letter(s[1]))
			continue;
		*o++ = *s;
	}
	*o = 0;
}

static dsStringGroup_t *ds_group(const char *group, int russian)
{
	char path[64];
	int i, size, n, k;
	dsStringGroup_t *g = NULL;

	for (i = 0; i < DS_MAX_GROUPS; i++) {
		if (dsGroups[i].data && dsGroups[i].russian == russian && !strcmp(dsGroups[i].name, group))
			return &dsGroups[i];
		if (!dsGroups[i].data && !g)
			g = &dsGroups[i];
	}
	if (!g)
		return NULL;
	if (russian) {
        snprintf(path, sizeof path, "ds/%s.bin", group);
        g->data = (char *)oe_zip_read("russian.zip", path, &size);
        if (!g->data || size < 1 || size > 65536 || g->data[size-1] != 0) {
            free(g->data);
            g->data = NULL;
            return ds_group(group, 0);
        }
    } else {
        unsigned char *bytes;
        size_t length;
        snprintf(path, sizeof path, "strings/English/%s.bin", group);
        if (Nds_read(path, &bytes, &length)) return NULL;
        g->data = (char *)bytes;
        size = (int)length;
    }
    g->russian = russian;
	for (n = 0, k = 0; k < size; k++)
		n += g->data[k] == 0;
	if (size > 0 && g->data[size - 1] != 0)
		n++;
	g->strings = calloc((size_t)n + 1, sizeof(*g->strings));
	if (!g->strings) {
		free(g->data);
		g->data = NULL;
		return NULL;
	}
	for (n = 0, k = 0; k < size; n++) {
		int start = k;
		while (k < size && g->data[k] != 0)
			k++;
		k++;
		g->strings[n] = g->data + start;
		if (!russian) ds_unhyphenate(g->data + start);	/* (shorter in place: after its end was found) */
	}
	g->count = n;
	snprintf(g->name, sizeof g->name, "%s", group);
	return g;
}

int DsStrings_count(const char *group)
{
	dsStringGroup_t *g = ds_group(group, oe_ru_active());
	return g ? g->count : 0;
}

const char *DsStrings_get(const char *group, int index)
{
	dsStringGroup_t *g = ds_group(group, oe_ru_active());
	return g && index >= 0 && index < g->count ? g->strings[index] : "";
}

/* Retained names are referenced from entity, HUD and combat structures.
 * A language switch must keep their addresses stable. */
char *DsStrings_copy(const char *group, int index)
{
    const char *selected = DsStrings_get(group, index);
    size_t n = strlen(selected);
    if (oe_ru_available()) {
        dsStringGroup_t *other = ds_group(group, !oe_ru_active());
        if (other && index >= 0 && index < other->count) {
            size_t alt = strlen(other->strings[index]);
            if (alt > n) n = alt;
        }
    }
    char *text = malloc(n+1);
    if (text) strcpy(text, selected);
    return text;
}

void DsStrings_refresh(Applet *app)
{
    if (app->entityDefs) {
        for (int i = 0; i < app->entityDefs->numDefs; i++) {
            EntityDef *d = &app->entityDefs->defs[i];
            if (d->name) strcpy(d->name, DsStrings_get("EntityStrings", d->dsText[0]));
            if (d->longName) strcpy(d->longName, DsStrings_get("EntityStrings", d->dsText[1]));
            if (d->description) strcpy(d->description, DsStrings_get("EntityStrings", d->dsText[2]));
        }
    }
    Render *r = app->render;
    const char *key = r ? DsMap_name(r->mapId) : NULL;
    if (key && r->mapStrings) {
        for (int i=0; i<r->numMapStrings; ++i)
            strcpy(r->mapStrings[i], DsStrings_get(key, i));
        snprintf(r->mapName, sizeof r->mapName, "%s", DsStrings_get(key, 1));
    }
}

void DsStrings_free(void)
{
	int i;
	for (i = 0; i < DS_MAX_GROUPS; i++) {
		free(dsGroups[i].data);
		free((void *)dsGroups[i].strings);
		memset(&dsGroups[i], 0, sizeof dsGroups[i]);
	}
}

/* Emitter ids and falloff radii come from the BSP and the DS sound
 * headers. Keep the scheduling separate from combat randomness. */
static uint32_t emitterDelay(const DsEmitter *e, uint32_t now)
{
	unsigned lo = e->minDelay, hi = e->maxDelay;
	uint32_t n = (now ^ ((uint32_t)e->id << 16)) * 1664525u + 1013904223u;
	return 100 * lo + (hi > lo ? n % (100 * (hi - lo)) : 0);
}

void DsAudio_prepare(Render *r)
{
	unsigned char *headers = NULL;
	size_t size = 0;
	uint32_t now = (uint32_t)g_app->tickTime;
	if (!r->dsEmitterCount)
		return;
	if (Nds_read("sounds/headers.bin", &headers, &size) || size < 4) {
		free(headers);
		r->dsEmitterCount = 0;
		return;
	}
	for (int i = 0; i < r->dsEmitterCount; ++i) {
		DsEmitter *e = &r->dsEmitters[i];
		const unsigned char *h;
		uint32_t flags;
		e->channel = -1;
		e->media = NULL;
		e->gain = 0;
		if (e->id >= 292 || e->id >= (size - 4) / 24)
			continue;
		h = headers + 4 + e->id * 24;
		flags = (uint32_t)core_le32(h);
		if (!e->volume && !e->pan) {
			e->volume = (uint8_t)(flags & 31);
			e->pan = (uint8_t)((flags >> 5) & 31);
		}
		e->gain = h[4];
		e->minDelay = (uint16_t)((flags >> 10) & 1023);
		e->maxDelay = (uint16_t)((flags >> 20) & 1023);
		e->due = now + emitterDelay(e, now);
	}
	free(headers);
}

static int emitterOwns(Sound *snd, DsEmitter *e)
{
	int ch = e->channel;
	return (unsigned)ch < 10 && e->media && snd->channels[ch].media == e->media &&
	       snd->channels[ch].resId == 10000 + e->id;
}

static void emitterOff(Sound *snd, DsEmitter *e)
{
	if (emitterOwns(snd, e))
		Sound_freeChannel(snd, e->channel);
	e->channel = -1;
	e->media = NULL;
}

void DsAudio_stop(Render *r)
{
	for (int i = 0; i < r->dsEmitterCount; ++i)
		emitterOff(g_app->sound, &r->dsEmitters[i]);
}

/* The S60 output is mono. The two DS radii bound the full-volume area
 * and the audible area. Use squared distance as in ARM9 0x020531bc. */
static int emitterVolume(Canvas *cv, DsEmitter *e, int volume)
{
	int v = (volume * e->gain + 64) / 128;
	if (e->x || e->y) {
		int dx = e->x * 64 + 32 - cv->viewX;
		int dy = e->y * 64 + 32 - cv->viewY;
		int dist = dx * dx + dy * dy;
		int far2 = e->pan * e->pan * 4096;
		int near2 = e->volume * e->volume * 4096;
		if (dist > far2)
			return 0;
		if (dist > near2)
			v = v * (far2 - dist) / (far2 - near2);
	}
	return v;
}

void DsAudio_tick(Applet *app)
{
	Sound *snd = app->sound;
	Render *r = app->render;
	Canvas *cv = app->canvas;
	uint32_t now = (uint32_t)app->tickTime;
	int state = cv->state, active = 0;
	if (!r->dsEmitterCount)
		return;
	if (!snd->enabled || !snd->volume || Sound_isMusicPlaying(snd) ||
	    !(state == 3 || state == 4 || state == 5 || state == 7 || state == 8 || state == 20 || state == 21)) {
		DsAudio_stop(r);
		return;
	}
	for (int i = 0; i < r->dsEmitterCount; ++i) {
		DsEmitter *e = &r->dsEmitters[i];
		if (e->channel >= 0) {
			if (!emitterOwns(snd, e) || !Audio_isPlaying(e->channel)) {
				e->channel = -1;
				e->media = NULL;
				e->due = now + emitterDelay(e, now);
			} else {
				int v = emitterVolume(cv, e, snd->volume);
				if (!v || !(r->dsEmitterFlags[i >> 3] & (1 << (i & 7)))) {
					emitterOff(snd, e);
					continue;
				}
				Audio_setVolume(e->channel, v);
				active++;
			}
		}
	}
	/* Reserve seven of ten mixer channels for combat, music and UI. Never
	 * set the media loop flag. A source must still be audible on replay. */
	for (int i = 0; i < r->dsEmitterCount && active < 3; ++i) {
		DsEmitter *e = &r->dsEmitters[i];
		int ch, v;
		if (!e->gain || e->channel >= 0 || (int32_t)(now - e->due) < 0 ||
		    !(r->dsEmitterFlags[i >> 3] & (1 << (i & 7))))
			continue;
		v = emitterVolume(cv, e, snd->volume);
		if (!v)
			continue;
		Sound_play(snd, 10000 + e->id, 0, 0, v);
		ch = snd->curChannel;
		if (ch < 0)
			break;
		if (!snd->channels[ch].media) {
			e->due = now + 1000;
			continue;
		}
		e->channel = (int8_t)ch;
		e->media = snd->channels[ch].media;
		Audio_setVolume(ch, v);
		active++;
	}
}
