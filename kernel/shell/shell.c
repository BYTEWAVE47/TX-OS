/*
 * TX/OS - kernel/shell/shell.c
 * Command parsing, line input, built-in dispatch, and .TXE fallback.
 */
#include "kernel/shell/shell.h"
#include "kernel/shell/shell_internal.h"
#include "kernel/apps/calc.h"
#include "kernel/apps/editor.h"
#include "kernel/apps/fdisk.h"
#include "kernel/exec/txe_loader.h"
#include "kernel/fs/fs.h"
#include "hal/console/console.h"
#include "hal/input/input.h"
#include "config.h"
#include "kstring.h"
#include "kprintf.h"

typedef struct shell_command {
    const char *name;
    const char *summary;
    int (*handler)(int argc, char **argv);
} shell_command_t;

static const shell_command_t commands[] = {
    { "DIR",      "DIR [path]              list a directory",       shell_cmd_dir },
    { "CD",       "CD [path]               change directory/drive", shell_cmd_cd },
    { "TYPE",     "TYPE file               display a text file",    shell_cmd_type },
    { "DEL",      "DEL file                delete file(s)",         shell_cmd_del },
    { "COPY",     "COPY src dst            copy a file or directory", shell_cmd_copy },
    { "MD",       "MD dir                  create a directory",      shell_cmd_md },
    { "REN",      "REN file newname        rename a file",          shell_cmd_ren },
    { "CLS",      "CLS                     clear the screen",        shell_cmd_cls },
    { "VER",      "VER                     show version",           shell_cmd_ver },
    { "HELP",     "HELP [command]          show command help",      shell_cmd_help },
    { "CALC",     "CALC                    full-screen calculator", shell_cmd_calc },
    { "EDIT",     "EDIT [file]             full-screen editor",     shell_cmd_edit },
    { "FDISK",    "FDISK [disk|C:]        partition a fixed disk",  shell_cmd_fdisk },
    { "RUN",      "RUN file [args]         run a .TXE program",     shell_cmd_run },
    { "MEM",      "MEM                     memory report",          shell_cmd_mem },
    { "REBOOT",   "REBOOT                  restart the machine",    shell_cmd_reboot },
    { "SHUTDOWN", "SHUTDOWN                power off via ACPI",     shell_cmd_shutdown }
};

void shell_print_error(const char *what, int error)
{
    if (what && *what) {
        size_t length = kstrlen(what);
        /* Paths like "A:" already end in a colon; avoid printing "A:: ...". */
        if (length > 0 && what[length - 1] == ':')
            kprintf("%s %s\r\n", what, tx_strerror(error));
        else
            kprintf("%s: %s\r\n", what, tx_strerror(error));
    } else {
        kprintf("%s\r\n", tx_strerror(error));
    }
}

void shell_put_padded(const char *text, uint32_t width, bool left)
{
    uint32_t length = (uint32_t)kstrlen(text ? text : "");
    uint32_t pad = width > length ? width - length : 0;
    if (!left)
        while (pad--)
            kputc(' ');
    if (text)
        kputs(text);
    if (left)
        while (pad--)
            kputc(' ');
}

void shell_put_dec(uint32_t value, uint32_t width)
{
    char text[16];
    ksnprintf(text, sizeof(text), "%u", value);
    shell_put_padded(text, width, false);
}

void shell_print_size(uint32_t bytes)
{
    kprintf("%u", bytes);
}

void shell_format_date(uint16_t date, uint16_t time, char *out, size_t size)
{
    uint32_t year;
    uint32_t month;
    uint32_t day;
    uint32_t hour;
    uint32_t minute;

    if (!out || size == 0)
        return;
    if (date == 0) {
        ksnprintf(out, size, "                 ");
        return;
    }
    year = 1980u + ((date >> 9) & 0x7Fu);
    month = (date >> 5) & 0x0Fu;
    day = date & 0x1Fu;
    hour = (time >> 11) & 0x1Fu;
    minute = (time >> 5) & 0x3Fu;
    ksnprintf(out, size, "%04u-%02u-%02u %02u:%02u",
              year, month, day, hour, minute);
}

static int build_tail(char **argv, int first, int argc, char *out,
                      size_t out_size)
{
    int i;
    size_t used = 0;
    if (!out || out_size == 0)
        return TX_ERR_INVAL;
    out[0] = 0;
    for (i = first; i < argc; ++i) {
        size_t n = kstrlen(argv[i]);
        if (used + n + (used ? 1u : 0u) + 1u > out_size)
            return TX_ERR_NAMETOOLONG;
        if (used)
            out[used++] = ' ';
        kmemcpy(out + used, argv[i], n);
        used += n;
        out[used] = 0;
    }
    return TX_OK;
}

int shell_build_tail(char **argv, int first, int argc, char *out,
                     size_t out_size)
{
    return build_tail(argv, first, argc, out, out_size);
}

int shell_run_program(const char *path, const char *args)
{
    char candidate[FAT32_PATH_MAX + 8];
    const char *slash;
    const char *base;
    size_t length;
    int rc;

    if (!path || !*path)
        return TX_ERR_INVAL;
    rc = txe_run(path, args);
    if (rc != TX_ERR_NOENT)
        return rc;

    /* DOS-style implicit extension: "HELLO" runs "HELLO.TXE". */
    length = kstrlen(path);
    if (length + 5u >= sizeof(candidate))
        return TX_ERR_NAMETOOLONG;
    slash = kstrrchr(path, '\\');
    {
        const char *alt = kstrrchr(path, '/');
        if (!slash || (alt && alt > slash))
            slash = alt;
    }
    base = slash ? slash + 1 : path;
    if (kstrchr(base, '.'))
        return rc;

    kstrcpy(candidate, path);
    kstrcpy(candidate + length, ".TXE");
    return txe_run(candidate, args);
}

int shell_read_line(char *buffer, size_t capacity)
{
    uint32_t length = 0;

    if (!buffer || capacity < 2)
        return TX_ERR_INVAL;
    buffer[0] = 0;

    for (;;) {
        hal_input_event_t ev;
        uint8_t c;

        if (!hal_input_wait(&ev, HAL_INPUT_WAIT_FOREVER))
            continue;
        if (ev.type != HAL_INPUT_KEY)
            continue;
        if (!ev.pressed)
            continue;
        if (ev.key == HAL_KEY_ESCAPE) {
            hal_console_putc('\r');
            hal_console_putc('\n');
            buffer[0] = 0;
            return TX_ERR_CANCEL;
        }
        if (ev.key != HAL_KEY_NONE)
            continue;

        c = ev.ch;
        if (c == '\r') {
            hal_console_putc('\r');
            hal_console_putc('\n');
            buffer[length] = 0;
            return (int)length;
        }
        if (c == '\b') {
            if (length > 0) {
                --length;
                hal_console_putc('\b');
                hal_console_putc(' ');
                hal_console_putc('\b');
            }
            continue;
        }
        if (c == 0x03) {                   /* Ctrl+C */
            hal_console_putc('^');
            hal_console_putc('C');
            hal_console_putc('\r');
            hal_console_putc('\n');
            buffer[0] = 0;
            return TX_ERR_CANCEL;
        }
        if (c < 0x20 && c != '\t')
            continue;
        if (length + 1 >= capacity)
            continue;
        buffer[length++] = (char)c;
        hal_console_putc((char)c);
    }
}

static int tokenize(char *line, char *argv[], int max_args)
{
    int argc = 0;
    char *p = line;

    while (*p) {
        while (*p == ' ' || *p == '\t')
            ++p;
        if (!*p)
            break;
        if (argc >= max_args)
            break;
        if (*p == '"') {
            ++p;
            argv[argc++] = p;
            while (*p && *p != '"')
                ++p;
            if (*p == '"')
                *p++ = 0;
        } else {
            argv[argc++] = p;
            while (*p && *p != ' ' && *p != '\t')
                ++p;
            if (*p)
                *p++ = 0;
        }
    }
    return argc;
}

static const shell_command_t *find_command(const char *name)
{
    uint32_t i;
    for (i = 0; i < TX_ARRAY_SIZE(commands); ++i) {
        if (kstricmp(commands[i].name, name) == 0)
            return &commands[i];
    }
    return NULL;
}

int shell_cmd_help(int argc, char **argv)
{
    uint32_t i;
    if (argc > 1) {
        const shell_command_t *cmd = find_command(argv[1]);
        if (!cmd) {
            kprintf("No help for '%s'.\r\n", argv[1]);
            return TX_ERR_NOENT;
        }
        if (kstricmp(cmd->name, "FDISK") == 0) {
            fdisk_print_help();
            return TX_OK;
        }
        if (kstricmp(cmd->name, "COPY") == 0) {
            kprintf("%s\r\n", cmd->summary);
            kprintf("  COPY file [dir]dest  copy one file (into dest dir if given)\r\n");
            kprintf("  COPY dir  dest       create dest if needed and copy all files below it\r\n");
            return TX_OK;
        }
        if (kstricmp(cmd->name, "MD") == 0) {
            kprintf("%s\r\n", cmd->summary);
            kprintf("  Example: MD C:\\GAMES   MD A:\\NEWDIR\r\n");
            return TX_OK;
        }
        kprintf("%s\r\n", cmd->summary);
        return TX_OK;
    }

    kprintf("%s\r\n", TXOS_BANNER);
    kprintf("Built-in commands:\r\n");
    for (i = 0; i < TX_ARRAY_SIZE(commands); ++i)
        kprintf("  %s\r\n", commands[i].summary);
    kprintf("\r\nPrograms ending in .TXE run from the current directory; "
            "the extension is optional.\r\n");
    kprintf("Paths use drive letters and backslashes, e.g. C:\\BIN\\EDIT.TXE."
            "\r\n");
    kprintf("Type a drive letter and colon (A:, C:) to switch the current "
            "drive.\r\n");
    return TX_OK;
}

int shell_cmd_calc(int argc, char **argv)
{
    TX_UNUSED_VAR(argv);
    if (argc > 1) {
        kprintf("Usage: CALC\r\n");
        return TX_ERR_INVAL;
    }
    return calc_run();
}

int shell_cmd_edit(int argc, char **argv)
{
    if (argc > 2) {
        kprintf("Usage: EDIT [file]\r\n");
        return TX_ERR_INVAL;
    }
    return editor_run(argc > 1 ? argv[1] : NULL);
}

int shell_cmd_fdisk(int argc, char **argv)
{
    uint32_t disk = 0xFFFFFFFFu;

    if (argc > 2) {
        kprintf("Usage: FDISK [disk|drive:]\r\n");
        return TX_ERR_INVAL;
    }
    if (argc == 2) {
        if (kstricmp(argv[1], "/?") == 0 || kstricmp(argv[1], "/H") == 0) {
            fdisk_print_help();
            return TX_OK;
        }
        if (!kparse_u32(argv[1], &disk)) {
            /* Accept C: or just C as a convenience, and map the mounted
             * drive to its underlying physical block device. */
            char letter = argv[1][0];
            bool drive_form = (argv[1][1] == ':' && argv[1][2] == 0) ||
                              (argv[1][1] == 0);
            hal_block_device_t *device = NULL;
            uint32_t partition_lba = 0;
            uint32_t i;

            if (letter >= 'a' && letter <= 'z')
                letter = (char)(letter - 'a' + 'A');
            if (!drive_form || letter < 'A' || letter > 'Z' ||
                fs_drive_device((uint8_t)(letter - 'A'), &device,
                                &partition_lba) != TX_OK) {
                kprintf("Usage: FDISK [disk|drive:]\r\n");
                if (drive_form && letter >= 'A' && letter <= 'Z')
                    kprintf("Drive %c: is not mounted.\r\n", letter);
                return TX_ERR_INVAL;
            }
            TX_UNUSED_VAR(partition_lba);
            for (i = 0; i < hal_block_count(); ++i) {
                if (hal_block_get(i) == device) {
                    disk = i;
                    break;
                }
            }
            if (disk == 0xFFFFFFFFu) {
                kprintf("FDISK: cannot locate disk for %c:.\r\n", letter);
                return TX_ERR_NODEV;
            }
        }
    }
    return fdisk_run(disk);
}

int shell_cmd_run(int argc, char **argv)
{
    char tail[TX_SHELL_LINE_MAX];
    int rc;

    if (argc < 2) {
        kprintf("Usage: RUN file [args]\r\n");
        return TX_ERR_INVAL;
    }
    rc = build_tail(argv, 2, argc, tail, sizeof(tail));
    if (rc != TX_OK) {
        shell_print_error("RUN", rc);
        return rc;
    }
    rc = shell_run_program(argv[1], tail);
    if (rc < 0)
        shell_print_error(argv[1], rc);
    else if (rc > 0)
        kprintf("[exit code %d]\r\n", rc);
    return TX_OK;
}

void shell_prompt(void)
{
    kputs("TX>");
}

int shell_init(void)
{
    return TX_OK;
}

void shell_run(void)
{
    char line[TX_SHELL_LINE_MAX];
    char *argv[SHELL_MAX_ARGS];

    for (;;) {
        int length;
        int argc;
        const shell_command_t *cmd;
        char tail[TX_SHELL_LINE_MAX];

        shell_prompt();
        length = shell_read_line(line, sizeof(line));
        if (length <= 0)
            continue;

        argc = tokenize(kstrtrim(line), argv, SHELL_MAX_ARGS);
        if (argc == 0)
            continue;

        /* DOS-style drive switch: typing "A:" or "C:" changes the current
         * drive instead of being looked up as a program name. */
        if (argc == 1 && argv[0][1] == ':' && argv[0][2] == 0 &&
            ((argv[0][0] >= 'A' && argv[0][0] <= 'Z') ||
             (argv[0][0] >= 'a' && argv[0][0] <= 'z'))) {
            int rc = fs_set_drive(argv[0][0]);
            if (rc != TX_OK)
                shell_print_error(argv[0], rc);
            continue;
        }

        cmd = find_command(argv[0]);
        if (cmd) {
            int rc = cmd->handler(argc, argv);
            if (rc != TX_OK && rc != TX_ERR_CANCEL &&
                rc != TX_ERR_NOENT && cmd->handler != shell_cmd_help) {
                /* Most handlers print their own diagnostics.  Keep this
                 * fallback quiet for commands like DIR where "no files"
                 * is not unusual. */
            }
            continue;
        }

        if (build_tail(argv, 1, argc, tail, sizeof(tail)) != TX_OK) {
            kprintf("Command line too long.\r\n");
            continue;
        }
        {
            int rc = shell_run_program(argv[0], tail);
            if (rc < 0)
                shell_print_error(argv[0], rc);
            else if (rc > 0)
                kprintf("[exit code %d]\r\n", rc);
        }
    }
}
