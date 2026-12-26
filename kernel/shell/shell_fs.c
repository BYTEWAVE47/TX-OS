/*
 * TX/OS - kernel/shell/shell_fs.c
 * DIR, CD, TYPE, DEL, COPY and REN built-ins.
 */
#include "kernel/shell/shell_internal.h"
#include "kernel/fs/fs.h"
#include "hal/console/console.h"
#include "config.h"
#include "kstring.h"
#include "kprintf.h"

static uint8_t dir_target_drive(const char *spec)
{
    uint8_t drive = fs_current_drive();
    if (spec && spec[0] && spec[1] == ':') {
        char letter = spec[0];
        if (letter >= 'a' && letter <= 'z')
            letter = (char)(letter - 'a' + 'A');
        if (letter >= 'A' && letter <= 'Z') {
            uint8_t index = (uint8_t)(letter - 'A');
            if (index < FS_MAX_DRIVES)
                drive = index;
        }
    }
    return drive;
}

static void strip_last_component(char *path)
{
    char *slash;
    if (!path || !*path)
        return;
    slash = kstrrchr(path, '\\');
    if (!slash) {
        path[0] = '\\';
        path[1] = 0;
        return;
    }
    if (slash == path) {
        path[1] = 0;
        return;
    }
    *slash = 0;
}

static void print_dir_header(const char *spec, bool file_entry, uint8_t drive)
{
    char absolute[FS_CWD_MAX];
    char display[FS_CWD_MAX + 4];
    uint8_t resolved_drive = drive;

    if (fs_resolve_path(spec, &resolved_drive, absolute,
                        sizeof(absolute)) == TX_OK) {
        const char *base = kstrrchr(absolute, '\\');
        base = base ? base + 1 : absolute;
        if (file_entry || kstrchr(base, '*') || kstrchr(base, '?'))
            strip_last_component(absolute);
        ksnprintf(display, sizeof(display), "%c:%s",
                  (char)('A' + resolved_drive), absolute);
        kprintf(" Directory of %s\r\n\r\n", display);
    } else {
        char cwd[FS_CWD_MAX];
        if (fs_getcwd_for(drive, cwd, sizeof(cwd)) == TX_OK)
            kprintf(" Directory of %s\r\n\r\n", cwd);
        else
            kprintf(" Directory\r\n\r\n");
    }
    shell_put_padded("Name", 12, true);
    shell_put_padded("Size", 10, false);
    kputc(' ');
    kputs("Modified");
    kprintf("\r\n");
}

static void print_dir_entry(const fs_stat_t *entry)
{
    char size_text[16];
    char date_text[24];

    shell_put_padded(entry->name, 12, true);
    if (entry->is_dir) {
        kstrcpy(size_text, "<DIR>");
    } else {
        ksnprintf(size_text, sizeof(size_text), "%u", entry->size);
    }
    shell_put_padded(size_text, 10, false);
    kputc(' ');
    shell_format_date(entry->date, entry->time, date_text, sizeof(date_text));
    kputs(date_text);
    kprintf("\r\n");
}

int shell_cmd_dir(int argc, char **argv)
{
    fs_dir_iter_t iter;
    fs_stat_t entry;
    const char *spec;
    uint32_t files = 0;
    uint32_t dirs = 0;
    uint32_t bytes = 0;
    uint8_t target_drive;
    int rc;

    if (argc > 2) {
        kprintf("Usage: DIR [path]\r\n");
        return TX_ERR_INVAL;
    }
    spec = argc > 1 ? argv[1] : "*.*";
    target_drive = dir_target_drive(spec);
    rc = fs_opendir(spec, &iter);
    if (rc == TX_ERR_NOTDIR) {
        fs_stat_t single;
        rc = fs_stat(spec, &single);
        if (rc != TX_OK) {
            shell_print_error(spec, rc);
            return rc;
        }
        print_dir_header(spec, true, target_drive);
        print_dir_entry(&single);
        return TX_OK;
    }
    if (rc != TX_OK) {
        shell_print_error(spec, rc);
        return rc;
    }

    print_dir_header(argc > 1 ? spec : "", false, target_drive);
    while ((rc = fs_readdir(&iter, &entry)) > 0) {
        print_dir_entry(&entry);
        if (entry.is_dir)
            ++dirs;
        else {
            ++files;
            if (bytes <= 0xFFFFFFFFu - entry.size)
                bytes += entry.size;
            else
                bytes = 0xFFFFFFFFu;
        }
    }
    fs_closedir(&iter);
    if (rc < 0) {
        shell_print_error("DIR", rc);
        return rc;
    }

    kprintf("\r\n");
    kprintf("%u file(s) %u dir(s) %u byte(s)", files, dirs, bytes);
    {
        bool known = false;
        uint32_t free_bytes = fs_free_bytes(target_drive, &known);
        if (known)
            kprintf("   %u byte(s) free", free_bytes);
    }
    kprintf("\r\n");
    return TX_OK;
}

int shell_cmd_cd(int argc, char **argv)
{
    char cwd[FS_CWD_MAX];
    int rc;

    if (argc > 2) {
        kprintf("Usage: CD [path]\r\n");
        return TX_ERR_INVAL;
    }
    if (argc == 1) {
        rc = fs_getcwd(cwd, sizeof(cwd));
        if (rc == TX_OK)
            kprintf("%s\r\n", cwd);
        else
            shell_print_error("CD", rc);
        return rc;
    }
    rc = fs_chdir(argv[1]);
    if (rc != TX_OK) {
        shell_print_error(argv[1], rc);
        return rc;
    }
    return TX_OK;
}

int shell_cmd_type(int argc, char **argv)
{
    fs_file_t file;
    char buffer[512];
    int rc;
    bool last_was_newline = true;

    if (argc != 2) {
        kprintf("Usage: TYPE file\r\n");
        return TX_ERR_INVAL;
    }
    rc = fs_open(argv[1], FS_OPEN_READ, &file);
    if (rc != TX_OK) {
        shell_print_error(argv[1], rc);
        return rc;
    }

    for (;;) {
        int n = fs_read(&file, buffer, sizeof(buffer));
        int i;
        if (n < 0) {
            fs_close(&file);
            shell_print_error(argv[1], n);
            return n;
        }
        if (n == 0)
            break;
        for (i = 0; i < n; ++i) {
            hal_console_putc(buffer[i]);
            last_was_newline = (buffer[i] == '\n');
        }
    }
    fs_close(&file);
    if (!last_was_newline)
        kprintf("\r\n");
    return TX_OK;
}

static const char *last_separator(const char *path)
{
    const char *slash = kstrrchr(path, '\\');
    const char *alt = kstrrchr(path, '/');
    if (!slash || (alt && alt > slash))
        slash = alt;
    return slash;
}

static const char *base_name(const char *path)
{
    const char *slash = last_separator(path);
    return slash ? slash + 1 : path;
}

static void build_delete_path(const char *spec, const char *name,
                              char *out, size_t out_size)
{
    const char *slash = last_separator(spec);
    size_t prefix = 0;

    out[0] = 0;
    if (slash) {
        prefix = (size_t)(slash - spec) + 1u;
    } else if (spec[0] && spec[1] == ':') {
        prefix = 2u;
    }
    if (prefix + kstrlen(name) + 1u >= out_size) {
        out[0] = 0;
        return;
    }
    if (prefix) {
        kmemcpy(out, spec, prefix);
        out[prefix] = 0;
    }
    kstrcat(out, name);
}

int shell_cmd_del(int argc, char **argv)
{
    const char *spec;
    bool wildcard = false;
    int rc;

    if (argc > 2) {
        kprintf("Usage: DEL file\r\n");
        return TX_ERR_INVAL;
    }
    if (argc != 2) {
        kprintf("Usage: DEL file\r\n");
        return TX_ERR_INVAL;
    }
    spec = argv[1];
    if (kstrchr(spec, '*') || kstrchr(spec, '?'))
        wildcard = true;

    if (!wildcard) {
        rc = fs_delete(spec);
        if (rc != TX_OK) {
            shell_print_error(spec, rc);
            return rc;
        }
        kprintf("%s deleted.\r\n", spec);
        return TX_OK;
    }

    {
        fs_dir_iter_t iter;
        fs_stat_t entry;
        uint32_t deleted = 0;

        rc = fs_opendir(spec, &iter);
        if (rc != TX_OK) {
            shell_print_error(spec, rc);
            return rc;
        }
        while ((rc = fs_readdir(&iter, &entry)) > 0) {
            char path[FS_CWD_MAX];
            int drc;
            if (entry.is_dir)
                continue;
            build_delete_path(spec, entry.name, path, sizeof(path));
            if (!path[0])
                continue;
            drc = fs_delete(path);
            if (drc == TX_OK) {
                ++deleted;
            } else {
                kprintf("%s: %s\r\n", entry.name, tx_strerror(drc));
            }
        }
        fs_closedir(&iter);
        if (rc < 0) {
            shell_print_error("DEL", rc);
            return rc;
        }
        kprintf("%u file(s) deleted.\r\n", deleted);
    }
    return TX_OK;
}

static int append_dir_component(char *out, size_t out_size,
                                const char *directory, const char *name)
{
    size_t dlen = kstrlen(directory);
    size_t nlen = kstrlen(name);
    bool need_sep = dlen > 0 && directory[dlen - 1] != '\\' &&
                    directory[dlen - 1] != '/';

    if (dlen + nlen + (need_sep ? 1u : 0u) + 1u >= out_size)
        return TX_ERR_NAMETOOLONG;
    kstrcpy(out, directory);
    if (need_sep)
        out[dlen++] = '\\';
    kmemcpy(out + dlen, name, nlen + 1u);
    return TX_OK;
}

int shell_cmd_md(int argc, char **argv)
{
    int rc;

    if (argc != 2) {
        kprintf("Usage: MD directory\r\n");
        return TX_ERR_INVAL;
    }
    rc = fs_mkdir(argv[1]);
    if (rc != TX_OK) {
        shell_print_error(argv[1], rc);
        return rc;
    }
    return TX_OK;
}

static int copy_file_contents(const char *source, const char *target,
                              uint32_t *bytes_out)
{
    fs_file_t src;
    fs_file_t dst;
    fs_stat_t dst_stat;
    char destination[FS_CWD_MAX];
    char src_abs[FS_CWD_MAX];
    char dst_abs[FS_CWD_MAX];
    uint8_t src_drive;
    uint8_t dst_drive;
    char buffer[512];
    uint32_t copied = 0;
    int rc;

    if (bytes_out)
        *bytes_out = 0;

    rc = fs_stat(target, &dst_stat);
    if (rc == TX_OK && dst_stat.is_dir) {
        rc = append_dir_component(destination, sizeof(destination),
                                  target, base_name(source));
        if (rc != TX_OK) {
            shell_print_error(target, rc);
            return rc;
        }
    } else if (rc == TX_OK || rc == TX_ERR_NOENT) {
        kstrncpy(destination, target, sizeof(destination) - 1);
        destination[sizeof(destination) - 1] = 0;
    } else {
        shell_print_error(target, rc);
        return rc;
    }

    rc = fs_resolve_path(source, &src_drive, src_abs, sizeof(src_abs));
    if (rc != TX_OK) {
        shell_print_error(source, rc);
        return rc;
    }
    rc = fs_resolve_path(destination, &dst_drive, dst_abs, sizeof(dst_abs));
    if (rc != TX_OK) {
        shell_print_error(destination, rc);
        return rc;
    }
    if (src_drive == dst_drive && kstricmp(src_abs, dst_abs) == 0) {
        kprintf("Source and destination are the same file.\r\n");
        return TX_ERR_INVAL;
    }

    rc = fs_open(source, FS_OPEN_READ, &src);
    if (rc != TX_OK) {
        shell_print_error(source, rc);
        return rc;
    }
    rc = fs_open(destination,
                 (uint8_t)(FS_OPEN_WRITE | FS_OPEN_CREATE | FS_OPEN_TRUNCATE),
                 &dst);
    if (rc != TX_OK) {
        fs_close(&src);
        shell_print_error(destination, rc);
        return rc;
    }

    for (;;) {
        int n = fs_read(&src, buffer, sizeof(buffer));
        int written;
        if (n < 0) {
            rc = n;
            break;
        }
        if (n == 0) {
            rc = TX_OK;
            break;
        }
        written = fs_write(&dst, buffer, (uint32_t)n);
        if (written != n) {
            rc = written < 0 ? written : TX_ERR_IO;
            break;
        }
        if (copied <= 0xFFFFFFFFu - (uint32_t)n)
            copied += (uint32_t)n;
    }

    fs_close(&src);
    {
        int close_rc = fs_close(&dst);
        if (rc == TX_OK && close_rc != TX_OK)
            rc = close_rc;
    }
    if (rc != TX_OK) {
        shell_print_error("COPY", rc);
        return rc;
    }
    if (bytes_out)
        *bytes_out = copied;
    return TX_OK;
}

#define COPY_MAX_DEPTH 6u

static int copy_directory_tree(const char *src_dir, const char *dst_dir,
                               uint32_t depth, uint32_t *files,
                               uint32_t *dirs)
{
    fs_dir_iter_t iter;
    fs_stat_t st;
    fs_stat_t entry;
    int rc;

    if (depth > COPY_MAX_DEPTH)
        return TX_ERR_NAMETOOLONG;

    rc = fs_stat(dst_dir, &st);
    if (rc == TX_OK) {
        if (!st.is_dir) {
            kprintf("%s: destination is not a directory\r\n", dst_dir);
            return TX_ERR_EXIST;
        }
    } else if (rc == TX_ERR_NOENT) {
        rc = fs_mkdir(dst_dir);
        if (rc != TX_OK) {
            shell_print_error(dst_dir, rc);
            return rc;
        }
        ++*dirs;
    } else {
        shell_print_error(dst_dir, rc);
        return rc;
    }

    rc = fs_opendir(src_dir, &iter);
    if (rc != TX_OK) {
        shell_print_error(src_dir, rc);
        return rc;
    }
    while ((rc = fs_readdir(&iter, &entry)) > 0) {
        char src_path[FS_CWD_MAX];
        char dst_path[FS_CWD_MAX];
        int step = append_dir_component(src_path, sizeof(src_path),
                                        src_dir, entry.name);
        if (step == TX_OK)
            step = append_dir_component(dst_path, sizeof(dst_path),
                                        dst_dir, entry.name);
        if (step != TX_OK) {
            fs_closedir(&iter);
            shell_print_error("COPY", step);
            return step;
        }
        if (entry.is_dir) {
            step = copy_directory_tree(src_path, dst_path, depth + 1u,
                                       files, dirs);
        } else {
            uint32_t ignored = 0;
            step = copy_file_contents(src_path, dst_path, &ignored);
            if (step == TX_OK)
                ++*files;
        }
        if (step != TX_OK) {
            fs_closedir(&iter);
            return step;
        }
    }
    fs_closedir(&iter);
    if (rc < 0) {
        shell_print_error(src_dir, rc);
        return rc;
    }
    return TX_OK;
}

int shell_cmd_copy(int argc, char **argv)
{
    fs_stat_t src_stat;
    fs_stat_t dst_stat;
    int rc;

    if (argc != 3) {
        kprintf("Usage: COPY source destination\r\n");
        return TX_ERR_INVAL;
    }
    rc = fs_stat(argv[1], &src_stat);
    if (rc != TX_OK) {
        shell_print_error(argv[1], rc);
        return rc;
    }

    if (src_stat.is_dir) {
        char destination[FS_CWD_MAX];
        uint32_t files = 0;
        uint32_t dirs = 0;

        rc = fs_stat(argv[2], &dst_stat);
        if (rc == TX_OK && dst_stat.is_dir) {
            rc = append_dir_component(destination, sizeof(destination),
                                      argv[2], base_name(argv[1]));
            if (rc != TX_OK) {
                shell_print_error(argv[2], rc);
                return rc;
            }
        } else if (rc == TX_OK || rc == TX_ERR_NOENT) {
            kstrncpy(destination, argv[2], sizeof(destination) - 1);
            destination[sizeof(destination) - 1] = 0;
        } else {
            shell_print_error(argv[2], rc);
            return rc;
        }
        rc = copy_directory_tree(argv[1], destination, 0, &files, &dirs);
        if (rc != TX_OK)
            return rc;
        kprintf("%u file(s) in %u new dir(s) copied.\r\n", files, dirs);
        return TX_OK;
    }

    {
        uint32_t bytes = 0;
        rc = copy_file_contents(argv[1], argv[2], &bytes);
        if (rc != TX_OK)
            return rc;
        kprintf("%u byte(s) copied.\r\n", bytes);
    }
    return TX_OK;
}

int shell_cmd_ren(int argc, char **argv)
{
    int rc;
    if (argc != 3) {
        kprintf("Usage: REN file newname\r\n");
        return TX_ERR_INVAL;
    }
    rc = fs_rename(argv[1], argv[2]);
    if (rc != TX_OK) {
        shell_print_error(argv[1], rc);
        return rc;
    }
    return TX_OK;
}
