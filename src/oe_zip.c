#include "oe_zip.h"
#include "platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static unsigned u16(const unsigned char *p)
{
    return p[0] | ((unsigned)p[1] << 8);
}

static unsigned u32(const unsigned char *p)
{
    return u16(p) | (u16(p + 2) << 16);
}

/* Bound work and memory even when a file on the memory card is corrupt.
 * Read just the central directory and the requested member, never unpack
 * arbitrary filenames or keep a handle open across card removals. */
static unsigned char *member(FILE *f, const unsigned char *dir, unsigned limit, int *size)
{
    unsigned method = u16(dir + 10), at = u32(dir + 42);
    unsigned packed = u32(dir + 20), len = u32(dir + 24);
    unsigned char hdr[30], *out, *src = NULL;
    if ((u16(dir + 8) & 1) || (method != 0 && method != 8) ||
        len > 4u*1024*1024 || packed > 5u*1024*1024 || at >= limit ||
        fseek(f, (long)at, SEEK_SET) || fread(hdr, 1, 30, f) != 30 ||
        u32(hdr) != 0x04034b50 || u16(hdr + 8) != method)
        return NULL;
    at += 30 + u16(hdr + 26) + u16(hdr + 28);
    if (at > limit || packed > limit - at || fseek(f, (long)at, SEEK_SET))
        return NULL;
    out = malloc(len + 1);
    if (!out) return NULL;
    if (method == 0) {
        if (packed != len || fread(out, 1, len, f) != len) goto bad;
    } else {
        z_stream z;
        int ret;
        src = malloc(packed + 1);
        if (!src || fread(src, 1, packed, f) != packed) goto bad;
        memset(&z, 0, sizeof z);
        z.next_in = src;
        src[packed] = 0; /* lookahead for legacy raw DEFLATE readers */
        z.avail_in = packed + 1;
        z.next_out = out;
        z.avail_out = len + 1;
        if (inflateInit2(&z, -MAX_WBITS) != Z_OK) goto bad;
        ret = inflate(&z, Z_FINISH);
        inflateEnd(&z);
        if (ret != Z_STREAM_END || z.total_out != len || z.total_in < packed) goto bad;
    }
    if (crc32(0, out, len) != u32(dir + 16)) goto bad;
    free(src);
    out[len] = 0;
    if (size) *size = (int)len;
    return out;
bad:
    free(src);
    free(out);
    return NULL;
}

unsigned char *oe_zip_read(const char *archive, const char *entry, int *size)
{
    unsigned char end[22], *dir = NULL, *result = NULL;
    unsigned offset, bytes, pos, count;
    long length;
    FILE *f;
    if (size) *size = 0;
    f = fopen(Plat_dataPath(archive), "rb");
    if (!f) return NULL;
    /* Both resource builders emit archives without comments or ZIP64. */
    if (fseek(f, 0, SEEK_END) || (length = ftell(f)) < 22 || length > 128*1024*1024 ||
        fseek(f, length - 22, SEEK_SET) || fread(end, 1, 22, f) != 22 ||
        u32(end) != 0x06054b50 || u32(end + 4) || u16(end + 20)) goto done;
    offset = u32(end + 16);
    bytes = u32(end + 12);
    count = u16(end + 10);
    if (!bytes || bytes > 256*1024 || offset > (unsigned)length ||
        bytes + offset != (unsigned)length - 22 || fseek(f, (long)offset, SEEK_SET)) goto done;
    dir = malloc(bytes);
    if (!dir || fread(dir, 1, bytes, f) != bytes) goto done;
    for (pos = 0; count && pos + 46 <= bytes; count--) {
        unsigned char *p = dir + pos;
        unsigned n = u16(p + 28);
        pos += 46 + n + u16(p + 30) + u16(p + 32);
        if (u32(p) != 0x02014b50 || pos > bytes) break;
        if (n == strlen(entry) && !memcmp(p + 46, entry, n)) {
            result = member(f, p, offset, size);
            break;
        }
    }
done:
    free(dir);
    fclose(f);
    return result;
}
