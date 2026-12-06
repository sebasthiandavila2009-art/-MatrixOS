/*
 * MatrixOS text editor
 *
 * A multi-line editing box used by the Files app:
 *
 *   - a cursor you can move with the arrows, Home/End, Page Up/Down,
 *     or put anywhere by clicking
 *   - selecting with Shift + arrows, Ctrl+A or by dragging the mouse
 *   - Ctrl+C / Ctrl+X / Ctrl+V with the system clipboard
 *   - typing, Backspace or Delete replace what's selected
 *   - long lines wrap at spaces; the view scrolls to follow the cursor
 *     and with the mouse wheel
 */
#include "../include/ui.h"

#define LINE_H 20
#define PAD_X  16
#define PAD_Y  12

/* Character widths of font_ui, worked out once. */
static unsigned char widths[256];
static int widths_ready = 0;

static void measure_font(void)
{
    if (widths_ready)
        return;

    for (int c = 32; c < 127; c++)
    {
        char s[2] = { (char)c, 0 };
        widths[c] = (unsigned char)gfx_text_width(&font_ui, s);
    }

    widths['\t'] = widths[' '];
    widths_ready = 1;
}

static int cw(char c)
{
    return c == '\n' ? 0 : widths[(unsigned char)c];
}

int editor_open(struct editor *e, const char *text, int max, int readonly)
{
    measure_font();

    if (!e->text)
    {
        e->text = kmalloc(max + 1);
        e->line_start = kmalloc((max + 2) * sizeof(int));
        e->max = max;
    }

    if (!e->text || !e->line_start)
        return 0;

    str_copy(e->text, text, e->max + 1);
    e->length = str_len(e->text);
    e->cursor = e->anchor = 0;
    e->scroll = 0;
    e->readonly = readonly;
    e->dirty = 0;
    e->selecting = 0;
    e->laid_w = -1;
    e->want_x = -1;
    return 1;
}

/* ---------- layout: where each wrapped line starts ---------- */

static void layout(struct editor *e, int width)
{
    int max_w = width - 2 * PAD_X;
    int line_w = 0, last_space = -1;

    e->lines = 0;
    e->line_start[0] = 0;

    for (int i = 0; i < e->length; i++)
    {
        char c = e->text[i];

        if (c == '\n')
        {
            e->line_start[++e->lines] = i + 1;
            line_w = 0;
            last_space = -1;
            continue;
        }

        if (line_w + cw(c) > max_w && i > e->line_start[e->lines])
        {
            /* Wrap after the last space on this line, if there is one. */
            int brk = last_space >= e->line_start[e->lines] ? last_space + 1 : i;

            e->line_start[++e->lines] = brk;
            line_w = 0;
            for (int k = brk; k < i; k++)
                line_w += cw(e->text[k]);
            last_space = -1;
        }

        if (c == ' ')
            last_space = i;

        line_w += cw(c);
    }

    e->lines++;
    e->line_start[e->lines] = e->length + 1;      /* sentinel */
    e->laid_w = width;
}

static void relayout(struct editor *e)
{
    if (e->w > 0)
        layout(e, e->w);
}

static int line_end(struct editor *e, int line)
{
    /* Last position on the line (before its newline, or the wrap point). */
    int end = e->line_start[line + 1] - 1;

    if (line + 1 < e->lines && e->text[end] != '\n')
        end++;                                  /* wrapped: no newline to skip */
    if (end > e->length)
        end = e->length;
    return end;
}

static int line_of(struct editor *e, int pos)
{
    int lo = 0, hi = e->lines - 1;

    while (lo < hi)
    {
        int mid = (lo + hi + 1) / 2;

        if (e->line_start[mid] <= pos)
            lo = mid;
        else
            hi = mid - 1;
    }

    /* A wrap point belongs to the line it starts. */
    return lo;
}

static int x_of(struct editor *e, int pos)
{
    int line = line_of(e, pos), x = 0;

    for (int i = e->line_start[line]; i < pos; i++)
        x += cw(e->text[i]);
    return x;
}

/* Position on a line closest to x pixels in. */
static int pos_at(struct editor *e, int line, int x)
{
    if (line < 0)
        return 0;
    if (line >= e->lines)
        return e->length;

    int pos = e->line_start[line], end = line_end(e, line), at = 0;

    while (pos < end && at + cw(e->text[pos]) / 2 < x)
        at += cw(e->text[pos++]);

    return pos;
}

static int visible_lines(struct editor *e)
{
    int n = (e->h - 2 * PAD_Y) / LINE_H;
    return n < 1 ? 1 : n;
}

static void follow_cursor(struct editor *e)
{
    int line = line_of(e, e->cursor), vis = visible_lines(e);

    if (line < e->scroll)
        e->scroll = line;
    if (line >= e->scroll + vis)
        e->scroll = line - vis + 1;
}

static void clamp_scroll(struct editor *e)
{
    int max = e->lines - visible_lines(e);

    if (e->scroll > max) e->scroll = max;
    if (e->scroll < 0) e->scroll = 0;
}


/* ---------- editing ---------- */

static int sel_from(struct editor *e) { return e->cursor < e->anchor ? e->cursor : e->anchor; }
static int sel_to(struct editor *e)   { return e->cursor < e->anchor ? e->anchor : e->cursor; }

int editor_has_selection(struct editor *e)
{
    return e->cursor != e->anchor;
}

static void delete_range(struct editor *e, int from, int to)
{
    if (to <= from)
        return;

    for (int i = to; i <= e->length; i++)
        e->text[from + i - to] = e->text[i];

    e->length -= to - from;
    e->cursor = e->anchor = from;
    e->dirty = 1;
}

static void delete_selection(struct editor *e)
{
    delete_range(e, sel_from(e), sel_to(e));
}

static void insert(struct editor *e, const char *s, int n)
{
    delete_selection(e);

    if (e->length + n > e->max)
        n = e->max - e->length;
    if (n <= 0)
        return;

    for (int i = e->length; i >= e->cursor; i--)
        e->text[i + n] = e->text[i];

    for (int i = 0; i < n; i++)
    {
        char c = s[i];
        e->text[e->cursor + i] = (c == '\n' || (c >= ' ' && c <= '~')) ? c : ' ';
    }

    e->length += n;
    e->cursor += n;
    e->anchor = e->cursor;
    e->dirty = 1;
}

static void copy_selection(struct editor *e)
{
    if (editor_has_selection(e))
        clipboard_set(e->text + sel_from(e), sel_to(e) - sel_from(e));
}

/* Move the cursor; with `extend` the selection grows instead of going away. */
static void move_to(struct editor *e, int pos, int extend)
{
    if (pos < 0) pos = 0;
    if (pos > e->length) pos = e->length;

    e->cursor = pos;
    if (!extend)
        e->anchor = pos;
}

/* Returns 1 if the text changed. */
int editor_key(struct editor *e, char key)
{
    int changed_before = e->dirty;
    int vertical = 0;

    if (e->laid_w != e->w)
        relayout(e);

    switch (key)
    {
    case KEY_LEFT: case KEY_SEL_LEFT:
        if (key == KEY_LEFT && editor_has_selection(e))
            move_to(e, sel_from(e), 0);
        else
            move_to(e, e->cursor - 1, key == KEY_SEL_LEFT);
        break;

    case KEY_RIGHT: case KEY_SEL_RIGHT:
        if (key == KEY_RIGHT && editor_has_selection(e))
            move_to(e, sel_to(e), 0);
        else
            move_to(e, e->cursor + 1, key == KEY_SEL_RIGHT);
        break;

    case KEY_UP: case KEY_SEL_UP:
    case KEY_DOWN: case KEY_SEL_DOWN:
    case KEY_PAGE_UP: case KEY_PAGE_DOWN:
    {
        int line = line_of(e, e->cursor);
        int step = key == KEY_PAGE_UP ? -visible_lines(e) : key == KEY_PAGE_DOWN ? visible_lines(e)
                 : (key == KEY_UP || key == KEY_SEL_UP) ? -1 : 1;

        if (e->want_x < 0)
            e->want_x = x_of(e, e->cursor);

        if (line + step < 0)
            move_to(e, 0, key == KEY_SEL_UP);
        else if (line + step >= e->lines)
            move_to(e, e->length, key == KEY_SEL_DOWN);
        else
            move_to(e, pos_at(e, line + step, e->want_x), key == KEY_SEL_UP || key == KEY_SEL_DOWN);

        vertical = 1;
        break;
    }

    case KEY_HOME: case KEY_SEL_HOME:
        move_to(e, e->line_start[line_of(e, e->cursor)], key == KEY_SEL_HOME);
        break;

    case KEY_END: case KEY_SEL_END:
        move_to(e, line_end(e, line_of(e, e->cursor)), key == KEY_SEL_END);
        break;

    case KEY_SELECT_ALL:
        e->anchor = 0;
        e->cursor = e->length;
        break;

    case KEY_COPY:
        copy_selection(e);
        break;

    case KEY_CUT:
        copy_selection(e);
        if (!e->readonly)
            delete_selection(e);
        break;

    case KEY_PASTE:
        if (!e->readonly)
        {
            const char *clip = clipboard_get();
            insert(e, clip, str_len(clip));
        }
        break;

    case '\b':
        if (e->readonly)
            break;
        if (editor_has_selection(e))
            delete_selection(e);
        else if (e->cursor > 0)
            delete_range(e, e->cursor - 1, e->cursor);
        break;

    case KEY_DELETE:
        if (e->readonly)
            break;
        if (editor_has_selection(e))
            delete_selection(e);
        else if (e->cursor < e->length)
            delete_range(e, e->cursor, e->cursor + 1);
        break;

    case '\t':
        if (!e->readonly)
            insert(e, "    ", 4);
        break;

    default:
        if (!e->readonly && (key == '\n' || (key >= ' ' && key <= '~')))
            insert(e, &key, 1);
        break;
    }

    if (!vertical)
        e->want_x = -1;

    relayout(e);
    follow_cursor(e);
    return e->dirty && !changed_before ? 1 : e->dirty;
}


/* ---------- mouse ---------- */

static int pos_at_point(struct editor *e, int mx, int my)
{
    int line = e->scroll + (my - e->y - PAD_Y) / LINE_H;

    if (my < e->y + PAD_Y)
        line = e->scroll - 1 + (my - e->y - PAD_Y) / LINE_H;

    if (line < 0)
        return 0;
    if (line >= e->lines)
        return e->length;

    return pos_at(e, line, mx - e->x - PAD_X);
}

void editor_press(struct editor *e, int mx, int my)
{
    static unsigned int last_click = 0;
    static int last_pos = -1;
    unsigned int now = timer_ticks();

    if (e->laid_w != e->w)
        relayout(e);

    int pos = pos_at_point(e, mx, my);

    if (pos == last_pos && now - last_click < TIMER_HZ / 2)
    {
        /* Double-click: select the word. */
        int a = pos, b = pos;

        while (a > 0 && e->text[a - 1] != ' ' && e->text[a - 1] != '\n')
            a--;
        while (b < e->length && e->text[b] != ' ' && e->text[b] != '\n')
            b++;

        e->anchor = a;
        e->cursor = b;
        e->selecting = 0;
        last_pos = -1;
        return;
    }

    last_click = now;
    last_pos = pos;
    move_to(e, pos, 0);
    e->selecting = 1;
    e->want_x = -1;
}

void editor_drag(struct editor *e, int mx, int my)
{
    if (!e->selecting)
        return;

    /* Dragging above or below the box scrolls. */
    if (my < e->y && e->scroll > 0)
        e->scroll--;
    else if (my > e->y + e->h && e->scroll < e->lines - visible_lines(e))
        e->scroll++;

    move_to(e, pos_at_point(e, mx, my), 1);
}

void editor_release(struct editor *e)
{
    e->selecting = 0;
}

void editor_wheel(struct editor *e, int wheel)
{
    e->scroll += wheel * 3;
    clamp_scroll(e);
}


/* ---------- drawing ---------- */

void editor_draw(struct editor *e, int x, int y, int w, int h, int focused)
{
    e->x = x;
    e->y = y;
    e->h = h;

    if (e->w != w || e->laid_w != w)
    {
        e->w = w;
        layout(e, w);
    }

    clamp_scroll(e);

    gfx_round_rect(x, y, w, h, 12, theme.field, theme.light ? 255 : 120);
    gfx_round_outline(x, y, w, h, 12, GLASS_EDGE, 40);
    gfx_set_clip(x + 4, y + 4, w - 8, h - 8);

    int vis = visible_lines(e);
    int from = sel_from(e), to = sel_to(e);

    for (int k = e->scroll; k < e->lines && k <= e->scroll + vis; k++)
    {
        int s = e->line_start[k], end = line_end(e, k);
        int ly = y + PAD_Y + (k - e->scroll) * LINE_H;
        char buf[512];
        int n = 0;

        /* Selection behind the text (a line's newline shows as a little extra). */
        if (from != to && from <= end && to > s)
        {
            int a = from > s ? from : s;
            int b = to < end ? to : end;
            int ax = x + PAD_X, bx;

            for (int i = s; i < a; i++)
                ax += cw(e->text[i]);
            bx = ax;
            for (int i = a; i < b; i++)
                bx += cw(e->text[i]);
            if (to > end && end < e->length)
                bx += 6;

            gfx_blend(ax, ly - 1, bx - ax, LINE_H, ACCENT, 150);
        }

        for (int i = s; i < end && n < 510; i++)
            buf[n++] = e->text[i] == '\t' ? ' ' : e->text[i];
        buf[n] = 0;

        gfx_text(&font_ui, x + PAD_X, ly, buf, TEXT);
    }

    /* Cursor. */
    if (focused && !e->readonly)
    {
        int line = line_of(e, e->cursor);

        if (line >= e->scroll && line <= e->scroll + vis)
            gfx_fill(x + PAD_X + x_of(e, e->cursor), y + PAD_Y + (line - e->scroll) * LINE_H,
                     2, font_ui.height, ACCENT_GLOW);
    }

    if (!e->length && !e->readonly)
        gfx_text(&font_ui, x + PAD_X + 6, y + PAD_Y, "Start typing...", TEXT_FAINT);

    /* Scroll bar. */
    if (e->lines > vis)
    {
        int track = h - 16;
        int bar = track * vis / e->lines;
        if (bar < 24) bar = 24;
        int at = y + 8 + (track - bar) * e->scroll / (e->lines - vis);

        gfx_round_rect(x + w - 9, at, 5, bar, 2, TEXT_FAINT, 140);
    }

    gfx_reset_clip();
}
