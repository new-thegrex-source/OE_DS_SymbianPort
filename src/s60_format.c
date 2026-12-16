/* S60 3rd Edition ESTLIB predates snprintf. Bound the engine's string,
 * integer and diagnostic substitutions without formatting into a FILE. */
#include <stdio.h>
#include <string.h>
#include "s60_format.h"

int Oe_vsnprintf(char *dst, size_t size, const char *format, va_list args)
{
    size_t written = 0;
    while (*format) {
        char number[32];
        const char *s = format++;
        size_t n = 1;
        if (*s == '%' && *format) {
            s = number;
            if (!strncmp(format, "08lx", 4)) {
                sprintf(number, "%08lx", va_arg(args, unsigned long));
                format += 4;
            } else if (!strncmp(format, "02d", 3)) {
                sprintf(number, "%02d", va_arg(args, int));
                format += 3;
            } else if (!strncmp(format, "08d", 3)) {
                sprintf(number, "%08d", va_arg(args, int));
                format += 3;
            } else if (!strncmp(format, "08x", 3)) {
                sprintf(number, "%08x", va_arg(args, unsigned));
                format += 3;
            } else if (!strncmp(format, "2d", 2)) {
                sprintf(number, "%2d", va_arg(args, int));
                format += 2;
            } else if (!strncmp(format, "2s", 2)) {
                s = va_arg(args, const char *);
                if (!s) s = "";
                if (strlen(s) < 2) {
                    sprintf(number, "%2s", s);
                    s = number;
                }
                format += 2;
            } else if (!strncmp(format, "+d", 2)) {
                sprintf(number, "%+d", va_arg(args, int));
                format += 2;
            } else {
                switch (*format++) {
                case 's': s = va_arg(args, const char *); if (!s) s = ""; break;
                case 'd': case 'i': sprintf(number, "%d", va_arg(args, int)); break;
                case 'u': sprintf(number, "%u", va_arg(args, unsigned)); break;
                case 'x': sprintf(number, "%x", va_arg(args, unsigned)); break;
                case 'c': number[0] = (char)va_arg(args, int); number[1] = 0; break;
                case '%': s = "%"; break;
                default: s = "?"; break;
                }
            }
            n = strlen(s);
        }
        if (written < size) {
            size_t remaining = size - written - 1;
            memcpy(dst + written, s, n < remaining ? n : remaining);
        }
        written += n;
    }
    if (size) dst[written < size ? written : size - 1] = 0;
    return (int)written;
}

int Oe_snprintf(char *dst, size_t size, const char *format, ...)
{
    va_list args;
    int result;
    va_start(args, format);
    result = Oe_vsnprintf(dst, size, format, args);
    va_end(args);
    return result;
}
