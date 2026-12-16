#ifndef OE_S60_FORMAT_H
#define OE_S60_FORMAT_H
#include <stdarg.h>
#include <stddef.h>
int Oe_vsnprintf(char *dst, size_t size, const char *format, va_list args);
int Oe_snprintf(char *dst, size_t size, const char *format, ...);
#define snprintf Oe_snprintf
#define vsnprintf Oe_vsnprintf
#endif
