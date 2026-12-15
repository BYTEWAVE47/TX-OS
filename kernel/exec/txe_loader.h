/*
 * TX/OS - kernel/exec/txe_loader.h
 * Kernel-side flat-executable loader and INT 0x30 service dispatcher.
 *
 * This header is private to the kernel.  The public .TXE API lives in
 * include/txe.h; the two files deliberately have different names so a
 * quoted include from kernel/exec/ cannot accidentally pick the wrong one.
 */
#ifndef TXOS_KERNEL_EXEC_TXE_LOADER_H
#define TXOS_KERNEL_EXEC_TXE_LOADER_H

#include "types.h"

/* Installs the software interrupt gate.  Call after hal_irq_init(). */
int  txe_init(void);

/* Loads and runs a .TXE file.  args is the command tail (without the
 * program name) or NULL.  Returns TX_ERR_* on load failure, otherwise the
 * program's exit code (0..255). */
int  txe_run(const char *path, const char *args);

/* True while a flat executable owns the machine. */
bool txe_active(void);

#endif /* TXOS_KERNEL_EXEC_TXE_LOADER_H */
