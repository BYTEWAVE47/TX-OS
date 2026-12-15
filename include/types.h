/*
 * TX/OS - types.h
 * Freestanding fixed-width types and common compiler helpers.
 *
 * TX/OS is built as 32-bit i386 code.  We do not include any hosted C
 * headers.  The compiler's predefined size/pointer types are used so the
 * typedefs remain correct if the code is ever compiled for another member
 * of the i386 family.
 */
#ifndef TXOS_TYPES_H
#define TXOS_TYPES_H

typedef signed char        int8_t;
typedef unsigned char      uint8_t;
typedef signed short       int16_t;
typedef unsigned short     uint16_t;
typedef signed int         int32_t;
typedef unsigned int       uint32_t;
typedef signed long long   int64_t;
typedef unsigned long long uint64_t;

typedef __SIZE_TYPE__      size_t;
typedef __PTRDIFF_TYPE__   ptrdiff_t;
typedef __INTPTR_TYPE__    intptr_t;
typedef __UINTPTR_TYPE__   uintptr_t;

typedef _Bool              bool;
#ifndef true
#define true  ((bool)1)
#endif
#ifndef false
#define false ((bool)0)
#endif

#ifndef NULL
#define NULL ((void *)0)
#endif

#define TX_PACKED      __attribute__((packed))
#define TX_NORETURN    __attribute__((noreturn))
#define TX_UNUSED      __attribute__((unused))
#define TX_WEAK        __attribute__((weak))
#define TX_INLINE      static inline

#define TX_ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define TX_MIN(a, b)     (((a) < (b)) ? (a) : (b))
#define TX_MAX(a, b)     (((a) > (b)) ? (a) : (b))
#define TX_ALIGN_UP(v, a)   (((v) + ((a) - 1u)) & ~((a) - 1u))
#define TX_ALIGN_DOWN(v, a) ((v) & ~((a) - 1u))
#define TX_BIT(n)        (1u << (n))

#define TX_UNUSED_VAR(x) ((void)(x))

#endif /* TXOS_TYPES_H */
