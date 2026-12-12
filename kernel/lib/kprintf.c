/*
 * TX/OS - kernel/lib/kprintf.c
 * Minimal kernel formatter and console/serial fan-out.
 */
#include "kprintf.h"
#include "hal/console/console.h"
#include "hal/serial/serial.h"
#include "config.h"
#include "kstring.h"

typedef struct format_out {
    char *buffer;
    size_t capacity;
    size_t length;
} format_out_t;

static void out_char(format_out_t *out, char c)
{
    if (out->capacity > 0 && out->length + 1 < out->capacity)
        out->buffer[out->length] = c;
    ++out->length;
}

static void out_repeat(format_out_t *out, char c, int count)
{
    while (count-- > 0)
        out_char(out, c);
}

static int utoa_local(uint32_t value, char *buf, uint32_t base,
                      bool uppercase)
{
    static const char lower_digits[] = "0123456789abcdef";
    static const char upper_digits[] = "0123456789ABCDEF";
    const char *digits = uppercase ? upper_digits : lower_digits;
    char reverse[33];
    int count = 0;
    int i;

    if (value == 0) {
        buf[0] = '0';
        return 1;
    }
    while (value) {
        reverse[count++] = digits[value % base];
        value /= base;
    }
    for (i = 0; i < count; ++i)
        buf[i] = reverse[count - 1 - i];
    return count;
}

static void emit_number(format_out_t *out, uint32_t value, uint32_t base,
                        bool uppercase, bool negative, int width,
                        bool zero_pad)
{
    char digits[36];
    int n = utoa_local(value, digits, base, uppercase);
    int length = n + (negative ? 1 : 0);
    int padding = (width > length) ? width - length : 0;
    int i;

    if (!zero_pad)
        out_repeat(out, ' ', padding);
    if (negative)
        out_char(out, '-');
    if (zero_pad)
        out_repeat(out, '0', padding);
    for (i = 0; i < n; ++i)
        out_char(out, digits[i]);
}

static void emit_string(format_out_t *out, const char *text, int width)
{
    int length;
    if (!text)
        text = "(null)";
    length = (int)kstrlen(text);
    if (width > length)
        out_repeat(out, ' ', width - length);
    while (*text)
        out_char(out, *text++);
}

int kvsnprintf(char *buffer, size_t size, const char *format, va_list args)
{
    format_out_t out;
    const char *p = format;

    out.buffer = buffer;
    out.capacity = size;
    out.length = 0;
    if (!format)
        goto finish;

    while (*p) {
        int width = 0;
        bool zero_pad = false;

        if (*p != '%') {
            out_char(&out, *p++);
            continue;
        }

        ++p;
        if (*p == '%') {
            out_char(&out, '%');
            ++p;
            continue;
        }
        if (*p == 0)
            break;

        if (*p == '0') {
            zero_pad = true;
            ++p;
        }
        while (*p >= '0' && *p <= '9') {
            width = width * 10 + (*p - '0');
            if (width > 256)
                width = 256;
            ++p;
        }
        while (*p == 'l')
            ++p;

        switch (*p) {
        case 's':
            emit_string(&out, va_arg(args, const char *), width);
            ++p;
            break;
        case 'c':
            if (width > 1)
                out_repeat(&out, ' ', width - 1);
            out_char(&out, (char)va_arg(args, int));
            ++p;
            break;
        case 'd':
        case 'i': {
            int32_t signed_value = va_arg(args, int32_t);
            uint32_t magnitude;
            bool negative = signed_value < 0;
            if (negative)
                magnitude = (uint32_t)(-(signed_value + 1)) + 1u;
            else
                magnitude = (uint32_t)signed_value;
            emit_number(&out, magnitude, 10, false, negative,
                        width, zero_pad);
            ++p;
            break;
        }
        case 'u':
            emit_number(&out, va_arg(args, uint32_t), 10, false, false,
                        width, zero_pad);
            ++p;
            break;
        case 'x':
            emit_number(&out, va_arg(args, uint32_t), 16, false, false,
                        width, zero_pad);
            ++p;
            break;
        case 'X':
            emit_number(&out, va_arg(args, uint32_t), 16, true, false,
                        width, zero_pad);
            ++p;
            break;
        case 'p': {
            uint32_t value = va_arg(args, uint32_t);
            out_char(&out, '0');
            out_char(&out, 'x');
            emit_number(&out, value, 16, false, false, 8, true);
            ++p;
            break;
        }
        case 0:
            goto finish;
        default:
            out_char(&out, '%');
            out_char(&out, *p);
            ++p;
            break;
        }
    }

finish:
    if (out.capacity > 0) {
        size_t term = out.length;
        if (term >= out.capacity)
            term = out.capacity - 1;
        out.buffer[term] = 0;
    }
    return (int)out.length;
}

int ksnprintf(char *buffer, size_t size, const char *format, ...)
{
    va_list args;
    int result;
    va_start(args, format);
    result = kvsnprintf(buffer, size, format, args);
    va_end(args);
    return result;
}

static void console_and_debug(const char *text)
{
    bool console_ready = hal_console_ready();
    bool console_is_serial = false;

    if (console_ready) {
        console_is_serial = (kstrcmp(hal_console_backend_name(), "COM1") == 0);
        hal_console_write(text);
    }
    if (hal_serial_ready(0) && !console_is_serial)
        hal_serial_write(0, text);
}

void kputc(char c)
{
    char s[2];
    s[0] = c;
    s[1] = 0;
    console_and_debug(s);
}

void kputs(const char *text)
{
    if (!text)
        text = "(null)";
    console_and_debug(text);
}

int kprintf(const char *format, ...)
{
    char buffer[1024];
    va_list args;
    int result;

    va_start(args, format);
    result = kvsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    console_and_debug(buffer);
    return result;
}

int klog(const char *tag, const char *format, ...)
{
    char body[896];
    char line[1024];
    va_list args;
    int n;

    va_start(args, format);
    n = kvsnprintf(body, sizeof(body), format, args);
    va_end(args);
    if (tag && *tag)
        ksnprintf(line, sizeof(line), "[%s] %s\r\n", tag, body);
    else
        ksnprintf(line, sizeof(line), "%s\r\n", body);
    kputs(line);
    return n;
}

TX_NORETURN void kpanic(const char *format, ...)
{
    char buffer[896];
    va_list args;

    __asm__ __volatile__("cli");
    if (hal_console_ready()) {
        hal_console_set_attr(HAL_ATTR(15, 4));
        hal_console_write("\r\n*** TX/OS PANIC ***\r\n");
    }
    va_start(args, format);
    kvsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    console_and_debug(buffer);
    console_and_debug("\r\nSystem halted. It is now safe to turn off your computer.\r\n");
    for (;;)
        __asm__ __volatile__("cli; hlt");
}
