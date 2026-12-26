/*
 * TX/OS - kernel/exec/txe.c
 * Flat executable loader and INT 0x30 system services.
 */
#include "kernel/exec/txe_loader.h"
#include "txe.h"
#include "kernel/fs/fs.h"
#include "boot/bootinfo.h"
#include "hal/irq/irq.h"
#include "hal/console/console.h"
#include "hal/input/input.h"
#include "hal/mem/mem.h"
#include "hal/timer/timer.h"
#include "drivers/vesa/vesa.h"
#include "config.h"
#include "kstring.h"
#include "kprintf.h"

typedef struct txe_handle {
    fs_file_t file;
    bool      open;
} txe_handle_t;

typedef struct txe_dir_handle {
    fs_dir_iter_t iter;
    bool          open;
} txe_dir_handle_t;

static txe_handle_t handles[TXE_MAX_HANDLES];
static txe_dir_handle_t dir_handles[TXE_MAX_DIR_HANDLES];
static char args_buffer[TX_SHELL_LINE_MAX];
static bool active;
static bool exit_requested;
static uint8_t exit_code;

/* Assembly entry/exit helpers (txe_entry.S). */
extern void txe_call_flat(uint32_t entry, uint32_t args, uint32_t stack_top);
extern void txe_exit_trampoline(void);

static void close_all_handles(void)
{
    uint32_t i;
    for (i = 0; i < TXE_MAX_HANDLES; ++i) {
        if (handles[i].open) {
            (void)fs_close(&handles[i].file);
            handles[i].open = false;
        }
    }
    for (i = 0; i < TXE_MAX_DIR_HANDLES; ++i) {
        if (dir_handles[i].open) {
            (void)fs_closedir(&dir_handles[i].iter);
            dir_handles[i].open = false;
        }
    }
}

static uint32_t read_line(char *buffer, uint32_t capacity)
{
    uint32_t length = 0;

    if (!buffer || capacity == 0)
        return TX_ERR_INVAL;
    buffer[0] = 0;

    for (;;) {
        hal_input_event_t ev;
        if (!hal_input_wait(&ev, HAL_INPUT_WAIT_FOREVER))
            continue;
        if (ev.type != HAL_INPUT_KEY)
            continue;
        if (!ev.pressed)
            continue;

        if (ev.key == HAL_KEY_ESCAPE)
            return TX_ERR_CANCEL;
        if (ev.key != HAL_KEY_NONE)
            continue;

        if (ev.ch == '\r') {
            hal_console_putc('\r');
            hal_console_putc('\n');
            buffer[length] = 0;
            return length;
        }
        if (ev.ch == '\b') {
            if (length > 0) {
                --length;
                hal_console_putc('\b');
                hal_console_putc(' ');
                hal_console_putc('\b');
            }
            continue;
        }
        if (ev.ch == 0x03)                    /* Ctrl+C */
            return TX_ERR_CANCEL;
        if (ev.ch < 0x20 && ev.ch != '\t')
            continue;
        if (length + 1 >= capacity) {
            continue;
        }
        buffer[length++] = (char)ev.ch;
        hal_console_putc((char)ev.ch);
    }
}

static uint32_t sys_open(const char *path, uint32_t flags)
{
    uint32_t i;
    if (!path)
        return TX_ERR_INVAL;
    for (i = 0; i < TXE_MAX_HANDLES; ++i) {
        if (!handles[i].open) {
            int rc = fs_open(path, (uint8_t)flags, &handles[i].file);
            if (rc != TX_OK)
                return (uint32_t)rc;
            handles[i].open = true;
            return i;
        }
    }
    return TX_ERR_FULL;
}

static uint32_t sys_read(uint32_t handle, void *buffer, uint32_t count)
{
    int rc;
    if (handle >= TXE_MAX_HANDLES || !handles[handle].open || !buffer)
        return TX_ERR_INVAL;
    if (count > 16u * 1024u * 1024u)
        return TX_ERR_RANGE;
    rc = fs_read(&handles[handle].file, buffer, count);
    return (uint32_t)rc;
}

static uint32_t sys_write(uint32_t handle, const void *buffer, uint32_t count)
{
    int rc;
    if (handle >= TXE_MAX_HANDLES || !handles[handle].open || !buffer)
        return TX_ERR_INVAL;
    if (count > 16u * 1024u * 1024u)
        return TX_ERR_RANGE;
    rc = fs_write(&handles[handle].file, buffer, count);
    return (uint32_t)rc;
}

static uint32_t sys_opendir(const char *path)
{
    uint32_t i;
    if (!path)
        return TX_ERR_INVAL;
    for (i = 0; i < TXE_MAX_DIR_HANDLES; ++i) {
        if (!dir_handles[i].open) {
            int rc = fs_opendir(path, &dir_handles[i].iter);
            if (rc != TX_OK)
                return (uint32_t)rc;
            dir_handles[i].open = true;
            return i;
        }
    }
    return TX_ERR_FULL;
}

static uint32_t sys_readdir(uint32_t handle, txe_dirent_t *out)
{
    fs_stat_t st;
    int rc;
    if (handle >= TXE_MAX_DIR_HANDLES || !dir_handles[handle].open || !out)
        return TX_ERR_INVAL;
    rc = fs_readdir(&dir_handles[handle].iter, &st);
    if (rc == 1) {
        kmemset(out, 0, sizeof(*out));
        kstrncpy(out->name, st.name, sizeof(out->name) - 1);
        out->name[sizeof(out->name) - 1] = 0;
        out->attr = st.attr;
        out->is_dir = st.is_dir ? 1u : 0u;
        out->reserved = 0;
        out->size = st.size;
        out->first_cluster = st.first_cluster;
        out->date = st.date;
        out->time = st.time;
        return 1;
    }
    return (uint32_t)rc;
}

static uint32_t sys_closedir(uint32_t handle)
{
    int rc;
    if (handle >= TXE_MAX_DIR_HANDLES || !dir_handles[handle].open)
        return TX_ERR_INVAL;
    rc = fs_closedir(&dir_handles[handle].iter);
    dir_handles[handle].open = false;
    return (uint32_t)rc;
}

static bool txe_drive_index(uint32_t letter_raw, uint8_t *index_out)
{
    char c = (char)(letter_raw & 0xFFu);
    if (c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');
    if (c < 'A' || c > 'Z' || !index_out)
        return false;
    *index_out = (uint8_t)(c - 'A');
    return true;
}

static uint32_t sys_diskinfo(uint32_t letter_raw, txe_disk_info_t *out)
{
    uint8_t idx;
    hal_block_device_t *device = NULL;
    uint32_t partition_lba = 0;
    uint32_t device_index = 0xFFFFFFFFu;
    uint32_t i;
    uint32_t free_bytes;
    bool free_known = false;
    int rc;

    if (!out || !txe_drive_index(letter_raw, &idx))
        return TX_ERR_INVAL;
    rc = fs_drive_device(idx, &device, &partition_lba);
    if (rc != TX_OK)
        return (uint32_t)rc;

    for (i = 0; i < hal_block_count(); ++i) {
        if (hal_block_get(i) == device) {
            device_index = i;
            break;
        }
    }
    free_bytes = fs_free_bytes(idx, &free_known);

    kmemset(out, 0, sizeof(*out));
    out->device_index = device_index;
    out->sector_count = device->sector_count;
    out->partition_lba = partition_lba;
    out->sector_size = device->sector_size;
    out->free_bytes = free_bytes;
    kstrncpy(out->device, device->name, sizeof(out->device) - 1);
    out->device[sizeof(out->device) - 1] = 0;
    out->read_only = device->read_only ? 1u : 0u;
    out->removable = device->removable ? 1u : 0u;
    out->free_known = free_known ? 1u : 0u;
    return TX_OK;
}

static uint32_t sys_sector_io(uint32_t letter_raw, uint32_t lba, void *buffer,
                              uint32_t count, bool write)
{
    uint8_t idx;
    hal_block_device_t *device = NULL;
    int rc;

    if (!buffer || !txe_drive_index(letter_raw, &idx))
        return TX_ERR_INVAL;
    if (count == 0 || count > 1024u)
        return TX_ERR_RANGE;
    rc = fs_drive_device(idx, &device, NULL);
    if (rc != TX_OK)
        return (uint32_t)rc;
    if (write)
        return (uint32_t)hal_block_write(device, lba, count, buffer);
    return (uint32_t)hal_block_read(device, lba, count, buffer);
}

static uint32_t sys_input_poll(txe_input_event_t *out)
{
    hal_input_event_t ev;

    if (!out)
        return (uint32_t)TX_ERR_INVAL;
    if (!hal_input_poll(&ev))
        return 0;
    kmemset(out, 0, sizeof(*out));
    out->type = ev.type;
    out->modifiers = ev.modifiers;
    out->key = ev.key;
    out->ch = ev.ch;
    out->pressed = ev.pressed;
    if (ev.type == HAL_INPUT_POINTER) {
        out->pointer_x = ev.pointer_x;
        out->pointer_y = ev.pointer_y;
        out->buttons = ev.buttons;
    }
    return 1;
}

static void fill_vesa_mode(txe_vesa_mode_t *out, uint16_t mode,
                           const vbe_mode_info_t *mi)
{
    kmemset(out, 0, sizeof(*out));
    out->mode = mode;
    out->width = mi->width;
    out->height = mi->height;
    out->bpp = mi->bpp;
    out->pitch = mi->bytes_per_scanline;
    out->memory_model = mi->memory_model;
    out->red_position = mi->red_position;
    out->red_mask = mi->red_mask;
    out->green_position = mi->green_position;
    out->green_mask = mi->green_mask;
    out->blue_position = mi->blue_position;
    out->blue_mask = mi->blue_mask;
    out->framebuffer = mi->framebuffer;
}

static uint32_t sys_vesa_info(txe_vesa_info_t *out)
{
    const vesa_display_t *d;

    if (!out)
        return (uint32_t)TX_ERR_INVAL;
    kmemset(out, 0, sizeof(*out));
    if (!vesa_available())
        return (uint32_t)TX_ERR_UNSUPPORTED;
    d = vesa_display();
    out->version = vesa_version();
    out->mode_count = (uint16_t)vesa_mode_count();
    out->current_mode = d->mode;
    out->width = d->width;
    out->height = d->height;
    out->bpp = d->bpp;
    out->pitch = d->pitch;
    out->framebuffer = d->framebuffer;
    out->available = 1;
    out->linear = d->linear ? 1u : 0u;
    out->graphics = vesa_graphics_active() ? 1u : 0u;
    return TX_OK;
}

static uint32_t sys_vesa_mode_enum(uint32_t index, txe_vesa_mode_t *out)
{
    const vesa_mode_entry_t *entry;

    if (!out)
        return (uint32_t)TX_ERR_INVAL;
    if (!vesa_available())
        return (uint32_t)TX_ERR_UNSUPPORTED;
    entry = vesa_mode_entry(index);
    if (!entry)
        return 0;
    fill_vesa_mode(out, entry->mode, &entry->info);
    return 1;
}

static uint32_t sys_vesa_mode_info(uint16_t mode, txe_vesa_mode_t *out)
{
    vbe_mode_info_t mi;
    int rc;

    if (!out)
        return (uint32_t)TX_ERR_INVAL;
    rc = vesa_get_mode_info(mode, &mi);
    if (rc != TX_OK)
        return (uint32_t)rc;
    fill_vesa_mode(out, (uint16_t)(mode & VBE_MODE_NUMBER_MASK), &mi);
    return TX_OK;
}

static uint32_t sys_vesa_restore(void)
{
    bool was_graphics = vesa_graphics_active();
    int rc = vesa_restore_text();
    if (rc == TX_OK && was_graphics)
        hal_console_redraw();
    return (uint32_t)rc;
}

static void txe_syscall(irq_regs_t *regs)
{
    uint8_t function = (uint8_t)((regs->eax >> 8) & 0xFFu);

    if (!active) {
        regs->eax = (uint32_t)TX_ERR_INVAL;
        return;
    }

    /* Interrupt gates clear IF; system calls may block for keyboard input,
     * so run the service with interrupts enabled.  IRET restores the
     * caller's original IF value. */
    hal_irq_enable();

    switch (function) {
    case TXE_SYS_EXIT:
        exit_code = (uint8_t)(regs->ebx & 0xFFu);
        exit_requested = true;
        close_all_handles();
        regs->eax = 0;
        regs->eip = (uint32_t)txe_exit_trampoline;
        return;

    case TXE_SYS_PUTC:
        hal_console_putc((char)(regs->ebx & 0xFFu));
        regs->eax = 0;
        return;

    case TXE_SYS_WRITE: {
        const char *text = (const char *)regs->edx;
        uint32_t count = regs->ecx;
        uint32_t i;
        if (!text) {
            regs->eax = (uint32_t)TX_ERR_INVAL;
            return;
        }
        if (count > 1024u * 1024u)
            count = 1024u * 1024u;
        for (i = 0; i < count; ++i) {
            if (!text[i])
                break;
            hal_console_putc(text[i]);
        }
        regs->eax = i;
        return;
    }

    case TXE_SYS_READLINE:
        regs->eax = read_line((char *)regs->edx, regs->ecx);
        return;

    case TXE_SYS_OPEN:
        regs->eax = sys_open((const char *)regs->edx, regs->ebx);
        return;

    case TXE_SYS_READ:
        regs->eax = sys_read(regs->ebx, (void *)regs->edx, regs->ecx);
        return;

    case TXE_SYS_WRITE_FILE:
        regs->eax = sys_write(regs->ebx, (const void *)regs->edx, regs->ecx);
        return;

    case TXE_SYS_CLOSE:
        if (regs->ebx >= TXE_MAX_HANDLES || !handles[regs->ebx].open) {
            regs->eax = (uint32_t)TX_ERR_INVAL;
            return;
        }
        regs->eax = (uint32_t)fs_close(&handles[regs->ebx].file);
        handles[regs->ebx].open = false;
        return;

    case TXE_SYS_SEEK:
        if (regs->ebx >= TXE_MAX_HANDLES || !handles[regs->ebx].open) {
            regs->eax = (uint32_t)TX_ERR_INVAL;
            return;
        }
        regs->eax = (uint32_t)fs_seek(&handles[regs->ebx].file,
                                      (int32_t)regs->ecx,
                                      (int)regs->edx);
        return;

    case TXE_SYS_ARGS:
        regs->eax = (uint32_t)args_buffer;
        return;

    case TXE_SYS_GETCWD: {
        char *buffer = (char *)regs->edx;
        int rc;
        if (!buffer || regs->ecx < 4) {
            regs->eax = (uint32_t)TX_ERR_INVAL;
            return;
        }
        rc = fs_getcwd(buffer, regs->ecx);
        regs->eax = (uint32_t)rc;
        return;
    }

    case TXE_SYS_CHDIR:
        regs->eax = (uint32_t)fs_chdir((const char *)regs->edx);
        return;

    case TXE_SYS_STAT: {
        fs_stat_t st;
        txe_stat_t *out = (txe_stat_t *)regs->ecx;
        int rc;
        if (!out) {
            regs->eax = (uint32_t)TX_ERR_INVAL;
            return;
        }
        rc = fs_stat((const char *)regs->edx, &st);
        if (rc == TX_OK) {
            out->attr = st.attr;
            out->is_dir = st.is_dir ? 1u : 0u;
            out->reserved = 0;
            out->size = st.size;
            out->first_cluster = st.first_cluster;
            out->date = st.date;
            out->time = st.time;
        }
        regs->eax = (uint32_t)rc;
        return;
    }

    case TXE_SYS_ALLOC:
        if (regs->ecx > 1024u * 1024u)
            regs->eax = 0;
        else
            regs->eax = (uint32_t)kmalloc(regs->ecx);
        return;

    case TXE_SYS_FREE:
        kfree((void *)regs->edx);
        regs->eax = 0;
        return;

    case TXE_SYS_VERSION:
        regs->eax = 2u;                       /* TX/OS 0.7 TXE ABI */
        return;

    case TXE_SYS_TICKS:
        regs->eax = hal_timer_ms();
        return;

    case TXE_SYS_SLEEP:
        hal_timer_sleep_ms(regs->ecx);
        regs->eax = 0;
        return;

    case TXE_SYS_DELETE:
        regs->eax = (uint32_t)fs_delete((const char *)regs->edx);
        return;

    case TXE_SYS_RENAME:
        regs->eax = (uint32_t)fs_rename((const char *)regs->edx,
                                        (const char *)regs->ecx);
        return;

    case TXE_SYS_SET_DRIVE:
        regs->eax = (uint32_t)fs_set_drive((char)(regs->ebx & 0xFFu));
        return;

    case TXE_SYS_CLEAR:
        hal_console_clear();
        regs->eax = 0;
        return;

    case TXE_SYS_MKDIR:
        regs->eax = (uint32_t)fs_mkdir((const char *)regs->edx);
        return;

    case TXE_SYS_OPENDIR:
        regs->eax = sys_opendir((const char *)regs->edx);
        return;

    case TXE_SYS_READDIR:
        regs->eax = sys_readdir(regs->ebx, (txe_dirent_t *)regs->edx);
        return;

    case TXE_SYS_CLOSEDIR:
        regs->eax = sys_closedir(regs->ebx);
        return;

    case TXE_SYS_DISKINFO:
        regs->eax = sys_diskinfo(regs->ebx, (txe_disk_info_t *)regs->edx);
        return;

    case TXE_SYS_READ_SECTORS:
        regs->eax = sys_sector_io(regs->ebx, regs->ecx,
                                  (void *)regs->edx, regs->esi, false);
        return;

    case TXE_SYS_WRITE_SECTORS:
        regs->eax = sys_sector_io(regs->ebx, regs->ecx,
                                  (void *)regs->edx, regs->esi, true);
        return;

    case TXE_SYS_INPUT_POLL:
        regs->eax = sys_input_poll((txe_input_event_t *)regs->edx);
        return;

    case TXE_SYS_VESA_INFO:
        regs->eax = sys_vesa_info((txe_vesa_info_t *)regs->edx);
        return;

    case TXE_SYS_VESA_MODE_ENUM:
        regs->eax = sys_vesa_mode_enum(regs->ebx,
                                       (txe_vesa_mode_t *)regs->edx);
        return;

    case TXE_SYS_VESA_MODE_INFO:
        if (regs->ebx > 0xFFFFu) {
            regs->eax = (uint32_t)TX_ERR_INVAL;
            return;
        }
        regs->eax = sys_vesa_mode_info((uint16_t)regs->ebx,
                                       (txe_vesa_mode_t *)regs->edx);
        return;

    case TXE_SYS_VESA_SET_MODE:
        if (regs->ebx > 0xFFFFu) {
            regs->eax = (uint32_t)TX_ERR_INVAL;
            return;
        }
        regs->eax = (uint32_t)vesa_set_mode((uint16_t)regs->ebx);
        return;

    case TXE_SYS_VESA_RESTORE_TEXT:
        regs->eax = sys_vesa_restore();
        return;

    default:
        regs->eax = (uint32_t)TX_ERR_UNSUPPORTED;
        return;
    }
}

int txe_init(void)
{
    int rc = hal_irq_install_vector(0x30, txe_syscall, true);
    if (rc != TX_OK)
        return rc;
    klog("txe", "Flat executable service gate installed at INT 30h");
    return TX_OK;
}

bool txe_active(void) { return active; }

int txe_run(const char *path, const char *args)
{
    fs_stat_t st;
    fs_file_t file;
    uint32_t bytes;
    uint32_t done = 0;
    uint32_t stack_top;
    uint32_t limit;
    int rc;

    if (!path || !*path)
        return TX_ERR_INVAL;
    if (active)
        return TX_ERR_BUSY;

    rc = fs_stat(path, &st);
    if (rc != TX_OK)
        return rc;
    if (st.is_dir)
        return TX_ERR_ISDIR;
    if (st.size == 0)
        return TX_ERR_EOF;

    /* The stack begins at a 16-byte boundary near TXE_LOAD_END and grows
     * down through TXE_DEFAULT_STACK bytes.  The image limit must stop at
     * the stack's lowest address, not merely END - STACK. */
    stack_top = (TXE_LOAD_END - 16u) & ~15u;
    limit = stack_top - TXE_DEFAULT_STACK - TXE_LOAD_BASE;
    if (st.size > limit)
        return TX_ERR_NOMEM;
    if (boot_address_in_module(TXE_LOAD_BASE,
                               TXE_LOAD_END - TXE_LOAD_BASE))
        return TX_ERR_BUSY;

    rc = fs_open(path, FS_OPEN_READ, &file);
    if (rc != TX_OK)
        return rc;

    bytes = st.size;
    while (done < bytes) {
        int n = fs_read(&file, (void *)(TXE_LOAD_BASE + done), bytes - done);
        if (n <= 0) {
            (void)fs_close(&file);
            return n < 0 ? n : TX_ERR_EOF;
        }
        done += (uint32_t)n;
    }
    (void)fs_close(&file);

    kstrncpy(args_buffer, args ? args : "", sizeof(args_buffer) - 1);
    args_buffer[sizeof(args_buffer) - 1] = 0;

    close_all_handles();
    kmemset(handles, 0, sizeof(handles));
    kmemset(dir_handles, 0, sizeof(dir_handles));
    exit_requested = false;
    exit_code = 0;
    active = true;

    klog("txe", "Running %s (%u bytes) at %08X", path, st.size,
         TXE_LOAD_BASE);
    txe_call_flat(TXE_LOAD_BASE, (uint32_t)args_buffer, stack_top);

    /* A program may leave the adapter in a VESA graphics mode.  Hand it
     * back to VGA text mode before the shell gets control again. */
    if (vesa_graphics_active()) {
        (void)vesa_restore_text();
        hal_console_redraw();
    }

    active = false;
    close_all_handles();
    if (exit_requested)
        return (int)exit_code;
    return TX_OK;
}
