/* Optional Russian BREW resources built by tools/build_russian.py. */
#include "oe_lang.h"
#include "oe_zip.h"
#include "game/core_local.h"
#include "game/ds_local.h"

enum { LABEL_COUNT = 7, MAP_COUNT = 256, GLYPHS = 66 };
enum { FILE_COUNT = 5 };
static const char *const keys[LABEL_COUNT] = {
	"language", "russian", "english", "back", "original", "select", "hud"
};
static const char *const english[LABEL_COUNT] = {
	"Language", "Russian", "English", "Back", "Original", "Select language", "HUD scale"
};
static const int ids[FILE_COUNT] = {0, 5022, 5038, 5165, 5117};
static const char *const files[FILE_COUNT] = {
	"strings.bin", "Font.bmp", "Font_LG.bmp", "intro.bmp", "ending.bmp"
};
static struct {
	int active;
	uint8_t *data[FILE_COUNT], *labels;
	int size[FILE_COUNT];
	const char *text[LABEL_COUNT];
	int mapId;
	char mapName[18];
	char *mapEnglish[MAP_COUNT];
	char *entityEnglish[200][3];
} ru;

static int validBitmap(const uint8_t *p, int size, int w, int h)
{
	int start, colors;
	if (size < 54 || p[0] != 'B' || p[1] != 'M' || core_le32(p + 14) != 40 ||
	    core_le32(p + 18) != w || core_le32(p + 22) != h ||
	    core_le16(p + 28) != 8 || core_le32(p + 30) != 0)
		return 0;
	start = core_le32(p + 10);
	colors = core_le32(p + 46);
	if (!colors)
		colors = 256;
	return colors > 0 && colors <= 256 && start >= 54 + colors * 4 && start <= size - w*h;
}

/* Keep the set of text IDs separate from the binary BAR resources. */
static int textResource(int id)
{
	switch (id) {
	case 5041: case 5110: case 5114: case 5115: case 5118:
	case 5133: case 5142: case 5151: case 5176:
		return 1;
	default:
		return 0;
	}
}

/* Preserve the order and types of the original format arguments. */
static int sameFormat(const char *src, const char *dst)
{
	for (;;) {
		src = strchr(src, '%');
		dst = strchr(dst, '%');
		if (!src || !dst)
			return src == dst;
		src++;
		dst++;
		while (*src && strchr("+-0#123456789.hl", *src))
			if (*src++ != *dst++)
				return 0;
		if (*src != *dst)
			return 0;
		if (!*src)
			return 1;
		src++;
		dst++;
	}
}

/* Keys are BAR text IDs, MOD byte offsets, BSP and entity field indices. */
static int validStrings(const uint8_t *p, int size)
{
	int count, prev = 0;
	if (!p || size < 12)
		return 0;
	count = core_le32(p);
	if (count < 1 || count > (size-4)/8)
		return 0;
	for (int i = 0; i < count; i++) {
		int id = core_le32(p + 4 + 8*i);
		int a = core_le32(p + 8 + 8*i);
		int b = i+1 == count ? size : core_le32(p + 16 + 8*i);
		if (id <= prev || a < 4 + 8*count || b <= a || b > size ||
		    p[b-1] != 0 || memchr(p+a, 0, (size_t)(b-a-1)))
			return 0;
		if (id >= 0x50000000) {
			if (id >= 0x50000000 + 4*200 || (id & 3) > 2 || b-a > ((id & 3) == 2 ? 512 : 32))
				return 0;
		} else if (id >= 0x40000000) {
			if (id >= 0x40000000 + 11*1024 || (id & 1023) >= MAP_COUNT ||
			    b-a > ((id & 1023) ? 1024 : 17))
				return 0;
		} else if (id >= 0x20000) {
			if ((size_t)id >= g_mod.size || b-a > 512 ||
			    !sameFormat(ModData_str(&g_mod, (uint32_t)id), (const char *)p + a))
				return 0;
		} else if (!textResource(id) || b-a > 4096) {
			return 0;
		}
		prev = id;
	}
	return 1;
}

static const char *lookup(uint32_t key)
{
	const uint8_t *p = ru.data[0];
	int lo = 0, hi = p ? core_le32(p) : 0;
	while (lo < hi) {
		int mid = lo + (hi-lo)/2;
		uint32_t id = (uint32_t)core_le32(p + 4 + 8*mid);
		if (key == id)
			return (const char *)p + core_le32(p + 8 + 8*mid);
		if (key < id)
			hi = mid;
		else
			lo = mid + 1;
	}
	return NULL;
}

static int readLabels(void)
{
	int size, pos = 4 + GLYPHS;
	ru.labels = oe_zip_read("russian.zip", "labels.bin", &size);
	if (!ru.labels || size <= pos || memcmp(ru.labels, "OER1", 4))
		return 0;
	for (int i = 4; i < pos; i++)
		if (ru.labels[i] < 33 || ru.labels[i] >= 0xc0)
			return 0;
	for (int i = 0; i < LABEL_COUNT; i++) {
		if (pos >= size || !ru.labels[pos])
			return 0;
		ru.text[i] = (const char *)ru.labels + pos;
		pos += (int)strlen(ru.text[i]) + 1; /* oe_zip_read appends a spare NUL */
	}
	return pos == size;
}

static const char *modLabel(uint32_t off)
{
	return ru.active && off >= 0x20000u ? lookup(off) : NULL;
}

void oe_ru_close(void)
{
	g_mod.translate = NULL;
	for (int i = 0; i < FILE_COUNT; i++)
		free(ru.data[i]);
	free(ru.labels);
	memset(&ru, 0, sizeof(ru));
}

void oe_ru_open(void)
{
	oe_ru_close();
	if (readLabels()) {
		for (int i = 0; i < 3; i++)
			ru.data[i] = oe_zip_read("russian.zip", files[i], &ru.size[i]);
		if (validStrings(ru.data[0], ru.size[0]) &&
		    validBitmap(ru.data[1], ru.size[1], 144, 120) &&
		    validBitmap(ru.data[2], ru.size[2], 208, 170)) {
			g_mod.translate = modLabel;
			return;
		}
	}
	oe_ru_close();
}

int oe_ru_available(void) { return ru.labels != NULL; }
int oe_ru_active(void) { return ru.active; }

const unsigned char *oe_ru_resource(int id, size_t *size)
{
	/* Native Latin pixels are identical. Keep the extra rows for language
	 * selection and custom map names even with English game text. */
	if (ru.labels) {
		for (int i = 1; i < (ru.active ? FILE_COUNT : 3); i++)
			if (id == ids[i]) {
				/* Load story strips only if their pages are requested. */
				if (i >= 3 && !ru.data[i]) {
					ru.data[i] = oe_zip_read("russian.zip", files[i], &ru.size[i]);
					if (!validBitmap(ru.data[i], ru.size[i], 176, 176 * (i == 3 ? 4 : 5))) {
						free(ru.data[i]);
						ru.data[i] = NULL;
						return NULL;
					}
				}
				if (size)
					*size = (size_t)ru.size[i];
				return ru.data[i];
			}
		if (ru.active && textResource(id)) {
			const char *text = lookup((uint32_t)id);
			if (text && size)
				*size = strlen(text);
			return (const unsigned char *)text;
		}
	}
	return NULL;
}

const char *oe_ru_label(const char *key)
{
	for (int i = 0; i < LABEL_COUNT; i++)
		if (strcmp(key, keys[i]) == 0)
			return ru.labels ? ru.text[i] : english[i];
	return "";
}

unsigned char oe_ru_glyph(unsigned int codepoint)
{
	if (codepoint >= 32 && codepoint <= 126)
		return (uint8_t)codepoint;
	if (ru.labels) {
		if (codepoint >= 0x410 && codepoint <= 0x44f)
			return ru.labels[4 + codepoint - 0x410];
		if (codepoint == 0x401 || codepoint == 0x451)
			return ru.labels[4 + (codepoint == 0x401 ? 64 : 65)];
	}
	return '?';
}

unsigned char oe_ru_upper(unsigned char glyph)
{
	if (glyph >= 'a' && glyph <= 'z')
		return glyph - 32;
	if (ru.labels && glyph >= 0x91 && glyph < 0xc0) {
		const uint8_t *map = ru.labels + 4;
		if (glyph == map[65])
			return map[64];
		for (int i = 32; i < 64; i++)
			if (glyph == map[i])
				return map[i - 32];
	}
	return glyph;
}

static const char *mapText(int index)
{
	if (ru.mapId < 6000 || ru.mapId > 6010 || index < 0 || index >= MAP_COUNT)
		return NULL;
	return lookup(0x40000000u + (ru.mapId - 6000) * 1024 + index);
}

static void refreshMapName(char *name)
{
	const char *s = ru.active ? mapText(0) : NULL;
	strcpy(name, s && strlen(s) <= 16 ? s : ru.mapName);
}

void oe_ru_map_name(int id, char *name)
{
	ru.mapId = id;
	memset(ru.mapEnglish, 0, sizeof(ru.mapEnglish));
	strcpy(ru.mapName, name);
	refreshMapName(name);
}

/* The engine retains pointers into both BSP and entity strings. Reserve
 * space for either language and store the English source after the visible
 * string. Each pair is freed in a single allocation by its original owner. */
static char *copyText(const char *src, size_t n, const char *s, char **original)
{
	size_t m = s ? strlen(s) : 0;
	size_t cap = (m > n ? m : n) + 1;
	char *str = malloc(cap + (s ? n + 1 : 0));
	if (original)
		*original = NULL;
	if (!str)
		return NULL;
	memcpy(str, src, n);
	str[n] = 0;
	if (s && original && sameFormat(str, s)) {
		*original = str + cap;
		memcpy(str + cap, str, n + 1);
		if (ru.active)
			strcpy(str, s);
	}
	return str;
}

char *oe_ru_map_copy(int index, const char *src, int len)
{
	const char *s = mapText(index + 1);
	return copyText(src, len > 0 ? (size_t)len : 0, s, s ? &ru.mapEnglish[index] : NULL);
}

static const char *entityText(int index, int field)
{
	return lookup(0x50000000u + index * 4 + field);
}

char *oe_ru_entity_copy(int index, int field, const char *src)
{
	return copyText(src, strlen(src), entityText(index, field), &ru.entityEnglish[index][field]);
}

static void refreshText(Applet *app)
{
    DsStrings_refresh(app);
    if (app->game)
        Game_refreshLevelNames(app->game);
	/* Combat caches pointers into MOD at startup. */
	if (app->combat && g_mod.data) {
		const uint8_t *p = ru.data[0];
		for (int j = 0; j < core_le32(p); j++) {
			uint32_t id = (uint32_t)core_le32(p + 4 + 8*j);
			char *en, *local, *old, *updated;
			if (id < 0x20000u || id >= g_mod.size)
				continue;
			en = (char *)g_mod.data + id;
			local = (char *)p + core_le32(p + 8 + 8*j);
			old = ru.active ? en : local;
			updated = ru.active ? local : en;
			for (int i = 0; i < 66; i++)
				if (app->combat->monsterNames[i] == old)
					app->combat->monsterNames[i] = updated;
			if (app->game)
				for (int i = 0; i < app->game->numEntities; i++)
					if (app->game->entities[i].name == old)
						app->game->entities[i].name = updated;
		}
	}
	if (app->hud && app->hud->app) {
		Hud_freeBarks(app->hud);
		Hud_loadWandChats(app->hud);
	}
}

int oe_ru_set(int useRussian)
{
	if (useRussian && !ru.labels)
		return 0;
	if (!!useRussian != ru.active) {
		ru.active = !!useRussian;
		if (g_app)
			refreshText(g_app);
	}
	return 1;
}
