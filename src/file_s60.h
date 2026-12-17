#ifndef OE_FILE_S60_H
#define OE_FILE_S60_H

#ifdef __cplusplus
extern "C" {
#endif

/* Relative slot names. The destination must be a new scratch file. */
int OeS60_CopySave(const char *from, const char *to, int length);
int OeS60_MoveData(const char *from, const char *to);

#ifdef __cplusplus
}
#endif
#endif
