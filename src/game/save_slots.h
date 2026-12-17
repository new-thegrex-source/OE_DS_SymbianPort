#ifndef OEDS_SAVE_SLOTS_H
#define OEDS_SAVE_SLOTS_H

#include <stdint.h>

/* Zero-based campaign selection. The BREW player's two 400-byte records
 * inside each file are the current position and the restart checkpoint. */
enum {
	SAVE_SLOT_COUNT = 3,
	SAVE_SLOT_NONE = -1,
	SAVE_SLOT_BAD = -1,
	SAVE_SLOT_EMPTY = 0,
	SAVE_SLOT_OK = 1,
	SAVE_SLOT_META = 384,
	SAVE_SLOT_MAGIC = 0x44535331  /* DSS1 */
};
enum {
	MENU_SLOT_ERASE = 6, MENU_SLOT_ACTION = 7, MENU_SLOTS = 8,
	MENU_SLOT_SAVE = 0x6f, MENU_SLOT_LOAD = 0x74, MENU_SLOT_REPLACE = 0x75
};

void SaveSlots_leave(void);
int SaveSlots_active(void);
int SaveSlots_choice(void);
void SaveSlots_choose(int slot);
void SaveSlots_new(void);
int SaveSlots_load(void);
void SaveSlots_saveAs(void);
int SaveSlots_info(int slot, int *mapId, int *level, uint32_t *collectibles);
uint32_t SaveSlots_collectibles(void);
int SaveSlots_fresh(void);
char *SaveSlots_name(void);
char *SaveSlots_config(void);
char *SaveSlots_stage(void);
int SaveSlots_commit(int ok, const char *configPath);
int SaveSlots_commitConfig(const char *configPath);
int SaveSlots_lastWriteOK(void);

#endif
