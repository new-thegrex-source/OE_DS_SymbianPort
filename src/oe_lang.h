#ifndef OE_LANG_H
#define OE_LANG_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Load once after Brew_init locates the game data.  English is the default.
 * Call oe_ru_set before App_create, or between ticks and rebuild the menu. */
int oe_ru_available(void);
int oe_ru_active(void);
int oe_ru_set(int useRussian);

/* The chooser can show Russian even before selecting a language. */
const char *oe_ru_label(const char *key);
unsigned char oe_ru_glyph(unsigned int codepoint);
unsigned char oe_ru_upper(unsigned char glyph);

/* BREW resource hooks. All returned pointers live until oe_ru_close. */
void oe_ru_open(void);
void oe_ru_close(void);
const unsigned char *oe_ru_resource(int id, size_t *size);

/* Original map IDs select translations, zero preserves external maps. */
void oe_ru_map_name(int id, char *name);
char *oe_ru_map_copy(int index, const char *src, int len);

struct Game;
void Game_refreshLevelNames(struct Game *game);
char *oe_ru_entity_copy(int index, int field, const char *src);

#ifdef __cplusplus
}
#endif
#endif
