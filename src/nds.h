#ifndef OEDS_NDS_H
#define OEDS_NDS_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/* The ROM is accessed in place. Results from Nds_read and Nds_lz10 are
 * owned by the caller. A requested file lacking .lz is inflated on demand. */
int Nds_init(void);
void Nds_close(void);
int Nds_slice(const char *path, size_t offset, void *out, size_t size);
int Nds_read(const char *path, unsigned char **out, size_t *size);
unsigned char *Nds_lz10(const unsigned char *src, int len, int *outSize);
#ifdef __cplusplus
}
#endif
#endif
