/*
 * MatrixOS app library: a multi-line text editor
 *
 * The same editing as the Files app (cursor, selection with Shift or
 * the mouse, double-click for a word, Ctrl+A/C/X/V), for apps.
 */
#include "../matrix.h"

#define LINE_H 22
#define PAD_X  18
#define PAD_Y  14

static unsigned char widths[128];
static int measured = 0;

static void measure(void)
{
    if (measured)
        return;

    for (int c = 32; c < 127; c++)
    {
        char s[2] = { (char)c, 0 };
        widths[c] = (unsigned char)text_width(s, FONT_UI);
    }

    widths['\t'] = widths[' '];
    measured = 1;
}

static int cw(char c)
{
    return c == '\n' || (unsigned char)c >= 128 ? 0 : widths[(int)c];
}

void te_init(struct textedit *e, char *text, int max, int *line_start)
{
    measure();
    e->text = text;
    e->max = max;
    e->line_start = line_start;
    e->text[0] = 0;
    e->length = 0;
    e->cursor = e->anchor = e->scroll = 0;
    e->readonly = e->changed = e->selecting = 0;
    e->laid_w = -1;
    e->w = 0;
    e->want_x = -1;
}

void te_set(struct textedit *e, const char *text, int length)
{
    if (length > e->max)
        length = e->max;

    for (int i = 0; i < length; i++)
        e->text[i] = text[i];
    e->text[length] = 0;
    e->length = length;
    e->cursor = e->anchor = e->scroll = 0;
    e->changed = 0;
    e->laid_w = -1;
}

static void layout(struct textedit *e)
{
    int max_w = e->w - 2 * PAD_X, line_w = 0, last_space = -1;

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
    e->line_start[e->lines] = e->length + 1;
    e->laid_w = e->w;
}

static void relayout(struct textedit *e)
{
    if (e->w > 0)
        layout(e);
}

static int line_end(struct textedit *e, int line)
{
    int end = e->line_start[line + 1] - 1;

    if (line + 1 < e->lines && e->text[end] != '\n')
        end++;
    if (end > e->length)
        end = e->length;
    return end;
}

static int line_of(struct textedit *e, int pos)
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
    return lo;
}

static int x_of(struct textedit *e, int pos)
{
    int x = 0;

    for (int i = e->line_start[line_of(e, pos)]; i < pos; i++)
        x += cw(e->text[i]);
    return x;
}

static int pos_at(struct textedit *e, int line, int x)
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

static int visible(struct textedit *e)
{
    int n = (e->h - 2 * PAD_Y) / LINE_H;
    return n < 1 ? 1 : n;
}

static void follow(struct textedit *e)
{
    int line = line_of(e, e->cursor), vis = visible(e);

    if (line < e->scroll)
        e->scroll = line;
    if (line >= e->scroll + vis)
        e->scroll = line - vis + 1;
}

static void clamp(struct textedit *e)
{
    int max = e->lines - visible(e);

    if (e->scroll > max) e->scroll = max;
    if (e->scroll < 0) e->scroll = 0;
}

static int sel_from(struct textedit *e) { return e->cursor < e->anchor ? e->cursor : e->anchor; }
static int sel_to(struct textedit *e) { return e->cursor < e->anchor ? e->anchor : e->cursor; }

static void delete_range(struct textedit *e, int from, int to)
{
    if (to <= from)
        return;

    for (int i = to; i <= e->length; i++)
        e->text[from + i - to] = e->text[i];
    e->length -= to - from;
    e->cursor = e->anchor = from;
    e->changed = 1;
}

static void insert(struct textedit *e, const char *s, int n)
{
    delete_range(e, sel_from(e), sel_to(e));

    if (e->length + n > e->max)
        n = e->max - e->length;
    if (n <= 0)
        return;

    for (int i = e->length; i >= e->cursor; i--)
        e->text[i + n] = e->text[i];
    for (int i = 0; i < n; i++)
        e->text[e->cursor + i] = (s[i] == '\n' || (s[i] >= ' ' && s[i] <= '~')) ? s[i] : ' ';

    e->length += n;
    e->cursor += n;
    e->anchor = e->cursor;
    e->changed = 1;
}

static void move(struct textedit *e, int pos, int extend)
{
    if (pos < 0) pos = 0;
    if (pos > e->length) pos = e->length;
    e->cursor = pos;
    if (!extend)
        e->anchor = pos;
}

int te_key(struct textedit *e, int key)
{
    int before = e->changed, vertical = 0;

    if (e->laid_w != e->w)
        relayout(e);

    e->changed = 0;

    switch (key)
    {
    case KEY_LEFT: case KEY_SEL_LEFT:
        if (key == KEY_LEFT && e->cursor != e->anchor)
            move(e, sel_from(e), 0);
        else
            move(e, e->cursor - 1, key == KEY_SEL_LEFT);
        break;

    case KEY_RIGHT: case KEY_SEL_RIGHT:
        if (key == KEY_RIGHT && e->cursor != e->anchor)
            move(e, sel_to(e), 0);
        else
            move(e, e->cursor + 1, key == KEY_SEL_RIGHT);
        break;

    case KEY_UP: case KEY_SEL_UP: case KEY_DOWN: case KEY_SEL_DOWN:
    case KEY_PAGE_UP: case KEY_PAGE_DOWN:
    {
        int line = line_of(e, e->cursor);
        int extend = key == KEY_SEL_UP || key == KEY_SEL_DOWN;
        int step = key == KEY_PAGE_UP ? -visible(e) : key == KEY_PAGE_DOWN ? visible(e)
                 : (key == KEY_UP || key == KEY_SEL_UP) ? -1 : 1;

        if (e->want_x < 0)
            e->want_x = x_of(e, e->cursor);

        if (line + step < 0)
            move(e, 0, extend);
        else if (line + step >= e->lines)
            move(e, e->length, extend);
        else
            move(e, pos_at(e, line + step, e->want_x), extend);
        vertical = 1;
        break;
    }

    case KEY_HOME: case KEY_SEL_HOME:
        move(e, e->line_start[line_of(e, e->cursor)], key == KEY_SEL_HOME);
        break;

    case KEY_END: case KEY_SEL_END:
        move(e, line_end(e, line_of(e, e->cursor)), key == KEY_SEL_END);
        break;

    case KEY_SELECT_ALL:
        e->anchor = 0;
        e->cursor = e->length;
        break;

    case KEY_COPY:
    case KEY_CUT:
        if (e->cursor != e->anchor)
        {
            clipboard_set(e->text + sel_from(e), sel_to(e) - sel_from(e));
            if (key == KEY_CUT && !e->readonly)
                delete_range(e, sel_from(e), sel_to(e));
        }
        break;

    case KEY_PASTE:
        if (!e->readonly)
        {
            static char clip[16384];
            int n = clipboard_get(clip, sizeof(clip));
            if (n > 0)
                insert(e, clip, n);
        }
        break;

    case '\b':
        if (e->readonly) break;
        if (e->cursor != e->anchor) delete_range(e, sel_from(e), sel_to(e));
        else if (e->cursor > 0) delete_range(e, e->cursor - 1, e->cursor);
        break;

    case KEY_DELETE:
        if (e->readonly) break;
        if (e->cursor != e->anchor) delete_range(e, sel_from(e), sel_to(e));
        else if (e->cursor < e->length) delete_range(e, e->cursor, e->cursor + 1);
        break;

    case '\t':
        if (!e->readonly)
            insert(e, "    ", 4);
        break;

    default:
        if (!e->readonly && (key == '\n' || (key >= ' ' && key <= '~')))
        {
            char c = (char)key;
            insert(e, &c, 1);
        }
    }

    if (!vertical)
        e->want_x = -1;

    int changed = e->changed;
    e->changed = before || changed;

    relayout(e);
    follow(e);
    return changed;
}

static int pos_at_point(struct textedit *e, int mx, int my)
{
    int row = my - e->y - PAD_Y;
    int line = e->scroll + (row < 0 ? -1 : row / LINE_H);

    return pos_at(e, line, mx - e->x - PAD_X);
}

void te_press(struct textedit *e, int mx, int my)
{
    static u32 last_click = 0;
    static int last_pos = -1;
    u32 now = ticks();

    if (e->laid_w != e->w)
        relayout(e);

    int pos = pos_at_point(e, mx, my);

    if (pos == last_pos && now - last_click < 50)
    {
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
    move(e, pos, 0);
    e->selecting = 1;
    e->want_x = -1;
}

void te_drag(struct textedit *e, int mx, int my)
{
    if (!e->selecting)
        return;

    if (my < e->y && e->scroll > 0)
        e->scroll--;
    else if (my > e->y + e->h && e->scroll < e->lines - visible(e))
        e->scroll++;

    move(e, pos_at_point(e, mx, my), 1);
}

void te_release(struct textedit *e)
{
    e->selecting = 0;
}

void te_wheel(struct textedit *e, int wheel)
{
    e->scroll += wheel * 3;
    clamp(e);
}

void te_draw(struct textedit *e, int x, int y, int w, int h, int focused, const struct app_theme *t)
{
    e->x = x;
    e->y = y;
    e->h = h;

    if (e->w != w || e->laid_w != w)
    {
        e->w = w;
        layout(e);
    }

    clamp(e);

    int vis = visible(e), from = sel_from(e), to = sel_to(e);
    int fh = font_height(FONT_UI);

    for (int k = e->scroll; k < e->lines && k <= e->scroll + vis; k++)
    {
        int s = e->line_start[k], end = line_end(e, k);
        int ly = y + PAD_Y + (k - e->scroll) * LINE_H;
        char buf[512];
        int n = 0;

        if (ly + LINE_H > y + h)
            break;

        if (from != to && from <= end && to > s)
        {
            int a = from > s ? from : s, b = to < end ? to : end;
            int ax = x + PAD_X, bx;

            for (int i = s; i < a; i++)
                ax += cw(e->text[i]);
            bx = ax;
            for (int i = a; i < b; i++)
                bx += cw(e->text[i]);
            if (to > end && end < e->length)
                bx += 6;

            fill(ax, ly - 1, bx - ax, LINE_H - 2, t->accent, 140);
        }

        for (int i = s; i < end && n < 510; i++)
            buf[n++] = e->text[i] == '\t' ? ' ' : e->text[i];
        buf[n] = 0;

        if (n)
            text(x + PAD_X, ly, buf, t->text, FONT_UI);
    }

    if (focused && !e->readonly)
    {
        int line = line_of(e, e->cursor);

        if (line >= e->scroll && line < e->scroll + vis)
            fill(x + PAD_X + x_of(e, e->cursor), y + PAD_Y + (line - e->scroll) * LINE_H,
                 2, fh, t->accent, 255);
    }

    if (e->lines > vis)
    {
        int track = h - 16, bar = track * vis / e->lines;
        if (bar < 24) bar = 24;
        int at = y + 8 + (track - bar) * e->scroll / (e->lines - vis);
        round_rect(x + w - 9, at, 5, bar, 2, t->text_faint, 140);
    }
}
