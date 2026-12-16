/* DS gallery. The ROM supplies the image pixels, palette and English title.
 * Keep just the selected 8-bit image in memory, including across rotation. */
#include "ds_gallery.h"
#include "core_local.h"
#include "ds_local.h"
#include "nds.h"
#include "oe_lang.h"
#include "save_slots.h"

enum { COUNT = 15, ALL_PHOTOS = 0x7fff, LIST = 1, VIEW = 2 };
#define PROGRESS_FILE "Gallery.dat"

/* USA ARM9 0x0206b868. Shape and palette IDs follow the same permutation.
 * Picture 14 reuses the map title in MenuStrings[11]. */
static const struct {
	uint8_t shape;
	uint16_t title;
	const wchar_t *russian;
} pictures[COUNT] = {
	{71, 264, L"Логово Гайи"},       {78, 265, L"Бой в Большом зале"},
	{79, 266, L"Книга силы"},        {80, 267, L"Вход"},
	{81, 268, L"Варг"},              {82, 269, L"Элли"},
	{83, 270, L"Жезл Эллон"},        {84, 271, L"Кузница"},
	{85, 272, L"Безбожные земли"},   {72, 273, L"Абраксас"},
	{73, 274, L"Король Брам"},       {74, 275, L"Бруул"},
	{75, 276, L"Кай'Лария"},         {76,  11, L"Сумрачная пещера"},
	{77, 277, L"Часовой"}
};

static struct {
	int state, selected, first;
	unsigned unlocked;
	uint8_t *shape;
	uint16_t palette[256];
	int w, h, start;
} gallery;

/* Gallery progress survives individual save deletions and new games. Save
 * slots are a second source of progress when opening the front-end menu. */
static unsigned readProgress(void)
{
	uint8_t *data = NULL;
	size_t n = 0;
	unsigned bits = 0;
	if (!Plat_fileRead(PROGRESS_FILE, &data, &n)) {
		if (n == 8 && !memcmp(data, "OEG\1", 4) &&
		    (data[4] ^ data[6]) == 255 && (data[5] ^ data[7]) == 255)
			bits = ((unsigned)data[4] | (unsigned)data[5] << 8) & ALL_PHOTOS;
		free(data);
	}
	return bits;
}

static unsigned mergeProgress(unsigned bits)
{
	unsigned saved = readProgress();
	bits = (bits | saved) & ALL_PHOTOS;
	if (bits != saved) {
		uint8_t data[8] = {'O','E','G',1};
		data[4] = (uint8_t)bits;
		data[5] = (uint8_t)(bits >> 8);
		data[6] = (uint8_t)~data[4];
		data[7] = (uint8_t)~data[5];
		if (Plat_fileWrite(PROGRESS_FILE, data, sizeof data))
			Oe_warn("Could not save gallery progress");
	}
	return bits;
}

void Gallery_found(int index)
{
	if ((unsigned)index >= COUNT || !g_app || !g_app->player)
		return;
	g_app->player->dsCollectibles |= 1u << index;
	gallery.unlocked = mergeProgress(g_app->player->dsCollectibles);
}

/* Both offset tables contain exclusive end offsets, not lengths. */
static uint8_t *record(const char *table, const char *path, int id, int limit, int *size)
{
	uint8_t offsets[8], *bytes;
	int start, end;
	if (Nds_slice(table, (size_t)(id - 1) * 4, offsets, sizeof offsets))
		return NULL;
	start = core_le32(offsets);
	end = core_le32(offsets + 4);
	if (start < 0 || end <= start || end - start > limit)
		return NULL;
	*size = end - start;
	bytes = malloc((size_t)*size);
	if (bytes && Nds_slice(path, (size_t)start, bytes, (size_t)*size)) {
		free(bytes);
		return NULL;
	}
	return bytes;
}

static void releasePicture(void)
{
	free(gallery.shape);
	gallery.shape = NULL;
}

static void showPicture(int index)
{
	int size, width, height, rows, id = pictures[index].shape;
	uint8_t *p;
	gallery.selected = index;
	gallery.state = VIEW;
	releasePicture();

	/* All fifteen photos use a full 256-entry BGR555 palette. */
	p = record("images/UI_Palette_Offset.bin", "images/UI_Palettes.bin", id - 12, 513, &size);
	if (!p)
		return;
	if (size != 513 || p[0] != 0) {
		free(p);
		return;
	}
	for (int i = 0; i < 256; i++) {
		unsigned c = (uint16_t)core_le16(p + 1 + 2*i);
		gallery.palette[i] = (uint16_t)(((c & 31) << 11) | ((c & 0x3e0) << 1) | ((c >> 10) & 31));
	}
	free(p);

	/* UI_Shapes is normally sparse. The gallery entries have exactly one
	 * full-width span per scanline, so we can sample the indices directly. */
	p = record("images/UI_Shape_Offset.bin", "images/UI_Shapes.bin", id, 32768, &size);
	if (!p)
		return;
	if (size < 7 || p[0] != 8)
		goto bad;
	width = core_le16(p + 1);
	height = core_le16(p + 3);
	rows = core_le16(p + 5);
	if (width < 1 || width > 255 || height != 115 || rows != 5 * height ||
	    size != 7 + rows + width * height)
		goto bad;
	for (int y = 0; y < height; y++) {
		const uint8_t *row = p + 7 + y * 5;
		if (row[0] != 1 || core_le16(row + 1) != y * width || row[3] || row[4] != width)
			goto bad;
	}
	gallery.shape = p;
	gallery.start = 7 + rows;
	gallery.w = width;
	gallery.h = height;
	return;
bad:
	free(p);
}

/* Artwork fills the available physical pixels; labels follow the user's
 * logical UI scale. Sampling pixel centres keeps portrait art centred too. */
static void drawPicture(Canvas *cv)
{
	IBitmap *dst = Brew_screen();
	int room = Brew_uiY(cv->softKeyBarY - 17);
	int w = dst->width, h, left, top;
	unsigned step;
	if (room > dst->height)
		room = dst->height;
	if (room <= 0)
		return;
	h = w * gallery.h / gallery.w;
	if (h > room) {
		h = room;
		w = h * gallery.w / gallery.h;
	}
	if (w <= 0 || h <= 0)
		return;
	left = (dst->width - w) / 2;
	top = (room - h) / 2;
	step = ((unsigned)gallery.w << 16) / w;
	for (int y = 0; y < h; y++) {
		int row = (2*y + 1) * gallery.h / (2*h);
		const uint8_t *src = gallery.shape + gallery.start + row * gallery.w;
		uint16_t *out = dst->px + (top + y) * dst->pitch + left;
		unsigned u = step >> 1;
		for (int x = 0; x < w; x++, u += step)
			out[x] = gallery.palette[src[u >> 16]];
	}
}

static void label(char *dst, const char *english, const wchar_t *russian)
{
	if (oe_ru_active()) {
		for (int i = 0; i < 47 && *russian; i++)
			*dst++ = (char)oe_ru_glyph((unsigned)*russian++);
		*dst = 0;
	} else {
		App_snprintf(dst, 48, "%s", english);
	}
}

static void title(char *dst, int i)
{
	const char *s = DsStrings_get("MenuStrings", pictures[i].title);
	label(dst, s && *s ? s : "?", pictures[i].russian);
}

static int visibleRows(const Canvas *cv)
{
	int n = (cv->viewH - 43) / 13;
	return n < 1 ? 1 : n > COUNT ? COUNT : n;
}

static void drawList(Canvas *cv)
{
	int w = cv->viewW, h = cv->viewH, rows = visibleRows(cv);
	int count = 0, top, left, selected = gallery.selected;
	char name[48], line[64];
	uint16_t savedColor = cv->textColor;
	if (selected < gallery.first)
		gallery.first = selected;
	if (selected >= gallery.first + rows)
		gallery.first = selected - rows + 1;
	if (gallery.first > COUNT - rows)
		gallery.first = COUNT - rows;
	for (int i = 0; i < COUNT; i++)
		count += (gallery.unlocked >> i) & 1;
	Canvas_drawDialogFrame(cv, 0, 0, w, h, 0);
	label(name, "Gallery", L"Галерея");
	App_snprintf(line, sizeof line, "%s  %d/15", name, count);
	Canvas_drawString(cv, line, w/2, 15, 0x10, w >= 176 ? 1 : 0);
	top = 33 + (h - rows*13 - 43)/2;
	left = w > 210 ? (w-185)/2 : 8;
	for (int j = 0; j < rows; j++) {
		int i = gallery.first + j;
		int y = top + j*13;
		int found = (gallery.unlocked >> i) & 1;
		if (found)
			title(name, i);
		else
			label(name, "Not found", L"Не найдено");
		int room = w - left - 15 - (rows < COUNT ? 16 : 9);
		if (found && ((int)strlen(name) + 3) * 7 + 2 > room)
			App_snprintf(line, sizeof line, "%s", name);
		else
			App_snprintf(line, sizeof line, "%02d %s", i+1, name);
		if (i == selected)
			Canvas_drawImage(cv, &cv->menuSystem->cursor, left, y+6, 0x20, 0);
		cv->textColor = i == selected ? 0xff6a : found ? 0xffff : 0xc618;
		Canvas_drawString(cv, line, left+15, y, 0, 0x10);
	}
	if (rows < COUNT) {
		int savedLines = cv->linesPerPage;
		cv->linesPerPage = rows;
		Canvas_drawScrollBar(cv, w-7, top, rows*13, gallery.first, gallery.first + rows, COUNT);
		cv->linesPerPage = savedLines;
	}
	cv->textColor = savedColor;
}

int Gallery_draw(Canvas *cv)
{
	char text[48], right[48];
	char *action = NULL;
	if (!gallery.state)
		return 0;
	IDISPLAY_ClearScreen(0);
	if (gallery.state == VIEW) {
		char caption[64];
		if (gallery.shape)
			drawPicture(cv);
		else {
			label(text, "Image unavailable", L"Нет изображения");
			Canvas_drawString(cv, text, cv->viewCenterX, cv->viewCenterY, 0x30, 0);
		}
		title(text, gallery.selected);
		App_snprintf(caption, sizeof caption, "%s %d/15", text, gallery.selected + 1);
		Canvas_drawString(cv, caption, cv->viewCenterX, cv->softKeyBarY - cv->originY - 15, 0x10, 0);
		if (gallery.unlocked & (gallery.unlocked - 1)) {
			label(right, "Next", L"Дальше");
			action = right;
		}
	} else {
		drawList(cv);
		if (gallery.unlocked & (1u << gallery.selected)) {
			label(right, "View", L"Открыть");
			action = right;
		}
	}
	label(text, "Back", L"Назад");
	Canvas_drawSoftKeys(cv, text, action);
	return 1;
}

void Gallery_close(void)
{
	releasePicture();
	memset(&gallery, 0, sizeof gallery);
}

void Gallery_open(Canvas *cv)
{
	Gallery_close();
	gallery.state = LIST;
	gallery.unlocked = mergeProgress(SaveSlots_collectibles() | cv->app->player->dsCollectibles);
	if (gallery.unlocked)
		while (!(gallery.unlocked & (1u << gallery.selected)))
			gallery.selected++;
}

int Gallery_key(Canvas *cv, int key)
{
	int delta = 0;
	if (!gallery.state)
		return 0;
	switch (key) {
	case AVK_SOFT1: case AVK_CLR: case AVK_0:
		if (gallery.state == VIEW) {
			releasePicture();
			gallery.state = LIST;
		} else {
			Gallery_close();
			MenuSystem_setMenu(cv->menuSystem, 1);
		}
		return 1;
	case AVK_SELECT: case AVK_5:
		if (gallery.state == VIEW) {
			releasePicture();
			gallery.state = LIST;
			return 1;
		}
		/* fall through */
	case AVK_SOFT2:
		if (gallery.state == LIST) {
			if (gallery.unlocked & (1u << gallery.selected))
				showPicture(gallery.selected);
			return 1;
		}
		delta = 1;
		break;
	case AVK_UP: case AVK_2: delta = -1; break;
	case AVK_DOWN: case AVK_8: delta = 1; break;
	case AVK_LEFT: case AVK_4:
		delta = gallery.state == LIST ? -visibleRows(cv) : -1;
		break;
	case AVK_RIGHT: case AVK_6:
		delta = gallery.state == LIST ? visibleRows(cv) : 1;
		break;
	default:
		return 1;
	}
	if (gallery.state == LIST) {
		gallery.selected = (gallery.selected + delta + COUNT) % COUNT;
		MenuSystem_playOpenSound(cv->menuSystem);
	} else {
		int i = gallery.selected;
		do {
			i = (i + delta + COUNT) % COUNT;
		} while (!(gallery.unlocked & (1u << i)));
		if (i != gallery.selected)
			showPicture(i);
	}
	return 1;
}
