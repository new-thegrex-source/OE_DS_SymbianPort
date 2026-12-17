/* Campaign files are independent of BREW record numbers. A new playthrough
 * starts with no world records, and a manual Save As clones the current
 * campaign, including the restart checkpoint and all previously visited maps.
 * Never touch the destination while browsing, confirming or playing the intro. */
#include <stdio.h>
#ifdef __SYMBIAN32__
#include "file_s60.h"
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
static int fresh, writeOK = 1;

static int valid(int slot) { return slot >= 0 && slot < SAVE_SLOT_COUNT; }
static int indexOf(int slot) { return valid(slot) ? slot : SAVE_SLOT_COUNT; }

/* Plat_dataPath returns a single reusable buffer. */
static int moveData(const char *from, const char *to)
{
#ifdef __SYMBIAN32__
	return OeS60_MoveData(from, to);
#else
	char src[512];
	snprintf(src, sizeof src, "%s", Plat_dataPath(from));
	return rename(src, Plat_dataPath(to)) == 0;
#endif
}

static char *recoverFile(char *name)
{
	if (!Plat_fileExists(name)) {
		char old[24];
		snprintf(old, sizeof old, "%s.old", name);
		if (Plat_fileExists(old)) moveData(old, name);
	}
	return name;
}

static char *saveName(int slot) { return recoverFile(saveNames[indexOf(slot)]); }

void SaveSlots_leave(void)
{
	active = target = SAVE_SLOT_NONE;
	fresh = 0;
	writeOK = 1;
}

int SaveSlots_active(void) { return active; }
int SaveSlots_choice(void) { return choice; }
int SaveSlots_fresh(void) { return fresh; }
int SaveSlots_lastWriteOK(void) { return writeOK; }
char *SaveSlots_name(void) { return saveName(active); }
char *SaveSlots_config(void) { return recoverFile(configs[indexOf(active)]); }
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
	writeOK = 1;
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
	writeOK = 0;
	if (Plat_fileExists(scratch) && Plat_fileRemove(scratch) != 0) return NULL;
	if (fresh) return scratch;
	if (!Plat_fileExists(src)) return valid(active) ? NULL : scratch;
#ifdef __SYMBIAN32__
	return OeS60_CopySave(src, scratch, SaveFile_totalSize()) ? scratch : NULL;
#else
	FILE *in, *out;
	int ok = 1;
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
#endif
}

/* Keep the previous config until the corresponding campaign has been
 * published. A failed rollback leaves a .old file recoverable on next use. */
typedef struct {
	char *name;
	char old[24];
	int existed;
} Backup;

static int replaceFile(Backup *backup, char *name, const char *path)
{
	backup->name = name;
	backup->existed = Plat_fileExists(name);
	snprintf(backup->old, sizeof backup->old, "%s.old", name);
	if (Plat_fileExists(backup->old)) {
		if (!backup->existed || Plat_fileRemove(backup->old) != 0) return 0;
	}
	if (backup->existed && !moveData(name, backup->old)) return 0;
	if (!moveData(path, name)) {
		if (backup->existed) moveData(backup->old, name);
		return 0;
	}
	return 1;
}

int SaveSlots_commitConfig(const char *configPath)
{
	Backup cfg;
	if (!configPath || !replaceFile(&cfg, SaveSlots_config(), configPath)) {
		writeOK = 0;
		return 0;
	}
	if (cfg.existed) Plat_fileRemove(cfg.old);
	return 1;
}

int SaveSlots_commit(int ok, const char *configPath)
{
	int dst = valid(target) ? target : active;
	Backup data, cfg;
	target = SAVE_SLOT_NONE;
	writeOK = 0;
	if (ok && configPath)
		ok = replaceFile(&cfg, recoverFile(configs[indexOf(dst)]), configPath);
	if (ok && !replaceFile(&data, saveName(dst), scratch)) {
		if (configPath && Plat_fileRemove(cfg.name) == 0 && cfg.existed)
			moveData(cfg.old, cfg.name);
		ok = 0;
	}
	if (!ok) {
		Plat_fileRemove(scratch);
		return 0;
	}
	if (data.existed) Plat_fileRemove(data.old);
	if (configPath && cfg.existed) Plat_fileRemove(cfg.old);
	active = dst;
	fresh = 0;
	writeOK = 1;
	return 1;
}
