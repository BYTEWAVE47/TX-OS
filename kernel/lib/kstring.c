/*
 * TX/OS - kernel/lib/kstring.c
 * Freestanding memory/string helpers.  Clarity wins over micro-optimizing
 * every loop; the 386 baseline has no useful vector instructions anyway.
 */
#include "kstring.h"

void *kmemset(void *dst, int value, size_t count)
{
    uint8_t *p = (uint8_t *)dst;
    while (count--)
        *p++ = (uint8_t)value;
    return dst;
}

void *kmemcpy(void *dst, const void *src, size_t count)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (count--)
        *d++ = *s++;
    return dst;
}

void *kmemmove(void *dst, const void *src, size_t count)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;

    if (d == s || count == 0)
        return dst;
    if (d < s) {
        while (count--)
            *d++ = *s++;
    } else {
        d += count;
        s += count;
        while (count--)
            *--d = *--s;
    }
    return dst;
}

int kmemcmp(const void *a, const void *b, size_t count)
{
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    while (count--) {
        if (*pa != *pb)
            return (int)*pa - (int)*pb;
        ++pa;
        ++pb;
    }
    return 0;
}

size_t kstrlen(const char *s)
{
    size_t n = 0;
    if (!s)
        return 0;
    while (s[n])
        ++n;
    return n;
}

char *kstrcpy(char *dst, const char *src)
{
    char *ret = dst;
    while ((*dst++ = *src++) != 0)
        ;
    return ret;
}

char *kstrncpy(char *dst, const char *src, size_t count)
{
    char *ret = dst;
    while (count && *src) {
        *dst++ = *src++;
        --count;
    }
    while (count--) {
        *dst++ = 0;
    }
    return ret;
}

char *kstrcat(char *dst, const char *src)
{
    char *p = dst + kstrlen(dst);
    while ((*p++ = *src++) != 0)
        ;
    return dst;
}

char *kstrncat(char *dst, const char *src, size_t count)
{
    char *p = dst + kstrlen(dst);
    while (count && *src) {
        *p++ = *src++;
        --count;
    }
    *p = 0;
    return dst;
}

int kstrcmp(const char *a, const char *b)
{
    while (*a && (*a == *b)) {
        ++a;
        ++b;
    }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

int kstrncmp(const char *a, const char *b, size_t count)
{
    while (count && *a && (*a == *b)) {
        ++a;
        ++b;
        --count;
    }
    if (count == 0)
        return 0;
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

static int lower_ascii(int c)
{
    if (c >= 'A' && c <= 'Z')
        return c + ('a' - 'A');
    return c;
}

int kstricmp(const char *a, const char *b)
{
    while (*a && lower_ascii((uint8_t)*a) == lower_ascii((uint8_t)*b)) {
        ++a;
        ++b;
    }
    return lower_ascii((uint8_t)*a) - lower_ascii((uint8_t)*b);
}

int kstrnicmp(const char *a, const char *b, size_t count)
{
    while (count && *a &&
           lower_ascii((uint8_t)*a) == lower_ascii((uint8_t)*b)) {
        ++a;
        ++b;
        --count;
    }
    if (count == 0)
        return 0;
    return lower_ascii((uint8_t)*a) - lower_ascii((uint8_t)*b);
}

char *kstrchr(const char *s, int c)
{
    char ch = (char)c;
    if (!s)
        return NULL;
    for (;;) {
        if (*s == ch)
            return (char *)s;
        if (*s == 0)
            return NULL;
        ++s;
    }
}

char *kstrrchr(const char *s, int c)
{
    const char *last = NULL;
    char ch = (char)c;
    if (!s)
        return NULL;
    do {
        if (*s == ch)
            last = s;
    } while (*s++);
    return (char *)last;
}

char *kstrstr(const char *haystack, const char *needle)
{
    size_t nlen;
    if (!haystack || !needle)
        return NULL;
    nlen = kstrlen(needle);
    if (nlen == 0)
        return (char *)haystack;
    while (*haystack) {
        if (kstrncmp(haystack, needle, nlen) == 0)
            return (char *)haystack;
        ++haystack;
    }
    return NULL;
}

void kstrupr(char *s)
{
    if (!s)
        return;
    while (*s) {
        if (*s >= 'a' && *s <= 'z')
            *s = (char)(*s - ('a' - 'A'));
        ++s;
    }
}

void kstrlwr(char *s)
{
    if (!s)
        return;
    while (*s) {
        if (*s >= 'A' && *s <= 'Z')
            *s = (char)(*s + ('a' - 'A'));
        ++s;
    }
}

char *kstrtrim(char *s)
{
    char *end;
    if (!s)
        return s;
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
        ++s;
    end = s + kstrlen(s);
    while (end > s) {
        char c = end[-1];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
            break;
        --end;
    }
    *end = 0;
    return s;
}

/* DOS-like '*' and '?' match.  Names are ASCII even though screen output is
 * CP437, so case folding only needs A-Z. */
static bool wildmatch_impl(const char *p, const char *n)
{
    while (*p) {
        if (*p == '*') {
            while (*p == '*')
                ++p;
            if (*p == 0)
                return true;
            while (*n) {
                if (wildmatch_impl(p, n))
                    return true;
                ++n;
            }
            return false;
        }
        if (*n == 0)
            return false;
        if (*p != '?' && lower_ascii((uint8_t)*p) != lower_ascii((uint8_t)*n))
            return false;
        ++p;
        ++n;
    }
    return *n == 0;
}

bool kwildmatch(const char *pattern, const char *name)
{
    if (!pattern || !name)
        return false;
    return wildmatch_impl(pattern, name);
}

bool kparse_u32(const char *s, uint32_t *out)
{
    uint32_t value = 0;
    bool have = false;
    if (!s || !out)
        return false;
    while (*s == ' ' || *s == '\t')
        ++s;
    if (*s == '+')
        ++s;
    while (*s >= '0' && *s <= '9') {
        uint32_t digit = (uint32_t)(*s - '0');
        if (value > (0xFFFFFFFFu - digit) / 10u)
            return false;
        value = value * 10u + digit;
        have = true;
        ++s;
    }
    while (*s == ' ' || *s == '\t' || *s == '\r')
        ++s;
    if (*s || !have)
        return false;
    *out = value;
    return true;
}

bool kparse_i32(const char *s, int32_t *out)
{
    bool neg = false;
    uint32_t value;
    if (!s || !out)
        return false;
    while (*s == ' ' || *s == '\t')
        ++s;
    if (*s == '-' || *s == '+') {
        neg = (*s == '-');
        ++s;
    }
    if (!kparse_u32(s, &value))
        return false;
    if (neg) {
        if (value > 0x80000000u)
            return false;
        *out = (value == 0x80000000u) ? (-2147483647 - 1)
                                      : -(int32_t)value;
    } else {
        if (value > 0x7FFFFFFFu)
            return false;
        *out = (int32_t)value;
    }
    return true;
}

bool kparse_hex32(const char *s, uint32_t *out)
{
    uint32_t value = 0;
    bool have = false;
    if (!s || !out)
        return false;
    while (*s == ' ' || *s == '\t')
        ++s;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    for (;;) {
        uint32_t digit;
        char c = *s;
        if (c >= '0' && c <= '9')
            digit = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f')
            digit = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            digit = (uint32_t)(c - 'A' + 10);
        else
            break;
        if (value > 0x0FFFFFFFu)
            return false;
        value = (value << 4) | digit;
        have = true;
        ++s;
    }
    while (*s == ' ' || *s == '\t' || *s == '\r')
        ++s;
    if (*s || !have)
        return false;
    *out = value;
    return true;
}

/* Standard names used by compiler-generated helper calls. */
void *memset(void *dst, int value, size_t count) { return kmemset(dst, value, count); }
void *memcpy(void *dst, const void *src, size_t count) { return kmemcpy(dst, src, count); }
void *memmove(void *dst, const void *src, size_t count) { return kmemmove(dst, src, count); }
int memcmp(const void *a, const void *b, size_t count) { return kmemcmp(a, b, count); }
size_t strlen(const char *s) { return kstrlen(s); }
char *strcpy(char *dst, const char *src) { return kstrcpy(dst, src); }
char *strncpy(char *dst, const char *src, size_t count) { return kstrncpy(dst, src, count); }
char *strcat(char *dst, const char *src) { return kstrcat(dst, src); }
char *strncat(char *dst, const char *src, size_t count) { return kstrncat(dst, src, count); }
int strcmp(const char *a, const char *b) { return kstrcmp(a, b); }
int strncmp(const char *a, const char *b, size_t count) { return kstrncmp(a, b, count); }
char *strchr(const char *s, int c) { return kstrchr(s, c); }
char *strrchr(const char *s, int c) { return kstrrchr(s, c); }
