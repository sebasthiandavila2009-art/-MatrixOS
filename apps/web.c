/*
 * MatrixOS Web
 *
 * A small web browser. It opens pages from the internet (http:// and
 * https:// - the kernel fetches them in the background, encrypting with
 * TLS 1.3) and from the disk, lays them out and lets you follow links.
 * Typing words searches Google. Sites MatrixOS can't open directly can be
 * opened in a simplified form through FrogFind, a service that turns
 * modern pages into simple HTML for old computers.
 *
 * Understood: h1-h3, p, br, hr, a href, b/strong, i/em, u, ul/ol/li,
 * pre, code, title, plus &amp; &lt; &gt; &quot; &nbsp; &#39;. Anything
 * else is skipped (script and style contents too).
 *
 * Address bar: "example.com", "http://...", "home", "/Documents/page.html",
 * or some words to search the web. Enter to go.
 */
#include "matrix.h"

APP("Web", APP_ICON_WEB);

#define WIDTH     900
#define HEIGHT    600
#define BAR_H     58
#define MARGIN    40
#define MAX_PAGE  (512 * 1024)
#define MAX_BOXES 16000
#define MAX_LINKS 2000
#define POOL_SIZE 400000
#define URL_MAX   256
#define SEARCH    "https://www.google.com/search?q="
#define SIMPLIFY  "http://frogfind.com/read.php?a="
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

static char path[URL_MAX] = HOME;   /* the page shown: a disk path or http:// address */
static char history[32][URL_MAX];
static int history_len = 0, history_pos = -1;

static int editing = 0;
static char address[URL_MAX];

/* A page being fetched from the internet. */
static int loading = 0, loading_id = -1, loading_remember = 0;
static char loading_url[URL_MAX];
static struct app_fetch_info fetch_info;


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

    if (n > 1000)
    {
        /* Long runs of text: lay them out a piece at a time. */
        int cut = 900;
        while (cut > 700 && t[cut] != ' ' && t[cut] != '\n')
            cut--;
        add_text(t, cut, s);
        add_text(t + cut, n - cut, s);
        return;
    }

    /* Decode entities and turn common Unicode punctuation into ASCII. */
    for (int i = 0; i < n && len < 1016; i++)
    {
        unsigned char c = (unsigned char)t[i];

        if (c == '&')
        {
            static const struct { const char *name; const char *text; } ent[] = {
                { "amp;", "&" }, { "lt;", "<" }, { "gt;", ">" }, { "quot;", "\"" },
                { "nbsp;", " " }, { "apos;", "'" }, { "rsquo;", "'" }, { "lsquo;", "'" },
                { "ldquo;", "\"" }, { "rdquo;", "\"" }, { "mdash;", "-" }, { "ndash;", "-" },
                { "hellip;", "..." }, { "copy;", "(c)" }, { "reg;", "(R)" }, { "trade;", "(TM)" },
                { "middot;", "-" }, { "bull;", "-" }, { "laquo;", "<<" }, { "raquo;", ">>" },
                { "times;", "x" }, { "deg;", " deg" }, { "euro;", "EUR" }, { "pound;", "GBP" },
            };
            int done = 0;

            if (i + 2 < n && t[i + 1] == '#')
            {
                /* &#65; or &#x41; */
                int j = i + 2, v = 0, hex = t[j] == 'x' || t[j] == 'X';

                if (hex)
                    j++;
                while (j < n && j < i + 10 && t[j] != ';')
                {
                    int d = lower(t[j]);
                    v = hex ? v * 16 + (d <= '9' ? d - '0' : d - 'a' + 10) : v * 10 + (d - '0');
                    j++;
                }

                if (j < n && t[j] == ';')
                {
                    buf[len++] = v >= 32 && v < 127 ? (char)v : v == 8217 || v == 8216 ? '\''
                               : v == 8220 || v == 8221 ? '"' : v == 160 ? ' ' : v == 8211 || v == 8212 ? '-' : '?';
                    i = j;
                    continue;
                }
            }

            for (unsigned int e = 0; e < sizeof(ent) / sizeof(ent[0]) && !done; e++)
            {
                int k = str_len(ent[e].name);

                if (i + 1 + k <= n && starts_with(t + i + 1, ent[e].name))
                {
                    for (const char *x = ent[e].text; *x && len < 1016; x++)
                        buf[len++] = *x;
                    i += k;
                    done = 1;
                }
            }

            if (done)
                continue;
        }

        if (c >= 0x80)
        {
            /* UTF-8: a few common characters, the rest are skipped. */
            unsigned char c1 = i + 1 < n ? (unsigned char)t[i + 1] : 0;
            unsigned char c2 = i + 2 < n ? (unsigned char)t[i + 2] : 0;
            int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;

            if (c == 0xE2 && c1 == 0x80)
            {
                if (c2 == 0x98 || c2 == 0x99) buf[len++] = '\'';
                else if (c2 == 0x9C || c2 == 0x9D) buf[len++] = '"';
                else if (c2 == 0x93 || c2 == 0x94) buf[len++] = '-';
                else if (c2 == 0xA6) { buf[len++] = '.'; buf[len++] = '.'; buf[len++] = '.'; }
                else if (c2 == 0xA2) buf[len++] = '-';
            }
            else if (c == 0xC2 && c1 == 0xA0)
                buf[len++] = ' ';
            else if (c == 0xC3 && c1 >= 0x80 && c1 < 0xC0)
            {
                /* Accented letters: drop the accent. */
                static const char latin[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
                buf[len++] = latin[c1 - 0x80];
            }

            i += extra;
            continue;
        }

        buf[len++] = (char)c;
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
        else if (IS("h4") || IS("h5") || IS("h6") || IS("dt"))
        {
            gap(closing ? 2 : 8);
            s.bold = !closing;
        }
        else if (IS("svg") || IS("noscript") || IS("template") || IS("iframe") || IS("select") ||
                 IS("button") || IS("textarea"))
        {
            /* Things we can't show: skip what's inside. */
            if (!closing)
            {
                char end[16] = "</";
                int k = 0;
                while (name[k] && name[k] != ' ' && name[k] != '>' && k < 12)
                {
                    end[2 + k] = name[k];
                    k++;
                }
                end[2 + k] = 0;
                while (*p && !starts_with(p, end))
                    p++;
            }
        }
        else if (IS("img"))
        {
            char alt[64];
            if (attribute(tag, n, "alt", alt, sizeof(alt)) && alt[0])
            {
                struct style img = s;
                img.italic = 1;
                pending_space = cursor_x > line_start;
                add_word("[", 1, &img);
                add_text(alt, str_len(alt), &img);
                add_word("]", 1, &img);
            }
        }
        else if (IS("td") || IS("th"))
            pending_space = cursor_x > line_start;
        else if (IS("div") || IS("section") || IS("header") || IS("footer") || IS("center") ||
                 IS("tr") || IS("table") || IS("article") || IS("nav") || IS("main") ||
                 IS("blockquote") || IS("dd") || IS("form") || IS("figure") || IS("aside"))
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

static int is_web(const char *p)
{
    return starts_with(p, "http://") || starts_with(p, "https://");
}

/* "http://host" part of an address. */
static void site_of(const char *url, char *out, int max)
{
    int i = 0, slashes = 0;

    while (url[i] && i < max - 1)
    {
        if (url[i] == '/' && ++slashes == 3)
            break;
        out[i] = url[i];
        i++;
    }
    out[i] = 0;
}

/* Everything up to and including the last "/" (not counting ?query). */
static void folder_of(const char *p, char *out, int max)
{
    int slash = 0, start = is_web(p) ? 8 : 0;

    for (int i = 0; p[i] && p[i] != '?' && p[i] != '#'; i++)
        if (p[i] == '/' && i >= start)
            slash = i;

    if (is_web(p) && slash < start)
    {
        site_of(p, out, max);
        str_append(out, "/", max);
        return;
    }

    str_copy(out, p, slash + 1 < max ? slash + 2 : max);
}

/* Tidy "a/b/../c/./d" into "a/c/d". */
static void tidy(char *url)
{
    int start = 0;

    if (is_web(url))
        while (url[start] && start < 9)
            start++;
    while (url[start] && url[start] != '/')
        start++;

    char *p = url + start;
    int i = 0, o = 0;

    while (p[i] && p[i] != '?' && p[i] != '#')
    {
        if (p[i] == '/' && p[i + 1] == '.' && (p[i + 2] == '/' || !p[i + 2]))
        {
            i += 2;
            continue;
        }
        if (p[i] == '/' && p[i + 1] == '.' && p[i + 2] == '.' && (p[i + 3] == '/' || !p[i + 3]))
        {
            while (o > 0 && p[--o] != '/')
                ;
            i += 3;
            continue;
        }
        p[o++] = p[i++];
    }

    while (p[i])
        p[o++] = p[i++];
    p[o] = 0;

    if (!p[0])
    {
        p[0] = '/';
        p[1] = 0;
    }
}

/* A link on the page `from` -> a full address. */
static void resolve_link(const char *href, const char *from, char *out, int max)
{
    if (is_web(href) || href[0] == 0)
        str_copy(out, href, max);
    else if (href[0] == '/' && href[1] == '/')
    {
        str_copy(out, starts_with(from, "https:") ? "https:" : "http:", max);
        str_append(out, href, max);
    }
    else if (href[0] == '/')
    {
        if (is_web(from))
        {
            site_of(from, out, max);
            str_append(out, href, max);
        }
        else
            str_copy(out, href, max);
    }
    else if (href[0] == '?')
    {
        int i = 0;
        str_copy(out, from, max);
        while (out[i] && out[i] != '?')
            i++;
        out[i] = 0;
        str_append(out, href, max);
    }
    else
    {
        folder_of(from, out, max);
        str_append(out, href, max);
    }

    tidy(out);
}

/* What was typed in the address bar -> an address. */
static void from_address_bar(const char *typed, char *out, int max)
{
    int has_space = contains(typed, " "), has_dot = contains(typed, ".");

    if (is_web(typed) || typed[0] == '/')
    {
        str_copy(out, typed, max);
        return;
    }

    if (has_space || !has_dot)
    {
        /* Built-in pages by name, otherwise search the web. */
        if (!has_space)
        {
            static const char *const pages[] = { "home", "apps", "terminal", "make", "about" };
            for (unsigned int i = 0; i < sizeof(pages) / sizeof(pages[0]); i++)
                if (str_eq(typed, pages[i]))
                {
                    str_copy(out, "/System/Web/", max);
                    str_append(out, typed, max);
                    str_append(out, ".html", max);
                    return;
                }
        }

        str_copy(out, SEARCH, max);
        int o = str_len(out);
        for (const char *t = typed; *t && o < max - 4; t++)
        {
            char c = *t;
            if (c == ' ')
                out[o++] = '+';
            else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                     c == '-' || c == '.' || c == '_')
                out[o++] = c;
            else
            {
                static const char hex[] = "0123456789ABCDEF";
                out[o++] = '%';
                out[o++] = hex[(c >> 4) & 15];
                out[o++] = hex[c & 15];
            }
        }
        out[o] = 0;
        return;
    }

    /* A file next to the current disk page, or a website. */
    if (!is_web(path) && (contains(typed, ".html") || contains(typed, ".htm") || contains(typed, ".txt")) &&
        !contains(typed, "/"))
    {
        resolve_link(typed, path, out, max);
        return;
    }

    str_copy(out, "https://", max);
    str_append(out, typed, max);
}

static void remember(const char *where)
{
    if (history_pos < 31)
        history_pos++;
    else
        for (int i = 0; i < 31; i++)
            str_copy(history[i], history[i + 1], URL_MAX);

    str_copy(history[history_pos], where, URL_MAX);
    history_len = history_pos + 1;
}

static void shown(const char *where, int keep)
{
    str_copy(path, where, sizeof(path));
    scroll = 0;
    layout();

    if (keep)
        remember(where);
}

/* Escape text for putting inside an HTML page we make ourselves. */
static void add_escaped(char *out, const char *text, int max)
{
    int o = str_len(out);

    for (; *text && o < max - 7; text++)
    {
        const char *rep = *text == '<' ? "&lt;" : *text == '>' ? "&gt;" : *text == '&' ? "&amp;"
                        : *text == '"' ? "&quot;" : 0;
        if (rep)
            while (*rep)
                out[o++] = *rep++;
        else
            out[o++] = *text;
    }
    out[o] = 0;
}

static void error_page(const char *heading, const char *message, const char *url)
{
    char *pg = page;

    str_copy(pg, "<title>", MAX_PAGE);
    add_escaped(pg, heading, MAX_PAGE);
    str_append(pg, "</title><h1>", MAX_PAGE);
    add_escaped(pg, heading, MAX_PAGE);
    str_append(pg, "</h1><p>", MAX_PAGE);
    add_escaped(pg, message, MAX_PAGE);
    str_append(pg, "</p>", MAX_PAGE);

    if (url && is_web(url) && !starts_with(url, SIMPLIFY))
    {
        str_append(pg, "<p>MatrixOS can open a <b>simplified version</b> of it through FrogFind: <a href=\"",
                   MAX_PAGE);
        str_append(pg, SIMPLIFY, MAX_PAGE);
        add_escaped(pg, url, MAX_PAGE);
        str_append(pg, "\">open the simple version</a>.</p>", MAX_PAGE);
    }

    str_append(pg, "<hr><p>Try <a href=\"https://www.google.com/\">Google</a>, "
                   "<a href=\"https://en.wikipedia.org/\">Wikipedia</a>, or the "
                   "<a href=\"/System/Web/home.html\">start page</a>.</p>", MAX_PAGE);
}

static void load(const char *where, int keep)
{
    char target[URL_MAX];

    str_copy(target, where, sizeof(target));
    tidy(target);
    loading = 0;

    if (is_web(target))
    {
        loading_id = net_fetch(target);
        loading = 1;
        loading_remember = keep;
        str_copy(loading_url, target, sizeof(loading_url));
        set_timer(15);
        return;
    }

    int size = file_read(target, page, MAX_PAGE);

    if (size == -2)
        error_page("That's a folder", "Type the name of an .html file inside it.", 0);
    else if (size < 0)
        error_page("Page not found", "There's no page at that address on this computer.", 0);
    else
        page[size] = 0;

    shown(target, keep);
}

/* The internet page arrived (or didn't). */
static void finish_load(void)
{
    int n = net_result(loading_id, &fetch_info, page, MAX_PAGE);

    if (fetch_info.state == FETCH_LOADING)
        return;

    loading = 0;
    set_timer(0);

    if (fetch_info.state == FETCH_FAILED)
    {
        error_page("Couldn't open this page", fetch_info.error,
                   fetch_info.location[0] ? fetch_info.location : fetch_info.url);
    }
    else if (fetch_info.type[0] && !contains(fetch_info.type, "html") && !contains(fetch_info.type, "text"))
    {
        error_page("Can't show this kind of file",
                   "It isn't a web page (it might be a picture or a download).", 0);
    }
    else
    {
        if (n < 0) n = 0;
        if (n > MAX_PAGE) n = MAX_PAGE;
        page[n] = 0;

        /* Plain text: show it as it is. */
        if (fetch_info.type[0] && !contains(fetch_info.type, "html"))
        {
            static const char pre[] = "<pre>";
            int k = str_len(pre);

            if (n + k + 7 > MAX_PAGE)
                n = MAX_PAGE - k - 7;
            for (int i = n; i >= 0; i--)
                page[i + k] = page[i];
            for (int i = 0; i < k; i++)
                page[i] = pre[i];
            str_append(page, "</pre>", MAX_PAGE);
        }

        if (fetch_info.status >= 400 && !n)
            error_page("The site says there's a problem", "It answered with an error.", 0);
    }

    shown(fetch_info.url[0] ? fetch_info.url : loading_url, loading_remember);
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
    else if (loading)
    {
        char line[URL_MAX + 40], num[12];
        struct app_fetch_info info;

        net_result(loading_id, &info, 0, 0);
        str_copy(line, "Loading ", sizeof(line));
        str_append(line, loading_url, sizeof(line));

        if (info.length > 0)
        {
            str_append(line, "   ", sizeof(line));
            str_number(num, (info.length + 1023) / 1024);
            str_append(line, num, sizeof(line));
            str_append(line, " KB", sizeof(line));
        }

        text(ax + 18, ty, line, theme.text_dim, FONT_UI);

        /* A moving bar under the toolbar. */
        int t = (int)(ticks() / 2 % 100);
        fill(t * WIDTH / 100 - 120, BAR_H - 3, 240, 3, theme.accent, 255);
    }
    else
    {
        /* Page title, then the path in grey. */
        int x = ax + 18;

        /* Encrypted pages: a small label (the site's certificate isn't checked yet). */
        int label_w = 0;

        if (starts_with(path, "https://"))
        {
            const char *label = "Encrypted";
            label_w = text_width(label, FONT_SMALL) + 20;
            int lx = ax + aw - label_w - 10;
            round_rect(lx, ay + 7, label_w, ah - 14, (ah - 14) / 2, 0x2FB463, theme.light ? 50 : 60);
            text(lx + 10, ay + (ah - font_height(FONT_SMALL)) / 2, label, 0x2FB463, FONT_SMALL);
        }

        if (title[0])
        {
            x = text(x, ty, title, theme.text, FONT_UI_BOLD) + 12;
        }

        /* Keep a long address inside the bar. */
        const char *shown_path = path;
        while (shown_path[1] && x + text_width(shown_path, FONT_UI) > ax + aw - label_w - 24)
            shown_path++;
        if (x < ax + aw - label_w - 60)
            text(x, ty, shown_path, theme.text_dim, FONT_UI);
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
            char href[URL_MAX];

            if (pool[links[b->link]] == '#')
                return;                     /* a jump within the page */

            resolve_link(pool + links[b->link], path, href, sizeof(href));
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
            {
                char where[URL_MAX];
                from_address_bar(address, where, sizeof(where));
                load(where, 1);
            }
        }
        else if (k == KEY_PASTE)
        {
            char clip[URL_MAX];
            int len = clipboard_get(clip, sizeof(clip));

            for (int i = 0; i < len && n < URL_MAX - 1 && clip[i] != '\n'; i++)
                if (clip[i] >= ' ' && clip[i] <= '~')
                    address[n++] = clip[i];
            address[n] = 0;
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
    case KEY_PAGE_DOWN: scroll_by(HEIGHT - BAR_H - 60); break;
    case KEY_PAGE_UP: scroll_by(-(HEIGHT - BAR_H - 60)); break;
    case KEY_HOME: scroll = 0; break;
    case KEY_END: scroll_by(content_h); break;
    case KEY_COPY:
        clipboard_set(path, str_len(path));
        break;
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

    /* Opened with a page (double-clicked in Files)? Show that. */
    char start[URL_MAX];
    load(get_arg(start, sizeof(start)) > 0 ? start : HOME, 1);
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

        case EVENT_APP_NET:
            if (loading && e.key == loading_id)
                finish_load();
            draw();
            break;

        case EVENT_APP_TIMER:
            if (loading)
                draw();                     /* progress */
            break;
        }
    }
}
