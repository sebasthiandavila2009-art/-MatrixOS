/*
 * MatrixOS Web
 *
 * A small web browser. It reads HTML pages from the disk (MatrixOS has
 * no network driver yet), lays them out and lets you follow links.
 *
 * Understood: h1-h3, p, br, hr, a href, b/strong, i/em, u, ul/ol/li,
 * pre, code, title, plus &amp; &lt; &gt; &quot; &nbsp; &#39;. Anything
 * else is skipped (script and style contents too).
 *
 * Address bar: "home", "apps", "/Documents/page.html" ... Enter to go.
 */
#include "matrix.h"

APP("Web", APP_ICON_WEB);

#define WIDTH     900
#define HEIGHT    600
#define BAR_H     58
#define MARGIN    40
#define MAX_PAGE  65536
#define MAX_BOXES 4000
#define MAX_LINKS 256
#define POOL_SIZE 70000
#define HOME      "/System/Web/home.html"

enum { BOX_TEXT, BOX_RULE, BOX_BULLET, BOX_BACK };

struct box
{
    unsigned char type, font, underline, pad;
    short x, y, w, h;
    u32 color;
    short link;                 /* -1 = not a link */
    int text;                   /* offset into the pool */
};

static struct app_theme theme;
static int mouse_x = -1, mouse_y = -1;

static char page[MAX_PAGE + 1];
static char pool[POOL_SIZE];
static int pool_used;
static struct box boxes[MAX_BOXES];
static int box_count;
static int links[MAX_LINKS];        /* pool offsets of hrefs */
static int link_count;
static int content_h;
static int scroll;
static char title[96];

static char path[200] = HOME;       /* the page shown */
static char history[32][200];
static int history_len = 0, history_pos = -1;

static int editing = 0;
static char address[200];


/* ---------- small helpers ---------- */

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int starts_with(const char *s, const char *prefix)
{
    while (*prefix)
        if (lower(*s++) != lower(*prefix++))
            return 0;
    return 1;
}

static int contains(const char *s, const char *what)
{
    for (; *s; s++)
        if (starts_with(s, what))
            return 1;
    return 0;
}

static int pool_add(const char *s, int n)
{
    if (pool_used + n + 1 > POOL_SIZE)
        return -1;

    int at = pool_used;

    for (int i = 0; i < n; i++)
        pool[pool_used++] = s[i];
    pool[pool_used++] = 0;
    return at;
}

static int hover(int x, int y, int w, int h)
{
    return inside(mouse_x, mouse_y, x, y, w, h);
}


/* ---------- layout ---------- */

struct style
{
    int font, bold, italic, underline, pre, code, link, heading;
};

static int cursor_x, cursor_y, line_h, line_start;
static int right_edge;
static int list_depth, list_number[8], list_ordered[8];
static int pending_space;
static int back_box = -1;           /* background box of an open <pre> */

static int font_for(struct style *s)
{
    if (s->heading == 1) return FONT_TITLE;
    if (s->heading) return FONT_UI_BOLD;
    if (s->pre || s->code) return FONT_MONO;
    return s->bold ? FONT_UI_BOLD : FONT_UI;
}

static int left_edge(void)
{
    return MARGIN + list_depth * 26;
}

static void new_line(void)
{
    if (cursor_x > line_start)
        cursor_y += line_h;
    cursor_x = line_start = left_edge();
    line_h = font_height(FONT_UI) + 4;
    pending_space = 0;
}

static void gap(int pixels)
{
    new_line();
    cursor_y += pixels;
}

static struct box *add_box(int type, int x, int y, int w, int h, u32 color)
{
    if (box_count >= MAX_BOXES)
        return 0;

    struct box *b = &boxes[box_count++];

    b->type = (unsigned char)type;
    b->x = (short)x;
    b->y = (short)y;
    b->w = (short)w;
    b->h = (short)h;
    b->color = color;
    b->link = -1;
    b->text = -1;
    b->font = FONT_UI;
    b->underline = 0;
    return b;
}

static u32 color_for(struct style *s)
{
    if (s->link >= 0) return theme.accent;
    if (s->italic) return mix(theme.text, theme.accent, 110);
    if (s->heading == 2) return theme.accent;
    if (s->heading) return theme.text;
    return s->code || s->pre ? mix(theme.text, 0xFF6EB4, 70) : theme.text;
}

static void add_word(const char *w, int n, struct style *s)
{
    int font = font_for(s);
    char word[128];

    if (n > 127)
        n = 127;
    for (int i = 0; i < n; i++)
        word[i] = w[i];
    word[n] = 0;

    int width = text_width(word, font);
    int space = pending_space ? text_width(" ", font) : 0;
    int h = font_height(font) + (s->heading == 1 ? 8 : s->heading ? 6 : 4);

    if (cursor_x + space + width > right_edge && cursor_x > line_start)
    {
        new_line();
        space = 0;
    }

    cursor_x += space;

    if (h > line_h)
        line_h = h;

    if (s->code && !s->pre)
        add_box(BOX_BACK, cursor_x - 3, cursor_y, width + 6, font_height(font) + 1,
                theme.light ? 0xE9EDF3 : 0x232A36);

    struct box *b = add_box(BOX_TEXT, cursor_x, cursor_y, width, font_height(font), color_for(s));

    if (b)
    {
        b->font = (unsigned char)font;
        b->text = pool_add(word, n);
        b->link = (short)s->link;
        b->underline = (unsigned char)(s->underline || s->link >= 0);
    }

    cursor_x += width;
    pending_space = 0;
}

/* Text between tags. */
static void add_text(const char *t, int n, struct style *s)
{
    char buf[1024];
    int len = 0;

    /* Decode entities first. */
    for (int i = 0; i < n && len < 1020; i++)
    {
        if (t[i] == '&')
        {
            static const struct { const char *name; char c; } ent[] = {
                { "&amp;", '&' }, { "&lt;", '<' }, { "&gt;", '>' }, { "&quot;", '"' },
                { "&nbsp;", ' ' }, { "&#39;", '\'' }, { "&apos;", '\'' },
            };
            int done = 0;

            for (unsigned int e = 0; e < sizeof(ent) / sizeof(ent[0]) && !done; e++)
            {
                int k = str_len(ent[e].name);

                if (i + k <= n && starts_with(t + i, ent[e].name))
                {
                    buf[len++] = ent[e].c;
                    i += k - 1;
                    done = 1;
                }
            }

            if (done)
                continue;
        }

        buf[len++] = t[i];
    }

    if (s->pre)
    {
        /* Keep lines and spaces exactly. */
        int start = 0;

        for (int i = 0; i <= len; i++)
        {
            if (i == len || buf[i] == '\n')
            {
                if (i > start)
                {
                    int saved = right_edge;
                    right_edge = 30000;             /* no wrapping in <pre> */
                    add_word(buf + start, i - start, s);
                    right_edge = saved;
                }
                if (i < len)
                {
                    cursor_y += line_h;
                    cursor_x = line_start = left_edge() + 14;
                    line_h = font_height(FONT_MONO) + 4;
                }
                start = i + 1;
            }
        }
        return;
    }

    int i = 0;

    while (i < len)
    {
        if (buf[i] == ' ' || buf[i] == '\n' || buf[i] == '\t' || buf[i] == '\r')
        {
            if (cursor_x > line_start)
                pending_space = 1;
            i++;
            continue;
        }

        int start = i;
        while (i < len && buf[i] != ' ' && buf[i] != '\n' && buf[i] != '\t' && buf[i] != '\r')
            i++;

        add_word(buf + start, i - start, s);
    }
}

/* Read the value of an attribute inside a tag, e.g. href. */
static int attribute(const char *tag, int n, const char *name, char *out, int max)
{
    int k = str_len(name);

    for (int i = 0; i + k < n; i++)
    {
        if (starts_with(tag + i, name) && (tag[i + k] == '=' || tag[i + k] == ' '))
        {
            int j = i + k;

            while (j < n && (tag[j] == ' ' || tag[j] == '='))
                j++;

            char quote = (tag[j] == '"' || tag[j] == '\'') ? tag[j++] : ' ';
            int o = 0;

            while (j < n && tag[j] != quote && tag[j] != '>' && o < max - 1)
                out[o++] = tag[j++];
            out[o] = 0;
            return 1;
        }
    }

    return 0;
}

static void layout(void)
{
    struct style s = { FONT_UI, 0, 0, 0, 0, 0, -1, 0 };
    const char *p = page;

    box_count = 0;
    pool_used = 0;
    link_count = 0;
    list_depth = 0;
    title[0] = 0;
    right_edge = WIDTH - MARGIN;
    cursor_y = BAR_H + 24;
    cursor_x = line_start = MARGIN;
    line_h = font_height(FONT_UI) + 4;
    pending_space = 0;
    back_box = -1;

    while (*p)
    {
        if (*p != '<')
        {
            const char *start = p;
            while (*p && *p != '<')
                p++;
            add_text(start, (int)(p - start), &s);
            continue;
        }

        /* A tag: <name ...> or </name> */
        const char *tag = ++p;
        while (*p && *p != '>')
            p++;
        int n = (int)(p - tag);
        if (*p)
            p++;

        int closing = tag[0] == '/';
        const char *name = closing ? tag + 1 : tag;

        #define IS(t) (starts_with(name, t) && (name[str_len(t)] == '>' || name[str_len(t)] == ' ' || \
                       name[str_len(t)] == '/' || name + str_len(t) == tag + n))

        if (IS("title"))
        {
            if (!closing)
            {
                const char *start = p;
                while (*p && !starts_with(p, "</title"))
                    p++;
                int len = (int)(p - start);
                if (len > 95) len = 95;
                for (int i = 0; i < len; i++)
                    title[i] = start[i];
                title[len] = 0;
            }
        }
        else if (IS("script") || IS("style"))
        {
            if (!closing)
                while (*p && !starts_with(p, "</script") && !starts_with(p, "</style"))
                    p++;
        }
        else if (IS("h1") || IS("h2") || IS("h3"))
        {
            int level = name[1] - '0';

            if (!closing)
            {
                gap(level == 1 ? 6 : 14);
                s.heading = level;
            }
            else
            {
                s.heading = 0;
                gap(level == 1 ? 10 : 4);
                if (level == 1)
                {
                    add_box(BOX_RULE, MARGIN, cursor_y - 4, WIDTH - 2 * MARGIN, 1, theme.divider);
                    cursor_y += 8;
                }
            }
        }
        else if (IS("p"))
            gap(closing ? 8 : 4);
        else if (IS("br"))
        {
            int had = cursor_x > line_start;
            new_line();
            if (!had)
                cursor_y += line_h;
        }
        else if (IS("hr"))
        {
            gap(8);
            add_box(BOX_RULE, MARGIN, cursor_y, WIDTH - 2 * MARGIN, 1, theme.divider);
            cursor_y += 12;
        }
        else if (IS("b") || IS("strong"))
            s.bold = !closing;
        else if (IS("i") || IS("em"))
            s.italic = !closing;
        else if (IS("u"))
            s.underline = !closing;
        else if (IS("code") || IS("tt"))
            s.code = !closing;
        else if (IS("pre"))
        {
            if (!closing)
            {
                gap(6);
                struct box *b = add_box(BOX_BACK, MARGIN + list_depth * 26, cursor_y - 6,
                                        WIDTH - 2 * MARGIN - list_depth * 26, 0,
                                        theme.light ? 0xF0F3F8 : 0x161B25);
                back_box = b ? box_count - 1 : -1;
                s.pre = 1;
                cursor_x = line_start = left_edge() + 14;
                line_h = font_height(FONT_MONO) + 4;
                /* Skip the newline right after <pre>. */
                if (*p == '\n')
                    p++;
            }
            else
            {
                s.pre = 0;
                new_line();
                if (back_box >= 0)
                    boxes[back_box].h = (short)(cursor_y - boxes[back_box].y + 6);
                back_box = -1;
                cursor_y += 12;
            }
        }
        else if (IS("ul") || IS("ol"))
        {
            if (!closing && list_depth < 7)
            {
                gap(2);
                list_depth++;
                list_number[list_depth] = 0;
                list_ordered[list_depth] = name[0] == 'o' || name[0] == 'O';
                new_line();
            }
            else if (closing && list_depth > 0)
            {
                list_depth--;
                gap(6);
            }
        }
        else if (IS("li"))
        {
            if (!closing)
            {
                new_line();
                int bx = left_edge() - 14, by = cursor_y + font_height(FONT_UI) / 2;

                if (list_ordered[list_depth])
                {
                    char num[8];
                    str_number(num, ++list_number[list_depth]);
                    str_append(num, ".", sizeof(num));
                    struct box *b = add_box(BOX_TEXT, bx - text_width(num, FONT_UI) + 8, cursor_y,
                                            0, font_height(FONT_UI), theme.text_dim);
                    if (b)
                        b->text = pool_add(num, str_len(num));
                }
                else
                    add_box(BOX_BULLET, bx, by, 3, 3, theme.accent);
            }
            else
                new_line();
        }
        else if (IS("a"))
        {
            if (!closing)
            {
                char href[200];

                if (attribute(tag, n, "href", href, sizeof(href)) && link_count < MAX_LINKS)
                {
                    links[link_count] = pool_add(href, str_len(href));
                    s.link = link_count++;
                }
            }
            else
                s.link = -1;
        }
        else if (IS("div") || IS("section") || IS("header") || IS("footer") || IS("center"))
            new_line();
    }

    new_line();
    content_h = cursor_y + 30;
}


/* ---------- loading pages ---------- */

static void show_internal(const char *html)
{
    str_copy(page, html, sizeof(page));
}

static void folder_of(const char *p, char *out, int max)
{
    int slash = 0;

    for (int i = 0; p[i]; i++)
        if (p[i] == '/')
            slash = i;

    str_copy(out, p, slash + 1 < max ? slash + 2 : max);
}

/* Turn what was typed or linked into a disk path. */
static void resolve(const char *where, const char *from, char *out, int max)
{
    if (where[0] == '/')
    {
        str_copy(out, where, max);
        return;
    }

    /* Plain words like "home" or "apps" are the built-in pages. */
    int has_slash = contains(where, "/"), has_dot = contains(where, ".");

    if (!has_slash && !has_dot)
    {
        str_copy(out, "/System/Web/", max);
        str_append(out, where, max);
        str_append(out, ".html", max);
        return;
    }

    folder_of(from, out, max);
    str_append(out, where, max);
}

static int is_internet(const char *where)
{
    return starts_with(where, "http:") || starts_with(where, "https:") || starts_with(where, "www.") ||
           (where[0] != '/' && (contains(where, ".com") || contains(where, ".org") ||
                                contains(where, ".net") || contains(where, ".io")));
}

static void load(const char *where, int remember)
{
    char target[200];

    if (is_internet(where))
    {
        str_copy(target, where, sizeof(target));
        show_internal(
            "<title>No internet yet</title>"
            "<h1>No internet connection</h1>"
            "<p>MatrixOS can't reach websites yet: it doesn't have a network driver.</p>"
            "<p>The Web app can open pages stored on this computer. Try the "
            "<a href=\"/System/Web/home.html\">start page</a>, or "
            "<a href=\"/System/Web/make.html\">make your own page</a>.</p>");
    }
    else
    {
        resolve(where, path, target, sizeof(target));
        int size = file_read(target, page, MAX_PAGE);

        if (size == -2)
        {
            show_internal("<title>Folder</title><h1>That's a folder</h1>"
                          "<p>Type the name of an .html file inside it.</p>");
        }
        else if (size < 0)
        {
            show_internal("<title>Not found</title><h1>Page not found</h1>"
                          "<p>There's no page at that address. "
                          "<a href=\"/System/Web/home.html\">Go to the start page</a>.</p>");
        }
        else
            page[size] = 0;
    }

    str_copy(path, target, sizeof(path));
    scroll = 0;
    layout();

    if (remember)
    {
        if (history_pos < 31)
            history_pos++;
        else
            for (int i = 0; i < 31; i++)
                str_copy(history[i], history[i + 1], 200);

        str_copy(history[history_pos], path, 200);
        history_len = history_pos + 1;
    }
}


/* ---------- drawing ---------- */

static void chevron(int cx, int cy, int dir, u32 color)
{
    line(cx + 4 * dir, cy - 8, cx - 4 * dir, cy, 3, color, 255);
    line(cx - 4 * dir, cy, cx + 4 * dir, cy + 8, 3, color, 255);
}

static void toolbar_button(int x, int kind, int enabled)
{
    int cy = BAR_H / 2;
    u32 ink = enabled ? theme.text : theme.text_faint;

    if (enabled && hover(x, cy - 17, 34, 34))
        circle(x + 17, cy, 17, theme.hover, 60);

    if (kind < 2)
        chevron(x + 17, cy, kind == 0 ? 1 : -1, ink);
    else
    {
        /* A little house. */
        line(x + 9, cy, x + 17, cy - 8, 2, ink, 255);
        line(x + 17, cy - 8, x + 25, cy, 2, ink, 255);
        fill(x + 11, cy, 2, 9, ink, 255);
        fill(x + 22, cy, 2, 9, ink, 255);
        fill(x + 11, cy + 8, 13, 2, ink, 255);
    }
}

static void draw(void)
{
    fill(0, 0, WIDTH, HEIGHT, theme.window, 255);

    /* Page. */
    int hovered_link = -1;

    for (int i = 0; i < box_count; i++)
    {
        struct box *b = &boxes[i];
        int y = b->y - scroll;

        if (y + b->h < BAR_H || y > HEIGHT)
            continue;

        if (b->link >= 0 && hover(b->x, y, b->w, b->h + 2))
            hovered_link = b->link;
    }

    for (int i = 0; i < box_count; i++)
    {
        struct box *b = &boxes[i];
        int y = b->y - scroll;

        if (y + b->h < BAR_H - 20 || y > HEIGHT)
            continue;

        switch (b->type)
        {
        case BOX_BACK:
            round_rect(b->x, y, b->w, b->h, 6, b->color, 255);
            break;
        case BOX_RULE:
            fill(b->x, y, b->w, b->h, b->color, 255);
            break;
        case BOX_BULLET:
            circle(b->x, y, 3, b->color, 255);
            break;
        default:
        {
            u32 c = b->color;

            if (b->link >= 0 && b->link == hovered_link)
                c = mix(c, theme.text, 90);

            if (b->text >= 0)
                text(b->x, y, pool + b->text, c, b->font);

            if (b->underline && (b->link < 0 || b->link == hovered_link))
                fill(b->x, y + font_height(b->font) - 2, b->w, 1, c, 255);
            break;
        }
        }
    }

    /* Scroll bar. */
    int view = HEIGHT - BAR_H;
    if (content_h > HEIGHT)
    {
        int bar = view * view / (content_h - BAR_H);
        int at = BAR_H + (view - bar) * scroll / (content_h - HEIGHT);
        round_rect(WIDTH - 9, at + 2, 5, bar - 4, 2, theme.text_faint, 140);
    }

    /* Toolbar (drawn last so the page scrolls under it). */
    fill(0, 0, WIDTH, BAR_H, theme.light ? 0xF3F5F9 : mix(theme.window, 0x000000, 50), 255);
    fill(0, BAR_H - 1, WIDTH, 1, theme.divider, 255);

    toolbar_button(12, 0, history_pos > 0);
    toolbar_button(48, 1, history_pos < history_len - 1);
    toolbar_button(84, 2, 1);

    int ax = 132, aw = WIDTH - ax - 20, ay = 11, ah = BAR_H - 22;

    round_rect(ax, ay, aw, ah, ah / 2, theme.field, 255);
    if (editing)
    {
        round_rect(ax - 2, ay - 2, aw + 4, ah + 4, ah / 2 + 2, theme.accent, 120);
        round_rect(ax, ay, aw, ah, ah / 2, theme.field, 255);
    }

    int ty = ay + (ah - font_height(FONT_UI)) / 2;

    if (editing)
    {
        int end = text(ax + 18, ty, address, theme.text, FONT_UI);

        if (!address[0])
            text(ax + 22, ty, "Type a page, like home or /Documents/page.html", theme.text_faint, FONT_UI);
        fill(end + 1, ty, 2, font_height(FONT_UI), theme.accent, 255);
    }
    else
    {
        /* Page title, then the path in grey. */
        int x = ax + 18;

        if (title[0])
        {
            x = text(x, ty, title, theme.text, FONT_UI_BOLD) + 12;
        }
        text(x, ty, path, theme.text_dim, FONT_UI);
    }

    present();
}


/* ---------- events ---------- */

static void go_back(int delta)
{
    int to = history_pos + delta;

    if (to < 0 || to >= history_len)
        return;

    history_pos = to;
    load(history[to], 0);
}

static void scroll_by(int dy)
{
    int max = content_h - HEIGHT;

    scroll += dy;
    if (scroll > max) scroll = max;
    if (scroll < 0) scroll = 0;
}

static void click(int x, int y)
{
    int cy = BAR_H / 2;

    if (y < BAR_H)
    {
        if (inside(x, y, 12, cy - 17, 34, 34))
            go_back(-1);
        else if (inside(x, y, 48, cy - 17, 34, 34))
            go_back(1);
        else if (inside(x, y, 84, cy - 17, 34, 34))
            load(HOME, 1);
        else if (x >= 132)
        {
            /* Like other browsers: clicking the address starts a new one. */
            editing = 1;
            address[0] = 0;
            return;
        }
        editing = 0;
        return;
    }

    editing = 0;

    for (int i = 0; i < box_count; i++)
    {
        struct box *b = &boxes[i];

        if (b->link >= 0 && inside(x, y, b->x, b->y - scroll, b->w, b->h + 2))
        {
            char href[200];
            str_copy(href, pool + links[b->link], sizeof(href));
            load(href, 1);
            return;
        }
    }
}

static void key(int k)
{
    if (editing)
    {
        int n = str_len(address);

        if (k == '\n')
        {
            editing = 0;
            if (n)
                load(address, 1);
        }
        else if (k == 27)
            editing = 0;
        else if (k == '\b')
        {
            if (n)
                address[n - 1] = 0;
        }
        else if (k >= ' ' && k <= '~' && n < (int)sizeof(address) - 1)
        {
            address[n] = (char)k;
            address[n + 1] = 0;
        }
        return;
    }

    switch (k)
    {
    case KEY_DOWN: scroll_by(40); break;
    case KEY_UP: scroll_by(-40); break;
    case ' ': scroll_by(HEIGHT - BAR_H - 60); break;
    case '\b': case KEY_LEFT: go_back(-1); break;
    case KEY_RIGHT: go_back(1); break;
    default:
        /* Start typing an address straight away. */
        if (k > ' ' && k <= '~')
        {
            editing = 1;
            address[0] = (char)k;
            address[1] = 0;
        }
    }
}

int main(void)
{
    window(WIDTH, HEIGHT, "Web");
    get_theme(&theme);
    load(HOME, 1);
    draw();

    for (;;)
    {
        struct app_event e;

        wait_event(&e);

        switch (e.type)
        {
        case EVENT_APP_REDRAW:
            get_theme(&theme);
            layout();               /* colours live in the boxes */
            draw();
            break;

        case EVENT_APP_MOUSE_MOVE:
            mouse_x = e.x;
            mouse_y = e.y;
            draw();
            break;

        case EVENT_APP_MOUSE_DOWN:
            click(e.x, e.y);
            draw();
            break;

        case EVENT_APP_WHEEL:
            scroll_by(e.wheel * 48);
            draw();
            break;

        case EVENT_APP_KEY:
            key(e.key);
            draw();
            break;
        }
    }
}
