/* Symbian display and locale options are separate from BREW save data. */
#include "settings.h"
#include "oe_lang.h"

enum { CHOOSE_FIRST = 1, CHOOSE_OPTIONS, ACTION_LANGUAGE = 3001, ACTION_HUD };
static int chooser, selectedRu, preferredScale;

static int scaleLimit(int w, int h)
{
    int scale;
    if (!((w >= 240 && h >= 320) || (w >= 320 && h >= 240))) return 100;
    /* Keep room for the original 176-wide gauge, notifications and subtitles. */
    for (scale = 200; scale > 100; scale -= 25)
        if (w * 100 >= 176 * scale && (h - 21) * 100 >= 146 * scale) return scale;
    return 100;
}

int Settings_hudScale(void)
{
    int limit = scaleLimit(g_app->cxScreen, g_app->cyScreen);
    return preferredScale < limit ? preferredScale : limit;
}

void Settings_load(int w, int h)
{
    uint8_t *data = NULL;
    size_t n = 0;
    chooser = oe_ru_available() ? CHOOSE_FIRST : 0;
    selectedRu = 0;
    preferredScale = scaleLimit(w, h) >= 175 ? 150 : 100;
    if (Plat_fileRead("Display.cfg", &data, &n) == 0) {
        if (n == 6 && !memcmp(data, "OES\1", 4) && data[4] <= 1 &&
            data[5] >= 100 && data[5] <= 200 && data[5] % 25 == 0) {
            preferredScale = data[5];
            if (oe_ru_set(data[4])) chooser = 0;
        }
        free(data);
    }
}

static void saveSettings(void)
{
    uint8_t data[] = { 'O', 'E', 'S', 1, 0, 0 };
    data[4] = (uint8_t)oe_ru_active();
    data[5] = (uint8_t)preferredScale;
    if (Plat_fileWrite("Display.cfg", data, sizeof data))
        Oe_warn("Could not save Display.cfg");
}

static void addOption(Menu *m, const char *label, const char *value, int action)
{
    MenuSystem_addItem(m, (char *)label, (char *)value, 0, action, 0xff, NULL);
}

static const char *scaleText(void)
{
    static const char *const labels[] = {"100%", "125%", "150%", "175%", "200%"};
    return labels[(Settings_hudScale() - 100) / 25];
}

void Settings_addOptions(Menu *m, int menuId)
{
    if (menuId == 9 && oe_ru_available())
        addOption(m, oe_ru_active() ? oe_ru_label("language") : "Language",
                  oe_ru_active() ? oe_ru_label("russian") : "English", ACTION_LANGUAGE);
    if (scaleLimit(g_app->cxScreen, g_app->cyScreen) > 100)
        addOption(m, oe_ru_active() ? oe_ru_label("hud") : "HUD scale", scaleText(), ACTION_HUD);
}

int Settings_select(MenuSystem *ms, int item)
{
    MenuItem *it = &ms->items[item];
    if (it->action == ACTION_LANGUAGE) {
        chooser = CHOOSE_OPTIONS;
        selectedRu = oe_ru_active();
        return 1;
    }
    if (it->action == ACTION_HUD) {
        preferredScale = Settings_hudScale() + 25;
        if (preferredScale > scaleLimit(g_app->cxScreen, g_app->cyScreen)) preferredScale = 100;
        Canvas_updateLayout(g_app->canvas);
        strcpy(it->text2, scaleText());
        ms->dirty = 1;
        saveSettings();
        return 1;
    }
    return 0;
}

static void label(Canvas *cv, const char *text, int y, int large)
{
    Canvas_drawString(cv, (char *)text, cv->viewCenterX, y, 0x30, large);
}

/* Draw with the actual game font so Cyrillic works on English firmware too.
 * Do not advance the intro or pass the confirmation key to the next screen. */
int Settings_chooseLanguage(Applet *app)
{
    if (!chooser) return 0;
    Canvas *cv = app->canvas;
    int cx = cv->viewCenterX, cy = cv->screenH / 2 - cv->originY;
    int width = cv->screenW < 212 ? cv->screenW - 8 : 204;
    for (int i = 0; i < cv->numKeys; i++) {
        int key = (uint16_t)cv->keyQueue[i];
        if (key == AVK_UP || key == AVK_DOWN || key == AVK_LEFT || key == AVK_RIGHT ||
            key == AVK_2 || key == AVK_8) selectedRu ^= 1;
        else if (key == AVK_SELECT || key == AVK_5 || key == AVK_SOFT2 ||
                 ((key == AVK_SOFT1 || key == AVK_CLR) && chooser == CHOOSE_OPTIONS)) {
            if (key != AVK_SOFT1 && key != AVK_CLR) {
                if (!oe_ru_set(selectedRu)) continue;
                saveSettings();
            }
            if (chooser == CHOOSE_OPTIONS) {
                int row = app->menuSystem->selected;
                Menu_initMenu(app->menu, 9);
                app->menuSystem->dirty = 1;
                app->menuSystem->selected = row;
            }
            chooser = 0;
            cv->numKeys = 0;
            IDISPLAY_ClearScreen(0);
            return 0;
        }
    }
    cv->numKeys = 0;
    Gfx_resetClip(app);
    Gfx_setColor(app, (int)0xff110e09);
    Gfx_fillRect(app, -cv->originX, -cv->originY, cv->screenW, cv->screenH);
    Canvas_drawDialogFrame(cv, cx - width/2, cy - 59, width, 118, 0);
    label(cv, "Choose language", cy - 39, 0);
    label(cv, oe_ru_label("select"), cy - 25, 0);
    int y = cy + 2 + selectedRu * 26;
    Gfx_setColor(app, (int)0xff402213);
    Gfx_fillRect(app, cx - width/2 + 14, y - 11, width - 28, 22);
    Gfx_setColor(app, (int)0xfff3ce78);
    Gfx_drawRect(app, cx - width/2 + 14, y - 11, width - 29, 21);
    label(cv, "English", cy + 2, 1);
    label(cv, oe_ru_label("russian"), cy + 28, 1);
    if (chooser == CHOOSE_OPTIONS)
        label(cv, oe_ru_active() ? oe_ru_label("back") : "Back", cy + 48, 0);
    IDISPLAY_Update();
    return 1;
}
