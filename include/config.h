/*
 * TX/OS - config.h
 * Central compile-time configuration for the 0.5 prerelease.
 *
 * CP437 strings: the console accepts raw CP437 bytes.  \x97 is the CP437
 * em dash, deliberately used in the product banner.
 */
#ifndef TXOS_CONFIG_H
#define TXOS_CONFIG_H

#define TXOS_NAME          "TX/OS"
#define TXOS_VERSION       "0.5"
#define TXOS_BUILD         "prerelease"

/* CP437 0x97 is an em dash. */
#define TXOS_BANNER        "TX/OS - Text Executive / Operating System"
#define TXOS_VERSION_LINE  "TX/OS version " TXOS_VERSION " (" TXOS_BUILD ")"

#define TX_CONSOLE_COLS     80u
#define TX_CONSOLE_ROWS     25u
#define TX_CONSOLE_MAX_COLS 132u
#define TX_CONSOLE_MAX_ROWS 60u

#define TX_SHELL_LINE_MAX   160u
#define TX_PATH_MAX         260u
#define TX_NAME_MAX         13u

/* The 386 is the mandatory baseline.  Build with -m32 -march=i386. */
#define TX_CPU_BASELINE     386

/* Flat-executable layout.  The 64 KiB through 640 KiB "conventional
 * memory" window is unused by the kernel, so it makes a safe DOS-like
 * home for trusted .TXE flat binaries.  The stack is placed after the
 * image. */
#define TXE_LOAD_BASE       0x00020000u
#define TXE_LOAD_END        0x0009E000u
#define TXE_DEFAULT_STACK   16384u
#define TXE_IO_HANDLES      8u

#define TX_EDIT_MAX_FILE    (64u * 1024u)
#define TX_EDIT_TAB         4u

#define TX_SERIAL_DEBUG     1

#endif /* TXOS_CONFIG_H */
