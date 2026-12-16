#ifndef OE_SETTINGS_H
#define OE_SETTINGS_H
#include "game.h"

void Settings_load(int w, int h);
int Settings_chooseLanguage(Applet *app);
void Settings_addOptions(Menu *menu, int menuId);
int Settings_select(MenuSystem *ms, int item);
int Settings_hudScale(void);
void Canvas_updateLayout(Canvas *cv);
int App_resize(Applet *app, int w, int h);
#endif
