/*
 * MatrixOS Calculator
 *
 * The first app that runs on its own (not built into the OS). It uses
 * exact fixed-point maths: every number is stored as an integer count
 * of millionths, so 0.1 + 0.2 really is 0.3.
 *
 * Mouse: click the buttons.   Keyboard: 0-9 . + - * / x % Enter =
 * Backspace, Escape or C to clear.
 */
#include "matrix.h"

APP("Calculator", APP_ICON_CALCULATOR);

#define WIDTH   320
#define HEIGHT  486
#define SCALE   1000000LL                    /* six decimal places */
#define MAX_ABS (999999999999LL * SCALE)     /* 12 digits before the point */
#define MAX_DIGITS 12

typedef long long fixed;

/* ---------- buttons ---------- */

enum { K_DIGIT, K_POINT, K_OP, K_EQUALS, K_CLEAR, K_BACK, K_PERCENT, K_SIGN };

struct key
{
    const char *label;
    int kind;
    char value;         /* digit or operator character */
};

static const struct key keys[5][4] = {
    { { "C", K_CLEAR, 0 }, { CHAR_BACKSPACE, K_BACK, 0 }, { "%", K_PERCENT, 0 }, { CHAR_DIVIDE, K_OP, '/' } },
    { { "7", K_DIGIT, '7' }, { "8", K_DIGIT, '8' }, { "9", K_DIGIT, '9' }, { CHAR_TIMES, K_OP, '*' } },
    { { "4", K_DIGIT, '4' }, { "5", K_DIGIT, '5' }, { "6", K_DIGIT, '6' }, { CHAR_MINUS, K_OP, '-' } },
    { { "1", K_DIGIT, '1' }, { "2", K_DIGIT, '2' }, { "3", K_DIGIT, '3' }, { "+", K_OP, '+' } },
    { { "+/" CHAR_MINUS, K_SIGN, 0 }, { "0", K_DIGIT, '0' }, { ".", K_POINT, 0 }, { "=", K_EQUALS, 0 } },
};

#define PAD      16
#define GAP      10
#define KEY_W    ((WIDTH - 2 * PAD - 3 * GAP) / 4)
#define KEY_H    56
#define KEYS_TOP 150

/* ---------- state ---------- */

static char entry[32] = "0";     /* what's being typed, e.g. "-12.5"  */
static fixed accumulator = 0;    /* left side of the pending operation */
static char pending = 0;         /* '+', '-', '*', '/' or 0            */
static char last_op = 0;         /* for pressing = again               */
static fixed last_operand = 0;
static int start_new = 1;        /* next digit starts a new number     */
static int error = 0;
static char expression[64] = ""; /* small line above the result        */

static struct app_theme theme;
static int hover_row = -1, hover_col = -1;
static int pressed_row = -1, pressed_col = -1;


/* ---------- numbers <-> text ---------- */

static fixed parse(const char *s)
{
    int negative = 0;
    fixed whole = 0, frac = 0;
    int frac_scale = (int)SCALE;      /* int: no 64-bit division needed */

    if (*s == '-')
    {
        negative = 1;
        s++;
    }

    while (*s >= '0' && *s <= '9')
        whole = whole * 10 + (*s++ - '0');

    if (*s == '.')
    {
        s++;
        while (*s >= '0' && *s <= '9' && frac_scale > 1)
        {
            frac_scale /= 10;
            frac += (*s++ - '0') * frac_scale;
        }
    }

    fixed v = whole * SCALE + frac;
    return negative ? -v : v;
}

/* Text for a number, with commas: -1,234.5 */
static void format(fixed v, char *out)
{
    char digits[32];
    int n = 0, pos = 0;
    int negative = v < 0;
    u64 a = negative ? (u64)(-v) : (u64)v;
    u64 whole = 0, frac = 0;

    /* Split whole and fraction with repeated subtraction-free maths. */
    int overflow = 0;
    whole = mul_div_u64(a, 1, SCALE, &overflow);
    if (whole * SCALE > a)          /* mul_div rounds; we want floor */
        whole--;
    frac = a - whole * SCALE;

    if (negative && (whole || frac))
        out[pos++] = '-';

    do
    {
        u64 q = mul_div_u64(whole, 1, 10, &overflow);
        if (q * 10 > whole)
            q--;
        digits[n++] = (char)('0' + (int)(whole - q * 10));
        whole = q;
    } while (whole && n < 20);

    for (int i = n - 1; i >= 0; i--)
    {
        out[pos++] = digits[i];
        if (i && i % 3 == 0)
            out[pos++] = ',';
    }

    if (frac)
    {
        char f[7];
        u32 fr = (u32)frac;

        for (int i = 5; i >= 0; i--)
        {
            f[i] = (char)('0' + fr % 10);
            fr /= 10;
        }

        int len = 6;
        while (len > 0 && f[len - 1] == '0')
            len--;

        out[pos++] = '.';
        for (int i = 0; i < len; i++)
            out[pos++] = f[i];
    }

    out[pos] = 0;
}

/* The entry as typed, but with commas in the whole part. */
static void format_entry(char *out)
{
    const char *s = entry;
    int pos = 0;

    if (*s == '-')
        out[pos++] = *s++;

    int whole_len = 0;
    while (s[whole_len] >= '0' && s[whole_len] <= '9')
        whole_len++;

    for (int i = 0; i < whole_len; i++)
    {
        out[pos++] = s[i];
        int left = whole_len - i - 1;
        if (left && left % 3 == 0)
            out[pos++] = ',';
    }

    str_copy(out + pos, s + whole_len, 24);
}


/* ---------- maths ---------- */

static int compute(fixed a, char op, fixed b, fixed *result)
{
    int overflow = 0;
    int negative = (a < 0) != (b < 0);
    u64 ua = a < 0 ? (u64)(-a) : (u64)a;
    u64 ub = b < 0 ? (u64)(-b) : (u64)b;
    u64 r;

    switch (op)
    {
    case '+': *result = a + b; break;
    case '-': *result = a - b; break;

    case '*':
        r = mul_div_u64(ua, ub, SCALE, &overflow);
        if (overflow || r > (u64)MAX_ABS)
            return 0;
        *result = negative ? -(fixed)r : (fixed)r;
        break;

    case '/':
        if (ub == 0)
            return 0;
        r = mul_div_u64(ua, SCALE, ub, &overflow);
        if (overflow || r > (u64)MAX_ABS)
            return 0;
        *result = negative ? -(fixed)r : (fixed)r;
        break;

    default:
        *result = b;
    }

    return *result <= MAX_ABS && *result >= -MAX_ABS;
}

static const char *op_symbol(char op)
{
    switch (op)
    {
    case '+': return "+";
    case '-': return CHAR_MINUS;
    case '*': return CHAR_TIMES;
    case '/': return CHAR_DIVIDE;
    }
    return "";
}

static void set_error(void)
{
    error = 1;
    pending = 0;
    last_op = 0;
    start_new = 1;
    str_copy(entry, "0", sizeof(entry));
    expression[0] = 0;
}

static void show_result(fixed v)
{
    char text_value[40];

    format(v, text_value);

    /* Keep the entry in plain form (no commas) so it can be reused. */
    int n = 0;
    for (int i = 0; text_value[i]; i++)
        if (text_value[i] != ',')
            entry[n++] = text_value[i];
    entry[n] = 0;
}

static void press(int kind, char value)
{
    if (error && kind != K_CLEAR)
    {
        error = 0;
        if (kind == K_OP || kind == K_EQUALS || kind == K_PERCENT)
            return;
    }

    switch (kind)
    {
    case K_DIGIT:
    {
        if (start_new)
        {
            str_copy(entry, "0", sizeof(entry));
            start_new = 0;
            if (!pending)
                expression[0] = 0;
        }

        int digits = 0;
        for (int i = 0; entry[i]; i++)
            if (entry[i] >= '0' && entry[i] <= '9')
                digits++;

        if (digits >= MAX_DIGITS)
            break;

        if (str_len(entry) == 1 && entry[0] == '0')
            entry[0] = value;
        else if (str_len(entry) == 2 && entry[0] == '-' && entry[1] == '0')
            entry[1] = value;
        else
        {
            char d[2] = { value, 0 };
            str_append(entry, d, sizeof(entry));
        }
        break;
    }

    case K_POINT:
        if (start_new)
        {
            str_copy(entry, "0", sizeof(entry));
            start_new = 0;
        }

        for (int i = 0; entry[i]; i++)
            if (entry[i] == '.')
                return;

        str_append(entry, ".", sizeof(entry));
        break;

    case K_OP:
    {
        fixed value_now = parse(entry);

        if (pending && !start_new)
        {
            fixed r;
            if (!compute(accumulator, pending, value_now, &r))
            {
                set_error();
                return;
            }
            accumulator = r;
            show_result(r);
        }
        else if (!pending || !start_new)
        {
            accumulator = value_now;
        }

        pending = value;
        start_new = 1;

        char acc_text[40];
        format(accumulator, acc_text);
        str_copy(expression, acc_text, sizeof(expression));
        str_append(expression, " ", sizeof(expression));
        str_append(expression, op_symbol(pending), sizeof(expression));
        break;
    }

    case K_EQUALS:
    {
        fixed b, r, a;
        char op;

        if (pending)
        {
            a = accumulator;
            op = pending;
            b = parse(entry);
            last_op = op;
            last_operand = b;
        }
        else if (last_op)
        {
            a = parse(entry);       /* = again repeats the last step */
            op = last_op;
            b = last_operand;
        }
        else
            break;

        if (!compute(a, op, b, &r))
        {
            set_error();
            return;
        }

        char at[40], bt[40];
        format(a, at);
        format(b, bt);
        str_copy(expression, at, sizeof(expression));
        str_append(expression, " ", sizeof(expression));
        str_append(expression, op_symbol(op), sizeof(expression));
        str_append(expression, " ", sizeof(expression));
        str_append(expression, bt, sizeof(expression));
        str_append(expression, " =", sizeof(expression));

        show_result(r);
        pending = 0;
        start_new = 1;
        break;
    }

    case K_CLEAR:
        error = 0;
        pending = 0;
        last_op = 0;
        accumulator = 0;
        start_new = 1;
        str_copy(entry, "0", sizeof(entry));
        expression[0] = 0;
        break;

    case K_BACK:
        if (start_new)
            break;

        entry[str_len(entry) - 1] = 0;

        if (entry[0] == 0 || (entry[0] == '-' && entry[1] == 0))
            str_copy(entry, "0", sizeof(entry));
        break;

    case K_PERCENT:
    {
        fixed r;
        if (compute(parse(entry), '/', 100 * SCALE, &r))
            show_result(r);
        start_new = 0;
        break;
    }

    case K_SIGN:
        if (entry[0] == '-')
            str_copy(entry, entry + 1, sizeof(entry));
        else if (!(entry[0] == '0' && entry[1] == 0))
        {
            char t[32] = "-";
            str_append(t, entry, sizeof(t));
            str_copy(entry, t, sizeof(entry));
        }
        start_new = 0;
        break;
    }
}


/* ---------- drawing ---------- */

static void key_rect(int row, int col, int *x, int *y)
{
    *x = PAD + col * (KEY_W + GAP);
    *y = KEYS_TOP + row * (KEY_H + GAP);
}

static void draw(void)
{
    get_theme(&theme);

    fill(0, 0, WIDTH, HEIGHT, theme.window, 255);

    /* Display. */
    round_rect(PAD, PAD, WIDTH - 2 * PAD, 118, 16, theme.field, theme.light ? 255 : 200);
    text_right(WIDTH - PAD - 16, PAD + 14, expression, theme.text_dim, FONT_UI);

    char shown[48];

    if (error)
        str_copy(shown, "Error", sizeof(shown));
    else
        format_entry(shown);

    /* Use the big font if it fits, otherwise a smaller one. */
    int font = FONT_DISPLAY;
    if (text_width(shown, font) > WIDTH - 2 * PAD - 32)
        font = FONT_TITLE;

    int y = font == FONT_DISPLAY ? PAD + 50 : PAD + 70;
    text_right(WIDTH - PAD - 16, y, shown, error ? 0xFF5A6A : theme.text, font);

    /* Keys. */
    for (int row = 0; row < 5; row++)
    {
        for (int col = 0; col < 4; col++)
        {
            const struct key *k = &keys[row][col];
            int x, y2;
            key_rect(row, col, &x, &y2);

            int hover = row == hover_row && col == hover_col;
            int down = row == pressed_row && col == pressed_col;
            int is_op = k->kind == K_OP;
            int active_op = is_op && pending == k->value && start_new;
            u32 bg, fg;
            int alpha;

            if (k->kind == K_EQUALS || active_op)
            {
                bg = theme.accent;
                fg = 0xFFFFFF;
                alpha = 255;
            }
            else if (is_op)
            {
                bg = theme.accent;
                fg = theme.light ? theme.accent : theme.glow;
                alpha = 46;
            }
            else if (k->kind == K_DIGIT || k->kind == K_POINT || k->kind == K_SIGN)
            {
                bg = theme.hover;
                fg = theme.text;
                alpha = theme.light ? 10 : 22;
            }
            else
            {
                bg = theme.hover;
                fg = theme.text;
                alpha = theme.light ? 22 : 40;
            }

            if (hover)
                alpha += alpha >= 200 ? 0 : 22;
            if (down)
                bg = mix(bg, theme.light ? 0x000000 : 0xFFFFFF, 60);

            round_rect(x, y2, KEY_W, KEY_H, 16, bg, alpha);
            if (k->kind == K_EQUALS && hover)
                round_rect(x, y2, KEY_W, KEY_H, 16, 0xFFFFFF, 30);

            int fh = font_height(FONT_TITLE);
            text_centered(x + KEY_W / 2, y2 + (KEY_H - fh) / 2, k->label, fg, FONT_TITLE);
        }
    }

    present();
}


/* ---------- input ---------- */

static int key_at(int mx, int my, int *row, int *col)
{
    for (int r = 0; r < 5; r++)
        for (int c = 0; c < 4; c++)
        {
            int x, y;
            key_rect(r, c, &x, &y);

            if (mx >= x && mx < x + KEY_W && my >= y && my < y + KEY_H)
            {
                *row = r;
                *col = c;
                return 1;
            }
        }

    return 0;
}

static int keyboard(int ch)
{
    if (ch >= '0' && ch <= '9') { press(K_DIGIT, (char)ch); return 1; }

    switch (ch)
    {
    case '.': case ',': press(K_POINT, 0); return 1;
    case '+': press(K_OP, '+'); return 1;
    case '-': press(K_OP, '-'); return 1;
    case '*': case 'x': case 'X': press(K_OP, '*'); return 1;
    case '/': press(K_OP, '/'); return 1;
    case '%': press(K_PERCENT, 0); return 1;
    case '\n': case '=': press(K_EQUALS, 0); return 1;
    case '\b': press(K_BACK, 0); return 1;
    case 27: case 'c': case 'C': press(K_CLEAR, 0); return 1;
    }

    return 0;
}

int main(void)
{
    window(WIDTH, HEIGHT, "Calculator");
    draw();

    for (;;)
    {
        struct app_event e;
        int row, col;

        wait_event(&e);

        switch (e.type)
        {
        case EVENT_APP_REDRAW:
            draw();
            break;

        case EVENT_APP_MOUSE_MOVE:
        {
            int r = -1, c = -1;
            key_at(e.x, e.y, &r, &c);

            if (r != hover_row || c != hover_col)
            {
                hover_row = r;
                hover_col = c;
                draw();
            }
            break;
        }

        case EVENT_APP_MOUSE_DOWN:
            if (key_at(e.x, e.y, &row, &col))
            {
                pressed_row = row;
                pressed_col = col;
                press(keys[row][col].kind, keys[row][col].value);
                draw();
            }
            break;

        case EVENT_APP_MOUSE_UP:
            pressed_row = pressed_col = -1;
            draw();
            break;

        case EVENT_APP_KEY:
            if (keyboard(e.key))
                draw();
            break;
        }
    }
}
