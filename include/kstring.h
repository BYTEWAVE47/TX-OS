/*
 * TX/OS - kstring.h
 * Small freestanding string and memory routines.
 *
 * The standard spellings (memcpy/memset/...) exist because GCC may emit
 * calls to them even in freestanding code.  The k-prefixed names are the
 * preferred internal API.  Everything works on flat 32-bit memory.
 */
#ifndef TXOS_KSTRING_H
#define TXOS_KSTRING_H

#include "types.h"

void  *kmemset(void *dst, int value, size_t count);
void  *kmemcpy(void *dst, const void *src, size_t count);
void  *kmemmove(void *dst, const void *src, size_t count);
int    kmemcmp(const void *a, const void *b, size_t count);

size_t kstrlen(const char *s);
char  *kstrcpy(char *dst, const char *src);
char  *kstrncpy(char *dst, const char *src, size_t count);
char  *kstrcat(char *dst, const char *src);
char  *kstrncat(char *dst, const char *src, size_t count);
int    kstrcmp(const char *a, const char *b);
int    kstrncmp(const char *a, const char *b, size_t count);
int    kstricmp(const char *a, const char *b);
int    kstrnicmp(const char *a, const char *b, size_t count);
char  *kstrchr(const char *s, int c);
char  *kstrrchr(const char *s, int c);
char  *kstrstr(const char *haystack, const char *needle);

void   kstrupr(char *s);
void   kstrlwr(char *s);
char  *kstrtrim(char *s);
bool   kwildmatch(const char *pattern, const char *name);

bool   kparse_u32(const char *s, uint32_t *out);
bool   kparse_i32(const char *s, int32_t *out);
bool   kparse_hex32(const char *s, uint32_t *out);

/* Compiler/runtime compatibility symbols. */
void  *memset(void *dst, int value, size_t count);
void  *memcpy(void *dst, const void *src, size_t count);
void  *memmove(void *dst, const void *src, size_t count);
int    memcmp(const void *a, const void *b, size_t count);
size_t strlen(const char *s);
char  *strcpy(char *dst, const char *src);
char  *strncpy(char *dst, const char *src, size_t count);
char  *strcat(char *dst, const char *src);
char  *strncat(char *dst, const char *src, size_t count);
int    strcmp(const char *a, const char *b);
int    strncmp(const char *a, const char *b, size_t count);
char  *strchr(const char *s, int c);
char  *strrchr(const char *s, int c);

#endif /* TXOS_KSTRING_H */
