/* Campaign files are independent of BREW record numbers. A new playthrough
 * starts with no world records, and a manual Save As clones the current
 * campaign, including the restart checkpoint and all previously visited maps.
 * Never touch the destination while browsing, confirming or playing the intro. */
#include <stdio.h>
#ifdef __SYMBIAN32__
#include <unistd.h>
#endif
#include "game.h"
#include "ds_local.h"
#include "save_slots.h"

/* The last pair is for Change Map from the title screen. A developer map
 * must never autosave into a real campaign by default. */
static char saveNames[][16] = { "SaveData1", "SaveData2", "SaveData3", "SaveDataDev" };
static char configs[][16] = { "Config1", "Config2", "Config3", "Config" };
static char scratch[] = "SaveData.tmp";
static int active = SAVE_SLOT_NONE, choice, target = SAVE_SLOT_NONE;
static int fresh, writeOK;

static int valid(int slot) { return slot >= 0 && slot < SAVE_SLOT_COUNT; }
static int indexOf(int slot) { return valid(slot) ? slot : SAVE_SLOT_COUNT; }

/* Plat_dataPath returns a single reusable buffer. */
static int moveData(const char *from, const char *to)
{
	char src[512];
	snprintf(src, sizeof src, "%s", Plat_dataPath(from));
	return rename(src, Plat_dataPath(to)) == 0;
}

static char *saveName(int slot)
{
	char *name = saveNames[indexOf(slot)];
	if (!Plat_fileExists(name)) {
		char old[24];
		snprintf(old, sizeof old, "%s.old", name);
		if (Plat_fileExists(old)) moveData(old, name);
	}
	return name;
}

void SaveSlots_leave(void)
{
	active = target = SAVE_SLOT_NONE;
	fresh = 0;
}

int SaveSlots_active(void) { return active; }
int SaveSlots_choice(void) { return choice; }
int SaveSlots_fresh(void) { return fresh; }
int SaveSlots_lastWriteOK(void) { return writeOK; }
char *SaveSlots_name(void) { return saveName(active); }
char *SaveSlots_config(void) { return configs[indexOf(active)]; }
void SaveSlots_choose(int slot) { if (valid(slot)) choice = slot; }

void SaveSlots_new(void)
{
	active = choice;
	target = SAVE_SLOT_NONE;
	fresh = 1;
}

int SaveSlots_load(void)
{
	if (SaveSlots_info(choice, NULL, NULL, NULL) != SAVE_SLOT_OK) return 0;
	active = choice;
	target = SAVE_SLOT_NONE;
	fresh = 0;
	return 1;
}

void SaveSlots_saveAs(void)
{
	target = choice;
}

/* Small preview stored in unused player-record padding. The actual DS
 * inventory is serialized by Player_saveState using the PC port's DSX1. */
int SaveSlots_info(int slot, int *mapId, int *level, uint32_t *collectibles)
{
	File f;
	int map, rank, magic, duplicate;
	uint32_t found;
	char *name = saveName(slot);

	if (!Plat_fileExists(name)) return SAVE_SLOT_EMPTY;
	File_ctor(&f, g_app);
	if (!File_openRead(&f, name)) return SAVE_SLOT_BAD;
	if (IFILE_Size(f.file) != SaveFile_totalSize()) {
		File_dtor(&f, 0);
		return SAVE_SLOT_BAD;
	}
	map = Stream_readShort(&f);
	InputStream_seek(&f, _SEEK_START, SAVE_SLOT_META);
	magic = Stream_readInt(&f);
	duplicate = Stream_readInt(&f);
	rank = Stream_readInt(&f);
	found = (uint32_t)Stream_readInt(&f);
	File_dtor(&f, 0);
	if (f.error || magic != SAVE_SLOT_MAGIC || duplicate != map ||
	    map < DS_MAP_FIRST || map >= DS_MAP_FIRST + DS_NUM_MAPS || rank < 1 || rank > 255)
		return SAVE_SLOT_BAD;
	if (mapId) *mapId = map;
	if (level) *level = rank;
	if (collectibles) *collectibles = found;
	return SAVE_SLOT_OK;
}

uint32_t SaveSlots_collectibles(void)
{
	uint32_t all = 0, found;
	for (int i = 0; i < SAVE_SLOT_COUNT; i++)
		if (SaveSlots_info(i, NULL, NULL, &found) == SAVE_SLOT_OK) all |= found;
	return all;
}

/* Stage writes in the same directory. Copy in small blocks instead of
 * keeping a second, several-hundred-kilobyte world file on the phone heap. */
char *SaveSlots_stage(void)
{
	char *src = saveName(active);
	FILE *in, *out;
	int ok = 1;
	writeOK = 0;
	if (Plat_fileExists(scratch) && Plat_fileRemove(scratch) != 0) return NULL;
	if (fresh || !Plat_fileExists(src)) return scratch;
	in = fopen(Plat_dataPath(src), "rb");
	if (!in) return NULL;
	out = fopen(Plat_dataPath(scratch), "wb");
	if (!out) {
		fclose(in);
		return NULL;
	}
	for (int left = SaveFile_totalSize(); left > 0;) {
		unsigned char buf[4096];
		size_t n = left < (int)sizeof buf ? (size_t)left : sizeof buf;
		if (fread(buf, 1, n, in) != n || fwrite(buf, 1, n, out) != n) {
			ok = 0;
			break;
		}
		left -= (int)n;
	}
	if (fclose(out) != 0) ok = 0;
	fclose(in);
	return ok ? scratch : NULL;
}

int SaveSlots_commit(int ok)
{
	int dst = valid(target) ? target : active;
	char *name = saveName(dst);
	char old[24];
	int existed = Plat_fileExists(name);
	target = SAVE_SLOT_NONE;
	if (!ok) return 0;
	snprintf(old, sizeof old, "%s.old", name);
	if (existed) {
		if (Plat_fileExists(old) && Plat_fileRemove(old) != 0) return 0;
		if (!moveData(name, old)) return 0;
	}
	if (!moveData(scratch, name)) {
		if (existed) moveData(old, name);
		return 0;
	}
	if (existed) Plat_fileRemove(old);
	active = dst;
	fresh = 0;
	writeOK = 1;
	return 1;
}
