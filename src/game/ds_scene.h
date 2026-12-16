#ifndef OEDS_SCENE_H
#define OEDS_SCENE_H
#include "game.h"
int DsScene_begin(Render *r);
int DsScene_active(void);
void DsScene_end(Render *r);
void DsScene_shutdown(void);
#endif
