/*
 * TX/OS - kprintf.h
 * Tiny formatted output.  There is no libc and no floating point support.
 *
 * Supported conversions: %s %c %d %i %u %x %X %p %%;
 * optional zero/space padding and minimum field width, e.g. %08X.
 * A leading 'l' is accepted for 32-bit longs so normal C formatting idioms
 * compile without surprises on i386.
 */
#ifndef TXOS_KPRINTF_H
#define TXOS_KPRINTF_H

#include "types.h"
#include <stdarg.h>

int  kvsnprintf(char *buffer, size_t size, const char *format, va_list args);
int  ksnprintf(char *buffer, size_t size, const char *format, ...);
int  kprintf(const char *format, ...);

void kputc(char c);
void kputs(const char *text);
int  klog(const char *tag, const char *format, ...);
TX_NORETURN void kpanic(const char *format, ...);

#endif /* TXOS_KPRINTF_H */
