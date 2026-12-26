/*
 * TX/OS - kernel/shell/shell_internal.h
 * Shared helpers and command entry points.  Each command returns TX_OK or
 * a TX_ERR_* value; the shell decides whether to print the result.
 */
#ifndef TXOS_KERNEL_SHELL_INTERNAL_H
#define TXOS_KERNEL_SHELL_INTERNAL_H

#include "types.h"
#include "error.h"

#define SHELL_MAX_ARGS 10

int  shell_read_line(char *buffer, size_t capacity);
void shell_print_error(const char *what, int error);
void shell_put_padded(const char *text, uint32_t width, bool left);
void shell_print_size(uint32_t bytes);
void shell_put_dec(uint32_t value, uint32_t width);
void shell_format_date(uint16_t date, uint16_t time, char *out, size_t size);
int  shell_run_program(const char *path, const char *args);
int  shell_build_tail(char **argv, int first, int argc, char *out,
                      size_t out_size);

int shell_cmd_dir(int argc, char **argv);
int shell_cmd_cd(int argc, char **argv);
int shell_cmd_type(int argc, char **argv);
int shell_cmd_del(int argc, char **argv);
int shell_cmd_copy(int argc, char **argv);
int shell_cmd_md(int argc, char **argv);
int shell_cmd_ren(int argc, char **argv);

int shell_cmd_cls(int argc, char **argv);
int shell_cmd_ver(int argc, char **argv);
int shell_cmd_help(int argc, char **argv);
int shell_cmd_mem(int argc, char **argv);
int shell_cmd_calc(int argc, char **argv);
int shell_cmd_edit(int argc, char **argv);
int shell_cmd_fdisk(int argc, char **argv);
int shell_cmd_run(int argc, char **argv);
int shell_cmd_reboot(int argc, char **argv);
int shell_cmd_shutdown(int argc, char **argv);

#endif /* TXOS_KERNEL_SHELL_INTERNAL_H */
