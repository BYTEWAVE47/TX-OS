/*
 * TX/OS - kernel/apps/editor.c
 * Full-screen CP437 text editor.
 *
 * The buffer is a flat byte array with LF line separators.  Line and column
 * positions are derived by scanning, which keeps the data model simple and
 * is comfortably fast for the 64 KiB limit.  F2 saves, F4 opens the
 * prefilled save-path dialog, and Esc/F10 exits through a dirty prompt.
 */
#include "kernel/apps/editor.h"
#include "kernel/fs/fs.h"
#include "hal/console/console.h"
#include "hal/input/input.h"
#include "config.h"
#include "cp437.h"
#include "kstring.h"
#include "kprintf.h"

typedef struct editor_state {
    char     buffer[TX_EDIT_MAX_FILE];
    uint32_t size;
    uint32_t pos;
    uint32_t top_line;
    uint32_t left_col;
    bool     dirty;
    bool     insert_mode;
    char     path[FS_CWD_MAX];
    char     status[80];
} editor_state_t;

static editor_state_t editor;

static uint32_t ed_tab_width(void)
{
    return TX_EDIT_TAB ? TX_EDIT_TAB : 4u;
}

static uint32_t ed_line_start(uint32_t line)
{
    uint32_t i;
    if (line == 0)
        return 0;
    for (i = 0; i < editor.size; ++i) {
        if (editor.buffer[i] == '\n') {
            if (--line == 0)
                return i + 1u;
        }
    }
    return editor.size;
}

static uint32_t ed_line_count(void)
{
    uint32_t i;
    uint32_t count = 1;
    for (i = 0; i < editor.size; ++i) {
        if (editor.buffer[i] == '\n')
            ++count;
    }
    return count;
}

static uint32_t ed_line_end(uint32_t start)
{
    uint32_t i = start;
    while (i < editor.size && editor.buffer[i] != '\n')
        ++i;
    return i;
}

static void ed_cursor_line_col(uint32_t *line_out, uint32_t *col_out)
{
    uint32_t line = 0;
    uint32_t col = 0;
    uint32_t i;
    uint32_t tab = ed_tab_width();

    for (i = 0; i < editor.pos; ++i) {
        uint8_t c = (uint8_t)editor.buffer[i];
        if (c == '\n') {
            ++line;
            col = 0;
        } else if (c == '\t') {
            col += tab - (col % tab);
        } else {
            ++col;
        }
    }
    if (line_out) *line_out = line;
    if (col_out) *col_out = col;
}

static uint32_t ed_pos_at_visual(uint32_t start, uint32_t target_col)
{
    uint32_t i = start;
    uint32_t col = 0;
    uint32_t tab = ed_tab_width();

    while (i < editor.size && editor.buffer[i] != '\n') {
        uint32_t next;
        if (col >= target_col)
            break;
        if (editor.buffer[i] == '\t')
            next = col + tab - (col % tab);
        else
            next = col + 1u;
        ++i;
        col = next;
    }
    return i;
}

static bool ed_insert(char ch)
{
    if (editor.size >= TX_EDIT_MAX_FILE)
        return false;
    if (editor.pos > editor.size)
        editor.pos = editor.size;
    kmemmove(editor.buffer + editor.pos + 1u,
             editor.buffer + editor.pos,
             editor.size - editor.pos);
    editor.buffer[editor.pos] = ch;
    ++editor.pos;
    ++editor.size;
    editor.dirty = true;
    return true;
}

static bool ed_delete_at(uint32_t pos)
{
    if (pos >= editor.size)
        return false;
    kmemmove(editor.buffer + pos, editor.buffer + pos + 1u,
             editor.size - pos - 1u);
    --editor.size;
    if (editor.pos > editor.size)
        editor.pos = editor.size;
    editor.dirty = true;
    return true;
}

static void ed_backspace(void)
{
    if (editor.pos == 0)
        return;
    --editor.pos;
    (void)ed_delete_at(editor.pos);
}

static void ed_put(uint32_t x, uint32_t y, const char *text, uint8_t attr)
{
    uint32_t cols = hal_console_cols();
    while (text && *text && x < cols) {
        hal_console_put_cell(x++, y, (uint8_t)*text++, attr);
    }
}

static void ed_clear_line(uint32_t y, uint8_t attr)
{
    hal_console_fill(0, y, hal_console_cols(), 1, ' ', attr);
}

static uint32_t ed_content_rows(void)
{
    uint32_t rows = hal_console_rows();
    if (rows <= 3)
        return 1;
    return rows - 3u;
}

static uint32_t ed_content_width(void)
{
    uint32_t cols = hal_console_cols();
    return cols > 1 ? cols - 1u : 1u;
}

static uint8_t ed_row_cache[TX_CONSOLE_MAX_ROWS][TX_CONSOLE_MAX_COLS];
static bool ed_row_valid[TX_CONSOLE_MAX_ROWS];
static uint32_t ed_cache_cols;

static void ed_invalidate_cache(void)
{
    uint32_t i;
    for (i = 0; i < TX_CONSOLE_MAX_ROWS; ++i)
        ed_row_valid[i] = false;
    ed_cache_cols = 0;
}

static void ed_draw_text_row(uint32_t screen_row, uint32_t line)
{
    uint32_t cols = hal_console_cols();
    uint32_t width = ed_content_width();
    uint32_t y = 1u + screen_row;
    uint8_t base = HAL_ATTR(7, 0);
    uint8_t cells[TX_CONSOLE_MAX_COLS];
    uint32_t i, dcol, x;
    uint32_t tab = ed_tab_width();

    for (x = 0; x < cols; ++x)
        cells[x] = ' ';

    i = ed_line_start(line);
    dcol = 0;
    while (i < editor.size && editor.buffer[i] != '\n' &&
           dcol < editor.left_col + width) {
        uint8_t c = (uint8_t)editor.buffer[i];
        if (c == '\t') {
            uint32_t next = dcol + tab - (dcol % tab);
            while (dcol < next) {
                if (dcol >= editor.left_col &&
                    dcol - editor.left_col < cols)
                    cells[dcol - editor.left_col] = ' ';
                ++dcol;
            }
        } else {
            if (dcol >= editor.left_col && dcol - editor.left_col < cols)
                cells[dcol - editor.left_col] =
                    c >= 0x20 ? c : (uint8_t)'.';
            ++dcol;
        }
        ++i;
    }

    if (ed_cache_cols != cols) {
        ed_invalidate_cache();
        ed_cache_cols = cols;
    }
    /* Compare the finished row with the previous frame and touch only the
     * cells that differ.  Cursor movement and no-op keys now write nothing. */
    if (!ed_row_valid[screen_row] ||
        kmemcmp(ed_row_cache[screen_row], cells, cols) != 0) {
        for (x = 0; x < cols; ++x)
            hal_console_put_cell(x, y, cells[x], base);
        kmemcpy(ed_row_cache[screen_row], cells, cols);
        ed_row_valid[screen_row] = true;
    }
}

static void ed_draw_text_area(void)
{
    uint32_t rows = ed_content_rows();
    uint32_t screen_row;
    uint32_t line = editor.top_line;

    for (screen_row = 0; screen_row < rows; ++screen_row)
        ed_draw_text_row(screen_row, line + screen_row);
}

static void ed_draw(void)
{
    uint32_t cols = hal_console_cols();
    uint32_t rows = hal_console_rows();
    uint32_t line;
    uint32_t col;
    char title[FS_CWD_MAX + 32];
    char info[96];
    uint8_t bar = HAL_ATTR(15, 1);
    uint8_t label = HAL_ATTR(8, 0);

    ed_cursor_line_col(&line, &col);
    {
        uint32_t height = ed_content_rows();
        uint32_t width = ed_content_width();
        if (line < editor.top_line)
            editor.top_line = line;
        if (line >= editor.top_line + height)
            editor.top_line = line - height + 1u;
        if (col < editor.left_col)
            editor.left_col = col;
        if (col >= editor.left_col + width)
            editor.left_col = col - width + 1u;
    }

    ed_clear_line(0, bar);
    ed_put(2, 0, "TX/OS EDITOR", bar);
    ksnprintf(title, sizeof(title), "%s%s",
              editor.path[0] ? editor.path : "(untitled)",
              editor.dirty ? " *" : "");
    if (kstrlen(title) + 2 < cols)
        ed_put(cols - (uint32_t)kstrlen(title) - 2, 0, title, bar);

    ed_draw_text_area();

    ed_clear_line(rows - 2u, label);
    ksnprintf(info, sizeof(info), "Ln %u, Col %u   %u byte(s)   %s",
              line + 1u, col + 1u, editor.size,
              editor.insert_mode ? "INS" : "OVR");
    ed_put(2, rows - 2u, info, label);

    ed_clear_line(rows - 1u, bar);
    if (editor.status[0])
        ed_put(2, rows - 1u, editor.status, bar);
    else
        ed_put(2, rows - 1u,
               "F2 Save   F4 Save As   Esc/F10 Exit   Arrows/Home/End/PgUp/PgDn",
               bar);

    {
        uint32_t screen_line = line >= editor.top_line
                             ? line - editor.top_line : 0;
        uint32_t screen_col = col >= editor.left_col
                            ? col - editor.left_col : 0;
        if (screen_line >= ed_content_rows())
            screen_line = ed_content_rows() - 1u;
        if (screen_col >= ed_content_width())
            screen_col = ed_content_width() - 1u;
        hal_console_set_cursor(screen_col, 1u + screen_line);
    }
    hal_console_show_cursor(true);
}

static void ed_set_status(const char *text)
{
    kstrncpy(editor.status, text ? text : "", sizeof(editor.status) - 1);
    editor.status[sizeof(editor.status) - 1] = 0;
}

static void ed_normalize_newlines(void)
{
    uint32_t i;
    uint32_t out = 0;
    for (i = 0; i < editor.size; ++i) {
        char c = editor.buffer[i];
        if (c == '\r') {
            if (i + 1u < editor.size && editor.buffer[i + 1u] == '\n')
                ++i;
            editor.buffer[out++] = '\n';
        } else {
            editor.buffer[out++] = c;
        }
    }
    editor.size = out;
}

static int ed_save(void)
{
    fs_file_t file;
    uint32_t done = 0;
    int rc;

    if (!editor.path[0]) {
        ed_set_status("No file name; press F4 to choose one");
        return TX_ERR_INVAL;
    }
    rc = fs_open(editor.path,
                 (uint8_t)(FS_OPEN_WRITE | FS_OPEN_CREATE | FS_OPEN_TRUNCATE),
                 &file);
    if (rc != TX_OK) {
        ksnprintf(editor.status, sizeof(editor.status), "Save failed: %s",
                  tx_strerror(rc));
        return rc;
    }

    while (done < editor.size) {
        int n = fs_write(&file, editor.buffer + done, editor.size - done);
        if (n <= 0) {
            rc = n < 0 ? n : TX_ERR_IO;
            break;
        }
        done += (uint32_t)n;
    }
    {
        int close_rc = fs_close(&file);
        if (rc == TX_OK && close_rc != TX_OK)
            rc = close_rc;
    }
    if (rc != TX_OK) {
        ksnprintf(editor.status, sizeof(editor.status), "Save failed: %s",
                  tx_strerror(rc));
        return rc;
    }
    editor.dirty = false;
    ksnprintf(editor.status, sizeof(editor.status), "Saved %u byte(s)",
              editor.size);
    return TX_OK;
}

static void ed_draw_dialog(uint32_t x, uint32_t y, uint32_t width,
                           uint32_t height)
{
    uint32_t ix;
    uint8_t frame = HAL_ATTR(15, 1);
    uint8_t inner = HAL_ATTR(0, 7);

    hal_console_fill(x, y, width, height, ' ', inner);
    for (ix = 0; ix < width; ++ix) {
        hal_console_put_cell(x + ix, y, CP437_DOUBLE_H, frame);
        hal_console_put_cell(x + ix, y + height - 1u, CP437_DOUBLE_H, frame);
    }
    for (ix = 0; ix < height; ++ix) {
        hal_console_put_cell(x, y + ix, CP437_DOUBLE_V, frame);
        hal_console_put_cell(x + width - 1u, y + ix, CP437_DOUBLE_V, frame);
    }
    hal_console_put_cell(x, y, CP437_DOUBLE_TL, frame);
    hal_console_put_cell(x + width - 1u, y, CP437_DOUBLE_TR, frame);
    hal_console_put_cell(x, y + height - 1u, CP437_DOUBLE_BL, frame);
    hal_console_put_cell(x + width - 1u, y + height - 1u,
                         CP437_DOUBLE_BR, frame);
}

static int ed_save_as_dialog(char *out_path, size_t out_size)
{
    char input[FS_CWD_MAX];
    uint32_t length;
    uint32_t cols = hal_console_cols();
    uint32_t rows = hal_console_rows();
    uint32_t width = cols > 8 ? TX_MIN(cols - 4u, 62u) : cols;
    uint32_t height = 6;
    uint32_t x = (cols > width) ? (cols - width) / 2u : 0;
    uint32_t y = (rows > height) ? (rows - height) / 2u : 0;
    uint32_t field_width = width > 4 ? width - 4u : 1u;
    int result = 0;

    if (editor.path[0])
        kstrncpy(input, editor.path, sizeof(input) - 1);
    else
        kstrncpy(input, "UNTITLED.TXT", sizeof(input) - 1);
    input[sizeof(input) - 1] = 0;
    length = (uint32_t)kstrlen(input);
    hal_console_show_cursor(false);
    ed_invalidate_cache();

    for (;;) {
        uint32_t view = length > field_width ? length - field_width : 0;
        uint32_t ix;

        hal_console_show_cursor(false);
        ed_draw();
        ed_draw_dialog(x, y, width, height);
        ed_put(x + 2, y + 1, "Save file as:", HAL_ATTR(0, 7));
        for (ix = 0; ix < field_width; ++ix) {
            char c = ' ';
            if (view + ix < length)
                c = input[view + ix];
            hal_console_put_cell(x + 2 + ix, y + 2, (uint8_t)c,
                                 HAL_ATTR(15, 1));
        }
        ed_put(x + 2, y + 3, "Enter = save    Esc = cancel",
               HAL_ATTR(8, 7));
        {
            uint32_t cx = x + 2u + (length - view);
            if (cx >= x + 2u + field_width)
                cx = x + 2u + field_width - 1u;
            hal_console_set_cursor(cx, y + 2);
        }
        hal_console_show_cursor(true);

        {
            hal_input_event_t ev;
            if (!hal_input_wait(&ev, HAL_INPUT_WAIT_FOREVER))
                continue;
            if (ev.type != HAL_INPUT_KEY)
                continue;
            if (!ev.pressed)
                continue;
            if (ev.key == HAL_KEY_ESCAPE) {
                ed_set_status("Save cancelled");
                break;
            }
            if (ev.key != HAL_KEY_NONE)
                continue;
            if (ev.ch == '\r') {
                if (length == 0) {
                    ed_set_status("Enter a file name");
                    continue;
                }
                kstrncpy(out_path, input, out_size - 1);
                out_path[out_size - 1] = 0;
                result = 1;
                break;
            }
            if (ev.ch == '\b') {
                if (length > 0)
                    --length;
                input[length] = 0;
                continue;
            }
            if (ev.ch >= 0x20 && length + 1 < sizeof(input)) {
                input[length++] = (char)ev.ch;
                input[length] = 0;
            }
        }
    }
    hal_console_show_cursor(false);
    ed_invalidate_cache();
    return result;
}

static bool ed_save_as(void)
{
    char path[FS_CWD_MAX];
    if (!ed_save_as_dialog(path, sizeof(path)))
        return false;
    kstrncpy(editor.path, path, sizeof(editor.path) - 1);
    editor.path[sizeof(editor.path) - 1] = 0;
    return ed_save() == TX_OK;
}

static void ed_move_vertical(int direction)
{
    uint32_t line;
    uint32_t col;
    uint32_t target;
    uint32_t lines;

    ed_cursor_line_col(&line, &col);
    lines = ed_line_count();
    if (direction < 0) {
        if (line == 0)
            return;
        target = line - 1u;
    } else {
        if (line + 1u >= lines)
            return;
        target = line + 1u;
    }
    editor.pos = ed_pos_at_visual(ed_line_start(target), col);
}

static void ed_home(void)
{
    uint32_t line;
    uint32_t col;
    ed_cursor_line_col(&line, &col);
    TX_UNUSED_VAR(col);
    editor.pos = ed_line_start(line);
}

static void ed_end(void)
{
    uint32_t line;
    uint32_t col;
    ed_cursor_line_col(&line, &col);
    TX_UNUSED_VAR(col);
    editor.pos = ed_line_end(ed_line_start(line));
}

static int ed_load(const char *path)
{
    fs_file_t file;
    int rc;

    editor.size = 0;
    editor.pos = 0;
    editor.top_line = 0;
    editor.left_col = 0;
    editor.dirty = false;
    editor.insert_mode = true;
    editor.status[0] = 0;
    editor.path[0] = 0;

    if (!path || !*path) {
        ed_set_status("New file");
        return TX_OK;
    }
    kstrncpy(editor.path, path, sizeof(editor.path) - 1);
    editor.path[sizeof(editor.path) - 1] = 0;

    rc = fs_open(path, FS_OPEN_READ, &file);
    if (rc == TX_ERR_NOENT) {
        ed_set_status("New file");
        return TX_OK;
    }
    if (rc != TX_OK)
        return rc;

    for (;;) {
        int n;
        if (editor.size >= TX_EDIT_MAX_FILE) {
            char extra;
            n = fs_read(&file, &extra, 1u);
            if (n < 0) {
                fs_close(&file);
                return n;
            }
            if (n > 0) {
                fs_close(&file);
                return TX_ERR_NOMEM;
            }
            break;
        }
        n = fs_read(&file, editor.buffer + editor.size,
                    TX_EDIT_MAX_FILE - editor.size);
        if (n < 0) {
            fs_close(&file);
            return n;
        }
        if (n == 0)
            break;
        editor.size += (uint32_t)n;
    }
    fs_close(&file);
    ed_normalize_newlines();
    ksnprintf(editor.status, sizeof(editor.status), "%u byte(s) loaded",
              editor.size);
    return TX_OK;
}

static bool ed_confirm_exit(void)
{
    uint32_t rows = hal_console_rows();

    for (;;) {
        hal_input_event_t ev;
        uint8_t attr = HAL_ATTR(0, 14);

        hal_console_show_cursor(false);
        ed_draw();
        ed_clear_line(rows - 1u, attr);
        ed_put(2, rows - 1u, "Save changes before exit?  Y = save  N = discard  Esc = cancel", attr);
        hal_console_show_cursor(true);

        if (!hal_input_wait(&ev, HAL_INPUT_WAIT_FOREVER))
            continue;
        if (ev.type != HAL_INPUT_KEY)
            continue;
        if (!ev.pressed)
            continue;
        if (ev.key == HAL_KEY_ESCAPE)
            return false;
        if (ev.key != HAL_KEY_NONE)
            continue;
        if (ev.ch == 0x03)
            return false;
        if (ev.ch == 'n' || ev.ch == 'N')
            return true;
        if (ev.ch == 'y' || ev.ch == 'Y') {
            if (!editor.path[0]) {
                if (!ed_save_as())
                    continue;
                return true;
            }
            if (ed_save() == TX_OK)
                return true;
        }
    }
}

static void ed_handle_key(const hal_input_event_t *ev)
{
    if (ev->key != HAL_KEY_NONE) {
        switch (ev->key) {
        case HAL_KEY_LEFT:
            if (editor.pos > 0)
                --editor.pos;
            return;
        case HAL_KEY_RIGHT:
            if (editor.pos < editor.size)
                ++editor.pos;
            return;
        case HAL_KEY_UP:
            ed_move_vertical(-1);
            return;
        case HAL_KEY_DOWN:
            ed_move_vertical(1);
            return;
        case HAL_KEY_HOME:
            ed_home();
            return;
        case HAL_KEY_END:
            ed_end();
            return;
        case HAL_KEY_PAGEUP: {
            uint32_t rows = ed_content_rows();
            uint32_t i;
            for (i = 0; i < rows; ++i)
                ed_move_vertical(-1);
            return;
        }
        case HAL_KEY_PAGEDOWN: {
            uint32_t rows = ed_content_rows();
            uint32_t i;
            for (i = 0; i < rows; ++i)
                ed_move_vertical(1);
            return;
        }
        case HAL_KEY_DELETE:
            if (ed_delete_at(editor.pos))
                ed_set_status("");
            return;
        case HAL_KEY_INSERT:
            editor.insert_mode = !editor.insert_mode;
            return;
        default:
            return;
        }
    }

    if (ev->ch == '\r') {
        if (!ed_insert('\n'))
            ed_set_status("Buffer full");
        return;
    }
    if (ev->ch == '\b') {
        ed_backspace();
        return;
    }
    if (ev->ch == '\t') {
        if (!ed_insert('\t'))
            ed_set_status("Buffer full");
        return;
    }
    if (ev->ch == 0x13) {                 /* Ctrl+S */
        if (editor.path[0])
            (void)ed_save();
        else
            (void)ed_save_as();
        return;
    }
    if (ev->ch >= 0x20) {
        if (!ed_insert((char)ev->ch))
            ed_set_status("Buffer full");
        else
            ed_set_status("");
    }
}

int editor_run(const char *path)
{
    uint8_t saved_attr;
    int rc;

    if (!hal_console_is_text()) {
        kprintf("EDIT requires a text-mode display.\r\n");
        return TX_ERR_UNSUPPORTED;
    }

    saved_attr = hal_console_get_attr();
    rc = ed_load(path);
    if (rc != TX_OK) {
        hal_console_set_attr(saved_attr);
        return rc;
    }
    ed_invalidate_cache();

    for (;;) {
        hal_input_event_t ev;

        hal_console_show_cursor(false);
        ed_draw();

        if (!hal_input_wait(&ev, HAL_INPUT_WAIT_FOREVER))
            continue;
        if (ev.type != HAL_INPUT_KEY)
            continue;
        if (!ev.pressed)
            continue;

        if (ev.key == HAL_KEY_ESCAPE || ev.key == HAL_KEY_F10) {
            if (!editor.dirty || ed_confirm_exit())
                break;
            continue;
        }
        if (ev.key == HAL_KEY_F2) {
            if (editor.path[0])
                (void)ed_save();
            else
                (void)ed_save_as();
            continue;
        }
        if (ev.key == HAL_KEY_F4) {
            (void)ed_save_as();
            continue;
        }
        ed_handle_key(&ev);
    }

    hal_console_show_cursor(false);
    hal_console_clear();
    hal_console_set_attr(saved_attr);
    return TX_OK;
}
