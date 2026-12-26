/*
 * TX/OS - kernel/apps/calc.c
 * Full-screen integer fixed-point calculator.
 *
 * Values are held as signed 32-bit fixed point with two decimal places.
 * Multiplication and division use a small software 64/32 divider so the
 * kernel never needs libgcc's 64-bit division helpers, and the calculator
 * does not depend on an x87 FPU being present.
 *
 * Supported input: decimal numbers, + - * /, parentheses, unary signs and a
 * postfix percent operator (X% = X/100).  Memory keys are F1 (M+), F2 (M-),
 * F3 (MR) and F4 (MC).
 */
#include "kernel/apps/calc.h"
#include "hal/console/console.h"
#include "hal/input/input.h"
#include "config.h"
#include "error.h"
#include "cp437.h"
#include "kstring.h"
#include "kprintf.h"

#define CALC_EXPR_MAX 96u
#define CALC_SCALE    100

typedef struct calc_parser {
    const char *cursor;
    int error;
} calc_parser_t;

enum {
    CALC_ERR_NONE = 0,
    CALC_ERR_EMPTY,
    CALC_ERR_SYNTAX,
    CALC_ERR_DIVZERO,
    CALC_ERR_OVERFLOW
};

static int32_t calc_memory;
static bool calc_memory_set;

static bool add_checked(int32_t a, int32_t b, int32_t *out)
{
    int64_t result = (int64_t)a + (int64_t)b;
    if (result > 2147483647LL || result < -2147483647LL - 1LL)
        return false;
    *out = (int32_t)result;
    return true;
}

static bool sub_checked(int32_t a, int32_t b, int32_t *out)
{
    int64_t result = (int64_t)a - (int64_t)b;
    if (result > 2147483647LL || result < -2147483647LL - 1LL)
        return false;
    *out = (int32_t)result;
    return true;
}

static bool udiv64_by_32(uint64_t numerator, uint32_t divisor,
                         uint64_t *quotient, uint32_t *remainder)
{
    uint64_t q = 0;
    uint64_t r = 0;
    int i;

    if (divisor == 0)
        return false;
    for (i = 0; i < 64; ++i) {
        r = (r << 1) | (numerator >> 63);
        numerator <<= 1;
        q <<= 1;
        if (r >= (uint64_t)divisor) {
            r -= (uint64_t)divisor;
            q |= 1u;
        }
    }
    if (quotient)
        *quotient = q;
    if (remainder)
        *remainder = (uint32_t)r;
    return true;
}

static int64_t div_i64_by_i32(int64_t numerator, int32_t divisor,
                              bool *ok_out)
{
    bool negative;
    uint64_t magnitude;
    uint32_t magnitude_divisor;
    uint64_t quotient;
    bool ok;

    if (divisor == 0) {
        if (ok_out) *ok_out = false;
        return 0;
    }
    negative = ((numerator < 0) != (divisor < 0));
    magnitude = numerator < 0
        ? (uint64_t)(-(numerator + 1)) + 1u
        : (uint64_t)numerator;
    magnitude_divisor = divisor < 0
        ? (uint32_t)(-(divisor + 1)) + 1u
        : (uint32_t)divisor;
    ok = udiv64_by_32(magnitude, magnitude_divisor, &quotient, NULL);
    if (!ok) {
        if (ok_out) *ok_out = false;
        return 0;
    }
    if (negative) {
        if (quotient > 0x7FFFFFFFFFFFFFFFULL) {
            if (ok_out) *ok_out = false;
            return 0;
        }
        if (ok_out) *ok_out = true;
        return -(int64_t)quotient;
    }
    if (quotient > 0x7FFFFFFFFFFFFFFFULL) {
        if (ok_out) *ok_out = false;
        return 0;
    }
    if (ok_out) *ok_out = true;
    return (int64_t)quotient;
}

static bool mul_scaled(int32_t a, int32_t b, int32_t *out)
{
    int64_t product = (int64_t)a * (int64_t)b;
    bool ok = false;
    int64_t result = div_i64_by_i32(product, CALC_SCALE, &ok);
    if (!ok || result > 2147483647LL || result < -2147483647LL - 1LL)
        return false;
    *out = (int32_t)result;
    return true;
}

static bool div_scaled(int32_t a, int32_t b, int32_t *out)
{
    int64_t numerator;
    bool ok = false;
    int64_t result;

    if (b == 0)
        return false;
    numerator = (int64_t)a * (int64_t)CALC_SCALE;
    result = div_i64_by_i32(numerator, b, &ok);
    if (!ok || result > 2147483647LL || result < -2147483647LL - 1LL)
        return false;
    *out = (int32_t)result;
    return true;
}

static void calc_skip_space(calc_parser_t *p)
{
    while (*p->cursor == ' ' || *p->cursor == '\t')
        ++p->cursor;
}

static bool parse_number(calc_parser_t *p, int32_t *out)
{
    int64_t value = 0;
    int fraction_digits = 0;
    bool any = false;

    calc_skip_space(p);
    while (*p->cursor >= '0' && *p->cursor <= '9') {
        if (value > 214748364LL) {
            p->error = CALC_ERR_OVERFLOW;
            return false;
        }
        value = value * 10 + (*p->cursor - '0');
        any = true;
        ++p->cursor;
    }
    if (*p->cursor == '.') {
        ++p->cursor;
        while (*p->cursor >= '0' && *p->cursor <= '9') {
            if (fraction_digits < 2) {
                value = value * 10 + (*p->cursor - '0');
                ++fraction_digits;
            }
            any = true;
            ++p->cursor;
        }
    }
    if (!any) {
        p->error = CALC_ERR_SYNTAX;
        return false;
    }
    while (fraction_digits < 2) {
        value *= 10;
        ++fraction_digits;
    }
    if (value > 2147483647LL) {
        p->error = CALC_ERR_OVERFLOW;
        return false;
    }
    *out = (int32_t)value;
    return true;
}

static int32_t parse_expression(calc_parser_t *p);

static int32_t parse_factor(calc_parser_t *p)
{
    bool negative = false;

    calc_skip_space(p);
    while (*p->cursor == '+' || *p->cursor == '-') {
        if (*p->cursor == '-')
            negative = !negative;
        ++p->cursor;
        calc_skip_space(p);
    }

    if (*p->cursor == '(') {
        int32_t value;
        ++p->cursor;
        value = parse_expression(p);
        calc_skip_space(p);
        if (*p->cursor != ')') {
            if (!p->error)
                p->error = CALC_ERR_SYNTAX;
            return 0;
        }
        ++p->cursor;
        if (negative) {
            if (value == (-2147483647 - 1)) {
                p->error = CALC_ERR_OVERFLOW;
                return 0;
            }
            value = -value;
        }
        return value;
    } else {
        int32_t value;
        if (!parse_number(p, &value))
            return 0;
        return negative ? -value : value;
    }
}

static int32_t parse_term(calc_parser_t *p)
{
    int32_t left = parse_factor(p);
    if (p->error)
        return 0;

    for (;;) {
        char op;
        int32_t right;
        int32_t result;

        calc_skip_space(p);
        op = *p->cursor;
        if (op != '*' && op != '/')
            break;
        ++p->cursor;
        right = parse_factor(p);
        if (p->error)
            return 0;
        if (op == '*') {
            if (!mul_scaled(left, right, &result)) {
                p->error = CALC_ERR_OVERFLOW;
                return 0;
            }
        } else {
            if (right == 0) {
                p->error = CALC_ERR_DIVZERO;
                return 0;
            }
            if (!div_scaled(left, right, &result)) {
                p->error = CALC_ERR_OVERFLOW;
                return 0;
            }
        }
        left = result;
    }

    /* Percent is postfix and applies to the whole term. */
    for (;;) {
        calc_skip_space(p);
        if (*p->cursor != '%')
            break;
        ++p->cursor;
        left = (int32_t)(left / CALC_SCALE);
    }
    return left;
}

static int32_t parse_expression(calc_parser_t *p)
{
    int32_t left = parse_term(p);
    if (p->error)
        return 0;

    for (;;) {
        char op;
        int32_t right;
        int32_t result;

        calc_skip_space(p);
        op = *p->cursor;
        if (op != '+' && op != '-')
            break;
        ++p->cursor;
        right = parse_term(p);
        if (p->error)
            return 0;
        if (op == '+') {
            if (!add_checked(left, right, &result)) {
                p->error = CALC_ERR_OVERFLOW;
                return 0;
            }
        } else {
            if (!sub_checked(left, right, &result)) {
                p->error = CALC_ERR_OVERFLOW;
                return 0;
            }
        }
        left = result;
    }
    return left;
}

static bool calc_evaluate(const char *text, int32_t *out, int *error)
{
    calc_parser_t p;
    int32_t value;

    p.cursor = text ? text : "";
    p.error = CALC_ERR_NONE;
    calc_skip_space(&p);
    if (*p.cursor == 0) {
        if (error) *error = CALC_ERR_EMPTY;
        return false;
    }
    value = parse_expression(&p);
    calc_skip_space(&p);
    if (!p.error && *p.cursor != 0)
        p.error = CALC_ERR_SYNTAX;
    if (p.error) {
        if (error) *error = p.error;
        return false;
    }
    if (out)
        *out = value;
    if (error) *error = CALC_ERR_NONE;
    return true;
}

static const char *calc_error_text(int error)
{
    switch (error) {
    case CALC_ERR_EMPTY:    return "Enter an expression";
    case CALC_ERR_SYNTAX:   return "Syntax error";
    case CALC_ERR_DIVZERO:  return "Division by zero";
    case CALC_ERR_OVERFLOW: return "Number out of range";
    default:                return "";
    }
}

static void format_fixed(int32_t value, char *out, size_t size)
{
    bool negative = value < 0;
    uint32_t magnitude = negative
        ? (uint32_t)(-(value + 1)) + 1u
        : (uint32_t)value;
    uint32_t whole = magnitude / CALC_SCALE;
    uint32_t fraction = magnitude % CALC_SCALE;

    ksnprintf(out, size, "%s%u.%02u", negative ? "-" : "",
              whole, fraction);
}

static void calc_text(uint32_t x, uint32_t y, const char *text, uint8_t attr)
{
    while (*text && x < hal_console_cols()) {
        hal_console_put_cell(x++, y, (uint8_t)*text++, attr);
    }
}

static void calc_draw_field(uint32_t y, const char *text, uint8_t attr)
{
    uint32_t cols = hal_console_cols();
    uint32_t width = cols > 4 ? cols - 4 : 0;
    uint32_t length = (uint32_t)kstrlen(text ? text : "");
    uint32_t i;

    for (i = 0; i < width; ++i) {
        uint8_t ch = i < length ? (uint8_t)text[i] : (uint8_t)' ';
        hal_console_put_cell(2u + i, y, ch, attr);
    }
}

static void calc_draw_bar(void)
{
    static const char heading[] = "TX/OS CALCULATOR";
    uint32_t cols = hal_console_cols();
    char memory[40];
    char title[64];
    uint32_t title_len;
    uint32_t title_start = cols;
    uint32_t x;

    if (calc_memory_set)
        format_fixed(calc_memory, memory, sizeof(memory));
    else
        kstrcpy(memory, "0.00");
    ksnprintf(title, sizeof(title), "Memory %s", memory);
    title_len = (uint32_t)kstrlen(title);
    if (title_len + 2 < cols)
        title_start = cols - title_len - 2;

    for (x = 0; x < cols; ++x) {
        uint8_t ch = ' ';
        if (x >= 2u && x < 2u + sizeof(heading) - 1u)
            ch = (uint8_t)heading[x - 2u];
        if (x >= title_start && x < title_start + title_len)
            ch = (uint8_t)title[x - title_start];
        hal_console_put_cell(x, 0, ch, HAL_ATTR(15, 1));
    }
}

static void calc_draw_status(const char *status)
{
    uint32_t cols = hal_console_cols();
    uint32_t rows = hal_console_rows();
    uint32_t length = (uint32_t)kstrlen(status ? status : "");
    uint32_t x;

    if (rows == 0)
        return;
    for (x = 0; x < cols; ++x) {
        uint8_t ch = ' ';
        if (x >= 2u && x - 2u < length)
            ch = (uint8_t)status[x - 2u];
        hal_console_put_cell(x, rows - 1u, ch, HAL_ATTR(15, 1));
    }
}

static void calc_draw_frame(void)
{
    uint32_t cols = hal_console_cols();
    uint32_t rows = hal_console_rows();
    uint8_t label = HAL_ATTR(8, 0);

    hal_console_fill(0, 0, cols, rows, ' ', HAL_ATTR(7, 0));
    calc_text(2, 2, "Expression", label);
    calc_text(2, 5, "Result", label);
    calc_text(2, 8,  "0-9 . + - * / ( ) %   Enter evaluates", label);
    calc_text(2, 9,  "Backspace deletes     Delete clears", label);
    calc_text(2, 10, "F1 M+   F2 M-   F3 MR   F4 MC", label);
}

static void calc_draw(const char *expression, const char *result,
                      const char *status)
{
    uint32_t cols = hal_console_cols();
    uint8_t base = HAL_ATTR(7, 0);

    /* Only the dynamic rows are repainted.  Static labels and help text
     * stay on screen, and the console drops unchanged cells, so typing is
     * nearly write-free instead of a full-screen clear and redraw. */
    calc_draw_bar();
    calc_draw_field(3, expression, HAL_ATTR(14, 0));
    calc_draw_field(6, result, HAL_ATTR(10, 0));
    calc_draw_status(status);
    hal_console_set_attr(base);
    {
        uint32_t cursor_x = 2 + (uint32_t)kstrlen(expression);
        if (cursor_x >= cols)
            cursor_x = cols - 1;
        hal_console_set_cursor(cursor_x, 3);
    }
    hal_console_show_cursor(true);
}

static bool calc_append(char *expression, size_t capacity, char ch)
{
    size_t length = kstrlen(expression);
    if (length + 1 >= capacity)
        return false;
    expression[length] = ch;
    expression[length + 1] = 0;
    return true;
}

static void calc_memory_add(int32_t value)
{
    int32_t result;
    if (!calc_memory_set) {
        calc_memory = value;
        calc_memory_set = true;
        return;
    }
    if (add_checked(calc_memory, value, &result))
        calc_memory = result;
}

int calc_run(void)
{
    char expression[CALC_EXPR_MAX];
    char result[40];
    char status[64];
    uint8_t saved_attr;

    if (!hal_console_is_text()) {
        kprintf("CALC requires a text-mode display.\r\n");
        return TX_ERR_UNSUPPORTED;
    }

    saved_attr = hal_console_get_attr();
    expression[0] = 0;
    kstrcpy(result, "0.00");
    kstrcpy(status, "Esc/F10 exits");
    calc_memory = 0;
    calc_memory_set = false;

    calc_draw_frame();
    for (;;) {
        hal_input_event_t ev;
        hal_console_show_cursor(false);
        calc_draw(expression, result, status);
        hal_console_show_cursor(true);

        if (!hal_input_wait(&ev, HAL_INPUT_WAIT_FOREVER))
            continue;
        if (ev.type != HAL_INPUT_KEY)
            continue;
        if (!ev.pressed)
            continue;

        if (ev.key == HAL_KEY_ESCAPE || ev.key == HAL_KEY_F10)
            break;

        if (ev.key == HAL_KEY_F1 || ev.key == HAL_KEY_F2 ||
            ev.key == HAL_KEY_F3 || ev.key == HAL_KEY_F4) {
            int32_t current = 0;
            int err = 0;
            bool have = calc_evaluate(expression, &current, &err);
            if (!have) {
                kstrcpy(status, calc_error_text(err));
                continue;
            }
            if (ev.key == HAL_KEY_F1) {
                calc_memory_add(current);
                kstrcpy(status, "Added to memory");
            } else if (ev.key == HAL_KEY_F2) {
                int32_t negated;
                if (current != (-2147483647 - 1) &&
                    sub_checked(0, current, &negated)) {
                    calc_memory_add(negated);
                    kstrcpy(status, "Subtracted from memory");
                } else {
                    kstrcpy(status, "Number out of range");
                }
            } else if (ev.key == HAL_KEY_F3) {
                if (calc_memory_set) {
                    format_fixed(calc_memory, expression,
                                 sizeof(expression));
                    format_fixed(calc_memory, result, sizeof(result));
                    kstrcpy(status, "Recalled memory");
                } else {
                    kstrcpy(status, "Memory is empty");
                }
            } else {
                calc_memory = 0;
                calc_memory_set = false;
                kstrcpy(status, "Memory cleared");
            }
            continue;
        }

        if (ev.key == HAL_KEY_DELETE) {
            expression[0] = 0;
            kstrcpy(result, "0.00");
            kstrcpy(status, "Cleared");
            continue;
        }
        if (ev.key != HAL_KEY_NONE)
            continue;

        if (ev.ch == '\b') {
            size_t length = kstrlen(expression);
            if (length > 0) {
                expression[length - 1] = 0;
                kstrcpy(status, "Editing");
            }
            continue;
        }
        if (ev.ch == '\r') {
            int32_t value;
            int err = 0;
            if (calc_evaluate(expression, &value, &err)) {
                format_fixed(value, result, sizeof(result));
                kstrcpy(status, "Esc/F10 exits");
            } else {
                kstrcpy(result, "Error");
                kstrcpy(status, calc_error_text(err));
            }
            continue;
        }
        if (ev.ch == 0x03)
            break;
        if ((ev.ch >= '0' && ev.ch <= '9') || ev.ch == '.' ||
            ev.ch == '+' || ev.ch == '-' || ev.ch == '*' || ev.ch == '/' ||
            ev.ch == '(' || ev.ch == ')' || ev.ch == '%') {
            if (calc_append(expression, sizeof(expression), (char)ev.ch))
                kstrcpy(status, "Editing");
            else
                kstrcpy(status, "Expression buffer full");
            continue;
        }
    }

    (void)saved_attr;
    hal_console_clear();
    hal_console_set_attr(saved_attr);
    return TX_OK;
}
