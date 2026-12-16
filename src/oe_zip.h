#ifndef OE_ZIP_H
#define OE_ZIP_H
#ifdef __cplusplus
extern "C" {
#endif

/* Classic single-disk ZIP, stored or raw deflate. Paths are relative to the
 * game's data directory. On success free() the NUL-terminated result. */
unsigned char *oe_zip_read(const char *archive, const char *entry, int *size);

#ifdef __cplusplus
}
#endif
#endif
