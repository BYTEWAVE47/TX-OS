/*
 * TX/OS - kernel/shell/shell.h
 * DOS-flavoured command interpreter.
 */
#ifndef TXOS_KERNEL_SHELL_H
#define TXOS_KERNEL_SHELL_H

#include "types.h"

int  shell_init(void);
void shell_run(void);
void shell_prompt(void);

#endif /* TXOS_KERNEL_SHELL_H */
