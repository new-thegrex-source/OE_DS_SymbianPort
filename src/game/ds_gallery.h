#ifndef OEDS_GALLERY_H
#define OEDS_GALLERY_H

struct Canvas;

/* Index is zero-based, matching EV 0x75 minus one. */
void Gallery_found(int index);
void Gallery_open(struct Canvas *canvas);
int Gallery_key(struct Canvas *canvas, int avk);
int Gallery_draw(struct Canvas *canvas);
void Gallery_close(void);

#endif
