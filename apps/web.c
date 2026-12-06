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

APP_WITH_MEMORY("Web", APP_ICON_WEB, 24);

#define WIDTH     900
#define HEIGHT    600
#define BAR_H     58
#define MARGIN    40
#define MAX_PAGE  (512 * 1024)
#define MAX_BOXES 16000
#define MAX_LINKS 2000
#define POOL_SIZE 400000
#define URL_MAX   512
#define SEARCH    "https://www.google.com/search?q="
#define SIMPLIFY  "http://frogfind.com/read.php?a="
#define HOME      "/System/Web/home.html"

enum { BOX_TEXT, BOX_RULE, BOX_BULLET, BOX_BACK, BOX_INPUT, BOX_BUTTON, BOX_CHECK, BOX_SELECT, BOX_IMAGE };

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

/* ---------- forms ---------- */

#define MAX_FORMS   64
#define MAX_FIELDS  160
#define MAX_OPTIONS 800
#define VALUE_MAX   256

enum { FIELD_TEXT, FIELD_PASSWORD, FIELD_HIDDEN, FIELD_SUBMIT, FIELD_CHECK, FIELD_RADIO,
       FIELD_TEXTAREA, FIELD_SELECT };

struct form
{
    int action;                 /* pool offset of the action address, -1 = this page */
    int post;
};

struct field
{
    short form;                 /* -1 = not inside a form */
    unsigned char type, checked;
    int name, placeholder;      /* pool offsets, -1 = none */
    int box;                    /* where it's drawn, -1 = hidden */
    int first_option, options;  /* <select>: option_value/option_text indexes */
    int chosen;
    int label;                  /* <button>'s text, -1 = use value */
    char value[VALUE_MAX];
};

static struct form forms[MAX_FORMS];
static int form_count, current_form;
static struct field fields[MAX_FIELDS];
static int field_count;
static int fields_fresh = 1;        /* a new page: take values from the HTML */
static int option_value[MAX_OPTIONS], option_text[MAX_OPTIONS];
static int option_count;
static int focus = -1;              /* field being typed in */
static int pressed_button = -1;

/* ---------- pictures on the page ---------- */

#define MAX_IMAGES 80
#define IMG_URL    384

enum { IMG_WAITING, IMG_LOADING, IMG_READY, IMG_FAILED };

struct webimg
{
    char url[IMG_URL];
    int data_at, data_len;      /* data: pictures: where the base64 text is in the page */
    short attr_w, attr_h;       /* width= / height= (0 = not given) */
    int nat_w, nat_h;           /* its real size, once known */
    int state;
    struct pic pic;
};

static struct webimg images[MAX_IMAGES];
static int image_count_on_page;
static int img_fetch_id = -1, img_loading = -1;
static int relayout_needed = 0;
static u32 page_memory;             /* app memory from here on belongs to this page */

/* https: was the site confirmed? 1 yes, 0 no (you chose to go on), -1 not https */
static int page_secure = -1;
static char page_security[96];
static char exceptions[16][96];         /* sites you opened anyway, this session */
static int exception_count;
static char warned_url[URL_MAX];

/* A file that isn't a web page (a picture or a download), to save. */
static unsigned char *download;
static int download_length;
static char download_name[64];

static char path[URL_MAX] = HOME;   /* the page shown: a disk path or http:// address */
static char history[32][URL_MAX];
static int history_len = 0, history_pos = -1;

static int editing = 0;
static char address[URL_MAX];

/* A page being fetched from the internet. */
static int loading = 0, loading_id = -1, loading_remember = 0;
static char loading_url[URL_MAX];
static struct app_fetch_info fetch_info;


static void resolve_link(const char *href, const char *from, char *out, int max);
static int is_web(const char *p);
static void next_picture(void);
static void file_page(const char *url, int keep);
struct webimg;
static int store_picture(struct webimg *im, u32 mark, unsigned char *data, int length, int keep_data);
static void relayout(void);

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
static int line_first_box, line_pad;    /* for lines with form boxes in them */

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
    line_first_box = box_count;
    line_pad = 0;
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

    /* Very long: a piece at a time. */
    if (n > 127 && !s->pre)
    {
        add_word(w, 100, s);
        add_word(w + 100, n - 100, s);
        return;
    }
    if (n > 127)
        n = 127;
    for (int i = 0; i < n; i++)
        word[i] = w[i];
    word[n] = 0;

    int width = text_width(word, font);

    /* Longer than a whole line (a long link, say): split it where it fills the line. */
    if (width > right_edge - left_edge() && n > 1 && !s->pre)
    {
        int room = right_edge - (cursor_x > line_start ? cursor_x + text_width(" ", font) : cursor_x);
        if (room < 40)
        {
            new_line();
            room = right_edge - cursor_x;
        }
        /* The most characters that fit (binary search). */
        int lo = 1, hi = n - 1;
        while (lo < hi)
        {
            int mid = (lo + hi + 1) / 2;
            char c = word[mid];
            word[mid] = 0;
            int fits = text_width(word, font) <= room;
            word[mid] = c;
            if (fits)
                lo = mid;
            else
                hi = mid - 1;
        }
        int cut = lo;
        add_word(w, cut, s);
        add_word(w + cut, n - cut, s);
        return;
    }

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

/* Decode entities and turn common Unicode punctuation into ASCII. */
static int decode(const char *t, int n, char *buf, int max)
{
    int len = 0;

    for (int i = 0; i < n && len < max; i++)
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
                    for (const char *x = ent[e].text; *x && len < max; x++)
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

    buf[len] = 0;
    return len;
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

    len = decode(t, n, buf, 1016);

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
        if (starts_with(tag + i, name) && (tag[i + k] == '=' || tag[i + k] == ' ') &&
            (i == 0 || tag[i - 1] == ' ' || tag[i - 1] == '\n' || tag[i - 1] == '\t' ||
             tag[i - 1] == '"' || tag[i - 1] == '\''))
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

/* An attribute that's there without a value, like `checked` or `selected`. */
static int has_attr(const char *tag, int n, const char *name)
{
    int k = str_len(name);

    for (int i = 1; i + k <= n; i++)
    {
        char before = tag[i - 1], after = i + k < n ? tag[i + k] : '>';

        if ((before == ' ' || before == '\n' || before == '\t' || before == '"' || before == '\'') &&
            starts_with(tag + i, name) &&
            (after == ' ' || after == '=' || after == '>' || after == '/' || after == '\n' || i + k == n))
            return 1;
    }
    return 0;
}

/* An attribute with entities decoded (&amp; -> &). */
static int attribute_text(const char *tag, int n, const char *name, char *out, int max)
{
    char raw[VALUE_MAX + 64];

    if (!attribute(tag, n, name, raw, sizeof(raw)))
        return 0;
    decode(raw, str_len(raw), out, max - 4);
    return 1;
}

/* Put a box of w x h into the line of text, like a word. */
static void place_inline(int w, int h)
{
    int space = pending_space ? 6 : 0;

    if (cursor_x + space + w > right_edge && cursor_x > line_start)
    {
        new_line();
        space = 0;
    }
    cursor_x += space;

    /* Taller than text: move this line down so the box fits above it. */
    int fh = font_height(FONT_UI), pad = (h - fh) / 2 + 3;

    if (pad > line_pad)
    {
        for (int i = line_first_box; i < box_count; i++)
            boxes[i].y = (short)(boxes[i].y + pad - line_pad);
        cursor_y += pad - line_pad;
        line_pad = pad;
    }
    if ((h + fh) / 2 + 7 > line_h)
        line_h = (h + fh) / 2 + 7;
}

static int new_field(int type, const char *tag, int n)
{
    if (field_count >= MAX_FIELDS)
        return -1;

    int i = field_count++;
    struct field *f = &fields[i];
    char buf[VALUE_MAX];

    f->form = (short)current_form;
    f->type = (unsigned char)type;
    f->box = -1;
    f->options = 0;
    f->label = -1;
    f->name = attribute_text(tag, n, "name", buf, sizeof(buf)) ? pool_add(buf, str_len(buf)) : -1;
    f->placeholder = attribute_text(tag, n, "placeholder", buf, sizeof(buf)) ? pool_add(buf, str_len(buf))
                   : attribute_text(tag, n, "aria-label", buf, sizeof(buf)) ? pool_add(buf, str_len(buf)) : -1;

    if (fields_fresh)
    {
        f->checked = (unsigned char)has_attr(tag, n, "checked");
        f->chosen = 0;
        if (!attribute_text(tag, n, "value", f->value, sizeof(f->value)))
            f->value[0] = 0;
    }
    return i;
}

/* The box that shows field i; its number goes in `text`. */
static void field_box(int type, int i, int w, int h)
{
    place_inline(w, h);

    struct box *b = add_box(type, cursor_x, cursor_y + (font_height(FONT_UI) - h) / 2, w, h, theme.text);

    if (b && i >= 0)
    {
        b->text = i;
        fields[i].box = box_count - 1;
    }
    cursor_x += w;
    pending_space = 1;
}

/* A <form>, <input>, <button>, <textarea> or <select> tag. p points after the tag;
   returns where to carry on. */
static const char *form_tag(const char *name, const char *tag, int n, int closing, const char *p)
{
    char buf[VALUE_MAX];
    #define NAMED(t) (starts_with(name, t) && (name[str_len(t)] == ' ' || name[str_len(t)] == '>' || \
                      name[str_len(t)] == '/' || name + str_len(t) == tag + n))

    if (NAMED("form"))
    {
        if (closing)
            current_form = -1;
        else if (form_count < MAX_FORMS)
        {
            struct form *f = &forms[form_count];
            f->action = attribute_text(tag, n, "action", buf, sizeof(buf)) && buf[0]
                      ? pool_add(buf, str_len(buf)) : -1;
            f->post = attribute(tag, n, "method", buf, sizeof(buf)) && starts_with(buf, "post");
            current_form = form_count++;
            new_line();
        }
        return p;
    }

    if (closing)
        return p;

    if (NAMED("input"))
    {
        char type[24] = "text";
        attribute(tag, n, "type", type, sizeof(type));

        if (starts_with(type, "hidden"))
            new_field(FIELD_HIDDEN, tag, n);
        else if (starts_with(type, "submit") || starts_with(type, "image") || starts_with(type, "button"))
        {
            int i = new_field(starts_with(type, "button") ? FIELD_HIDDEN : FIELD_SUBMIT, tag, n);
            if (i < 0)
                return p;
            if (starts_with(type, "button"))
                fields[i].name = -1;            /* only for scripts */
            if (!fields[i].value[0])
                str_copy(fields[i].value, attribute_text(tag, n, "alt", buf, sizeof(buf)) && buf[0]
                         ? buf : "Submit", VALUE_MAX);
            fields[i].type = FIELD_SUBMIT;
            field_box(BOX_BUTTON, i, text_width(fields[i].value, FONT_UI_BOLD) + 32, 34);
        }
        else if (starts_with(type, "checkbox") || starts_with(type, "radio"))
        {
            int i = new_field(type[0] == 'r' || type[0] == 'R' ? FIELD_RADIO : FIELD_CHECK, tag, n);
            if (i >= 0 && fields_fresh && !fields[i].value[0])
                str_copy(fields[i].value, "on", VALUE_MAX);
            field_box(BOX_CHECK, i, 18, 18);
        }
        else if (!starts_with(type, "reset") && !starts_with(type, "file"))
        {
            int i = new_field(starts_with(type, "password") ? FIELD_PASSWORD : FIELD_TEXT, tag, n);
            int w = 300;

            if (attribute(tag, n, "size", buf, sizeof(buf)))
            {
                int size = 0;
                for (int k = 0; buf[k] >= '0' && buf[k] <= '9'; k++)
                    size = size * 10 + buf[k] - '0';
                if (size)
                    w = size * 9 + 24;
            }
            if (w < 140) w = 140;
            if (w > right_edge - left_edge()) w = right_edge - left_edge();
            field_box(BOX_INPUT, i, w, 34);
        }
        return p;
    }

    if (NAMED("button"))
    {
        /* <button>Label</button>: the label is the text inside. */
        const char *start = p;
        while (*p && !starts_with(p, "</button"))
            p++;

        char type[16] = "submit";
        attribute(tag, n, "type", type, sizeof(type));

        char label[96];
        int len = 0;
        for (const char *q = start; q < p && len < 90; q++)
        {
            if (*q == '<')
            {
                while (q < p && *q != '>')
                    q++;
                continue;
            }
            if ((*q == ' ' || *q == '\n' || *q == '\t') && (len == 0 || label[len - 1] == ' '))
                continue;
            label[len++] = *q == '\n' || *q == '\t' ? ' ' : *q;
        }
        while (len && label[len - 1] == ' ')
            len--;
        label[len] = 0;
        decode(label, len, buf, 92);
        if (!buf[0])
        {
            attribute_text(tag, n, "aria-label", buf, sizeof(buf));
            if (!buf[0])
                str_copy(buf, "Submit", sizeof(buf));
        }

        if (starts_with(type, "submit"))
        {
            int i = new_field(FIELD_SUBMIT, tag, n);
            if (i >= 0)
            {
                fields[i].label = pool_add(buf, str_len(buf));
                field_box(BOX_BUTTON, i, text_width(buf, FONT_UI_BOLD) + 32, 34);
            }
        }
        return p;
    }

    if (NAMED("textarea"))
    {
        const char *start = p;
        while (*p && !starts_with(p, "</textarea"))
            p++;

        int i = new_field(FIELD_TEXTAREA, tag, n);
        if (i < 0)
            return p;
        if (fields_fresh)
        {
            int len = (int)(p - start);
            if (len > VALUE_MAX - 8)
                len = VALUE_MAX - 8;
            decode(start, len, fields[i].value, VALUE_MAX - 4);
        }

        int rows = 3;
        if (attribute(tag, n, "rows", buf, sizeof(buf)) && buf[0] >= '1' && buf[0] <= '9')
            rows = buf[0] - '0';
        new_line();
        field_box(BOX_INPUT, i, right_edge - left_edge() < 520 ? right_edge - left_edge() : 520,
                  rows * 22 + 14);
        new_line();
        return p;
    }

    if (NAMED("select"))
    {
        int i = new_field(FIELD_SELECT, tag, n);
        const char *end = p;
        while (*end && !starts_with(end, "</select"))
            end++;
        if (i < 0)
            return end;

        struct field *f = &fields[i];
        f->first_option = option_count;
        int widest = 60, selected = -1;

        /* Each <option value="...">Text</option> */
        while (p < end)
        {
            if (*p == '<' && starts_with(p + 1, "option") && option_count < MAX_OPTIONS)
            {
                const char *otag = p + 1;
                while (p < end && *p != '>')
                    p++;
                int on = (int)(p - otag);
                p++;

                const char *text_start = p;
                while (p < end && *p != '<')
                    p++;

                char label[96];
                decode(text_start, (int)(p - text_start) < 90 ? (int)(p - text_start) : 90, label, 92);
                /* trim */
                int a = 0, z = str_len(label);
                while (label[a] == ' ' || label[a] == '\n') a++;
                while (z > a && (label[z - 1] == ' ' || label[z - 1] == '\n')) z--;
                label[z] = 0;

                if (!attribute_text(otag, on, "value", buf, sizeof(buf)))
                    str_copy(buf, label + a, sizeof(buf));

                option_text[option_count] = pool_add(label + a, z - a);
                option_value[option_count] = pool_add(buf, str_len(buf));
                if (has_attr(otag, on, "selected") && selected < 0)
                    selected = f->options;
                int w = text_width(label + a, FONT_UI);
                if (w > widest) widest = w;
                option_count++;
                f->options++;
            }
            else
                p++;
        }

        if (fields_fresh)
            f->chosen = selected < 0 ? 0 : selected;
        if (f->options)
            field_box(BOX_SELECT, i, widest + 56 < 420 ? widest + 56 : 420, 34);
        return end;
    }

    return p;
    #undef NAMED
}

/* name=value&... for sending a form (spaces become +, the rest %XX). */
static void add_encoded(char *out, const char *text, int max)
{
    static const char hex[] = "0123456789ABCDEF";
    int o = str_len(out);

    for (; *text && o < max - 4; text++)
    {
        unsigned char c = (unsigned char)*text;

        if (c == ' ')
            out[o++] = '+';
        else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                 c == '-' || c == '.' || c == '_' || c == '*')
            out[o++] = (char)c;
        else
        {
            out[o++] = '%';
            out[o++] = hex[c >> 4];
            out[o++] = hex[c & 15];
        }
    }
    out[o] = 0;
}

static const char *field_value(struct field *f)
{
    if (f->type == FIELD_SELECT)
        return f->options ? pool + option_value[f->first_option + f->chosen] : "";
    return f->value;
}

/* The number in an attribute like width="120" (0 if missing or a percentage). */
static int number_attr(const char *tag, int n, const char *name)
{
    char buf[16];
    int v = 0, k = 0;

    if (!attribute(tag, n, name, buf, sizeof(buf)))
        return 0;
    while (buf[k] == ' ')
        k++;
    for (; buf[k] >= '0' && buf[k] <= '9' && v < 100000; k++)
        v = v * 10 + buf[k] - '0';
    return buf[k] == '%' ? 0 : v;
}

/* How big image i shows: its own size, or width=/height=, kept inside the page. */
static void image_size_shown(struct webimg *im, int *w, int *h)
{
    int nw = im->nat_w, nh = im->nat_h, aw = im->attr_w, ah = im->attr_h;
    int room = right_edge - left_edge();

    *w = *h = 0;
    if (aw && ah)
    {
        *w = aw;
        *h = ah;
    }
    else if (nw && nh)
    {
        if (aw)
        {
            *w = aw;
            *h = aw * nh / nw;
        }
        else if (ah)
        {
            *h = ah;
            *w = ah * nw / nh;
        }
        else
        {
            *w = nw;
            *h = nh;
        }
    }
    else
        return;

    if (*w > room)
    {
        *h = *h * room / *w;
        *w = room;
    }
    if (*w < 1) *w = 1;
    if (*h < 1) *h = 1;
}

static void image_tag(const char *tag, int n, struct style *st)
{
    char src[IMG_URL], alt[96];

    if ((!attribute(tag, n, "src", src, sizeof(src)) || !src[0] || starts_with(src, "data:image/gif") ||
         starts_with(src, "data:image/svg")) && !attribute(tag, n, "data-src", src, sizeof(src)))
        src[0] = 0;
    if (!attribute_text(tag, n, "alt", alt, sizeof(alt)))
        alt[0] = 0;

    int aw = number_attr(tag, n, "width"), ah = number_attr(tag, n, "height");
    int idx = -1;

    /* Tracking pixels and SVG pictures aren't worth showing. */
    int skip = !src[0] || (aw && aw <= 2) || (ah && ah <= 2) || contains(src, ".svg");

    if (!skip && image_count_on_page < MAX_IMAGES)
    {
        idx = image_count_on_page++;
        struct webimg *im = &images[idx];

        if (fields_fresh)
        {
            im->data_at = im->data_len = 0;
            if (starts_with(src, "data:"))
            {
                /* The picture is in the page itself, after "base64,". */
                str_copy(im->url, "data:", IMG_URL);
                for (int k = 0; k + 7 < n; k++)
                    if (starts_with(tag + k, "base64,"))
                    {
                        int e = k + 7;
                        while (e < n && tag[e] != '"' && tag[e] != '\'' && tag[e] != ' ' && tag[e] != '>')
                            e++;
                        im->data_at = (int)(tag + k + 7 - page);
                        im->data_len = e - (k + 7);
                        break;
                    }
            }
            else
                resolve_link(src, path, im->url, IMG_URL);
            im->attr_w = (short)aw;
            im->attr_h = (short)ah;
            im->nat_w = im->nat_h = 0;
            im->state = IMG_WAITING;
            im->pic.pixels = 0;
        }
    }

    int w = 0, h = 0;
    if (idx >= 0 && images[idx].state != IMG_FAILED)
        image_size_shown(&images[idx], &w, &h);

    if (idx >= 0 && w && h)
    {
        place_inline(w, h);
        struct box *b = add_box(BOX_IMAGE, cursor_x, cursor_y + (font_height(FONT_UI) - h) / 2, w, h, 0);
        if (b)
        {
            b->text = idx;
            b->link = (short)st->link;
        }
        cursor_x += w;
        pending_space = 1;
    }
    else if (alt[0] && (idx < 0 || images[idx].state == IMG_FAILED || !src[0]))
    {
        /* No picture (yet): its description, in brackets. */
        struct style img = *st;
        img.italic = 1;
        pending_space = cursor_x > line_start;
        add_word("[", 1, &img);
        add_text(alt, str_len(alt), &img);
        add_word("]", 1, &img);
    }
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
    line_first_box = 0;
    line_pad = 0;
    image_count_on_page = 0;
    form_count = 0;
    current_form = -1;
    field_count = 0;
    option_count = 0;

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
        else if (IS("form") || IS("input") || IS("button") || IS("textarea") || IS("select"))
            p = form_tag(name, tag, n, closing, p);
        else if (IS("svg") || IS("noscript") || IS("template") || IS("iframe"))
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
            image_tag(tag, n, &s);
        else if (IS("td") || IS("th"))
            pending_space = cursor_x > line_start;
        else if (IS("div") || IS("section") || IS("header") || IS("footer") || IS("center") ||
                 IS("tr") || IS("table") || IS("article") || IS("nav") || IS("main") ||
                 IS("blockquote") || IS("dd") || IS("figure") || IS("aside"))
            new_line();
    }

    new_line();
    content_h = cursor_y + 30;
    fields_fresh = 0;
    if (focus >= field_count)
        focus = -1;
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
    if (starts_with(href, "file:"))
        str_copy(out, href + 5, max);           /* a page on this computer */
    else if (is_web(href) || href[0] == 0)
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
    fields_fresh = 1;
    focus = -1;
    img_loading = -1;
    img_fetch_id = -1;
    relayout_needed = 0;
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
                   "<a href=\"file:/System/Web/home.html\">start page</a>.</p>", MAX_PAGE);
}

static void load_post(const char *where, int keep, const char *post)
{
    char target[URL_MAX];

    str_copy(target, where, sizeof(target));
    tidy(target);
    loading = 0;
    img_loading = -1;               /* a new fetch replaces a picture being fetched */

    if (is_web(target))
    {
        loading_id = post ? net_post(target, post) : net_fetch(target);
        loading = 1;
        loading_remember = keep;
        str_copy(loading_url, target, sizeof(loading_url));
        set_timer(15);
        return;
    }

    for (int i = 0; target[i]; i++)         /* a page on the disk: no ?query */
        if (target[i] == '?')
            target[i] = 0;

    mem_release(page_memory);
    download = 0;
    page_secure = -1;

    if (pic_name(target))
    {
        file_page(target, keep);            /* a picture on the disk */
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
    next_picture();
}

static void load(const char *where, int keep)
{
    load_post(where, keep, 0);
}

/* Send form `form` (from button `button`, or -1 for Enter in a text box). */
static void submit(int form, int button)
{
    static char data[1536];
    char url[URL_MAX];

    data[0] = 0;

    /* Enter: browsers send the form's first button too. */
    if (button < 0)
        for (int i = 0; i < field_count; i++)
            if (fields[i].form == form && fields[i].type == FIELD_SUBMIT)
            {
                button = i;
                break;
            }

    for (int i = 0; i < field_count; i++)
    {
        struct field *f = &fields[i];

        if (f->form != form || f->name < 0 || !pool[f->name])
            continue;
        if ((f->type == FIELD_SUBMIT && i != button) ||
            ((f->type == FIELD_CHECK || f->type == FIELD_RADIO) && !f->checked))
            continue;

        if (data[0])
            str_append(data, "&", sizeof(data));
        add_encoded(data, pool + f->name, sizeof(data));
        str_append(data, "=", sizeof(data));
        add_encoded(data, field_value(f), sizeof(data));
    }

    /* Where it goes: the action, or this page. */
    int action = form >= 0 ? forms[form].action : -1;
    resolve_link(action >= 0 ? pool + action : path, path, url, sizeof(url));

    if (form >= 0 && forms[form].post)
    {
        load_post(url, 1, data);
        return;
    }

    for (int i = 0; url[i]; i++)
        if (url[i] == '?' || url[i] == '#')
        {
            url[i] = 0;
            break;
        }
    str_append(url, "?", sizeof(url));
    str_append(url, data, sizeof(url));
    load(url, 1);
}

/* The internet page arrived (or didn't). */
static void finish_load(void)
{
    int n = net_result(loading_id, &fetch_info, page, MAX_PAGE);

    if (fetch_info.state == FETCH_LOADING)
        return;

    loading = 0;
    set_timer(0);
    mem_release(page_memory);       /* the last page's pictures */
    download = 0;
    page_secure = net_security(loading_id, page_security, sizeof(page_security));

    if (fetch_info.state == FETCH_DONE &&
        ((fetch_info.type[0] && !contains(fetch_info.type, "html") && !contains(fetch_info.type, "text")) ||
         pic_kind((const unsigned char *)page, (u32)(n > 0 ? n : 0)) != PIC_UNKNOWN))
    {
        file_page(fetch_info.url[0] ? fetch_info.url : loading_url, loading_remember);
        return;
    }

    page_secure = net_security(loading_id, page_security, sizeof(page_security));

    if (page_secure == 0 && fetch_info.state == FETCH_DONE)
    {
        char host[96];
        site_of(fetch_info.url[0] ? fetch_info.url : loading_url, host, sizeof(host));
        int allowed = 0;
        for (int i = 0; i < exception_count; i++)
            if (str_eq(exceptions[i], host))
                allowed = 1;

        if (!allowed)
        {
            /* Warn before showing it. */
            str_copy(warned_url, fetch_info.url[0] ? fetch_info.url : loading_url, sizeof(warned_url));
            str_copy(page, "<title>Not secure</title><h1>This might not be the real site</h1><p>MatrixOS couldn't confirm that this is really <b>", MAX_PAGE);
            add_escaped(page, host + (starts_with(host, "https://") ? 8 : 0), MAX_PAGE);
            str_append(page, "</b>: ", MAX_PAGE);
            add_escaped(page, page_security, MAX_PAGE);
            str_append(page, ".</p><p>Someone could be pretending to be this site, or it could just be set up wrong. "
                             "If you open it, don't type passwords or card numbers into it.</p>"
                             "<p><a href=\"file:/System/Web/home.html\">Go back to the start page</a></p>"
                             "<p><a href=\"matrix:continue\">Open it anyway</a></p>", MAX_PAGE);
            shown(warned_url, loading_remember);
            page_secure = -2;               /* the warning itself */
            return;
        }
    }

    if (fetch_info.state == FETCH_FAILED)
    {
        error_page("Couldn't open this page", fetch_info.error,
                   fetch_info.location[0] ? fetch_info.location : fetch_info.url);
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
    next_picture();
}

/* The file's name, from the end of its address. */
static void name_from_url(const char *url, char *out, int max)
{
    const char *start = url;
    for (const char *p = url; *p && *p != '?' && *p != '#'; p++)
        if (*p == '/')
            start = p + 1;

    int n = 0;
    for (; start[n] && start[n] != '?' && start[n] != '#' && n < max - 1; n++)
    {
        char c = start[n];
        out[n] = (c == '/' || c == '\\' || c == ':' || c < ' ') ? '_' : c;
    }
    out[n] = 0;
    if (!out[0])
        str_copy(out, "download", max);
}

static void build_file_page(int saved)
{
    char num[16];
    int is_pic = pic_kind(download, (u32)download_length) != PIC_UNKNOWN;

    str_copy(page, "<title>", MAX_PAGE);
    add_escaped(page, download_name, MAX_PAGE);
    str_append(page, "</title>", MAX_PAGE);

    if (!is_pic)
    {
        str_append(page, "<h1>", MAX_PAGE);
        add_escaped(page, download_name, MAX_PAGE);
        str_append(page, "</h1><p>This is a file, not a web page (", MAX_PAGE);
        str_number(num, (download_length + 1023) / 1024);
        str_append(page, num, MAX_PAGE);
        str_append(page, " KB).</p>", MAX_PAGE);
    }

    str_append(page, "<p>", MAX_PAGE);
    if (saved == 2)
    {
        add_escaped(page, path, MAX_PAGE);      /* a file on this computer */
        str_number(num, (download_length + 1023) / 1024);
        str_append(page, " - ", MAX_PAGE);
        str_append(page, num, MAX_PAGE);
        str_append(page, " KB", MAX_PAGE);
    }
    else if (saved == 1)
    {
        str_append(page, "<b>Saved</b> to /Downloads/", MAX_PAGE);
        add_escaped(page, download_name, MAX_PAGE);
        if (is_pic)
            str_append(page, " - open it in Photos", MAX_PAGE);
    }
    else if (saved < 0)
        str_append(page, "<b>Couldn't save it</b> (the disk may be full).", MAX_PAGE);
    else
        str_append(page, "<a href=\"matrix:save\">Save to Downloads</a>", MAX_PAGE);
    str_append(page, "</p>", MAX_PAGE);

    if (is_pic)
    {
        str_append(page, "<img src=\"", MAX_PAGE);
        add_escaped(page, path, MAX_PAGE);
        str_append(page, "\">", MAX_PAGE);
    }
}

/* A picture or other file instead of a web page: show it, and offer to save it. */
static void file_page(const char *url, int keep)
{
    struct app_fetch_info info;
    u32 mark = mem_mark();
    int length;

    if (is_web(url))
    {
        net_result(loading_id, &info, 0, 0);
        length = info.length;
    }
    else
        length = file_info(url);

    download = length > 0 ? mem_alloc((u32)length) : 0;
    if (!download || (is_web(url) ? net_result(loading_id, &info, (char *)download, length)
                                  : file_read(url, download, length)) != length)
    {
        mem_release(mark);
        download = 0;
        error_page("Couldn't open this file", "It's too big, or it didn't arrive.", 0);
        shown(url, keep);
        return;
    }

    download_length = length;
    name_from_url(url, download_name, sizeof(download_name));
    str_copy(path, url, sizeof(path));
    build_file_page(is_web(url) ? 0 : 2);

    shown(url, keep);

    /* The picture is already here: decode it now instead of fetching it again. */
    if (image_count_on_page > 0)
    {
        struct webimg *im = &images[0];
        im->state = store_picture(im, mark, download, download_length, 1) ? IMG_READY : IMG_FAILED;
        relayout();
    }
}


/* ---------- loading pictures ---------- */

/* data:image/png;base64,.... -> bytes (in place). */
static int base64_decode(const char *in, unsigned char *out, int max)
{
    int n = 0, bits = 0, value = 0;

    for (; *in && n < max; in++)
    {
        char c = *in;
        int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 :
                c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' || c == '-' ? 62 : c == '/' || c == '_' ? 63 : -1;
        if (v < 0)
            continue;
        value = (value << 6) | v;
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            out[n++] = (unsigned char)(value >> bits);
        }
    }
    return n;
}

/* Decode a picture file (at `data`, which sits at memory mark `mark`) for image i.
   Unless keep_data, the picture is moved down over the file so only it stays. */
static int store_picture(struct webimg *im, u32 mark, unsigned char *data, int length, int keep_data)
{
    int nw, nh, w, h;

    if (!pic_info(data, (u32)length, &nw, &nh) || nw <= 0 || nh <= 0)
        return 0;

    im->nat_w = nw;
    im->nat_h = nh;
    image_size_shown(im, &w, &h);
    if (w > nw) w = nw;             /* never bigger than it really is */
    if (h > nh) h = nh;

    /* Not enough memory left for it: leave the description instead. */
    if (mem_free() < (u32)w * (u32)h * 4 + 1024 * 1024)
        return 0;

    struct pic p;
    if (!pic_decode(data, (u32)length, &p, w, h))
        return 0;

    if (!keep_data)
    {
        u32 count = (u32)p.w * (u32)p.h, *to = (u32 *)mark;
        for (u32 k = 0; k < count; k++)
            to[k] = p.pixels[k];
        mem_release(mark + count * 4);
        p.pixels = to;
    }
    im->pic = p;
    return 1;
}

/* Whether a finished picture changes the page's layout (its size wasn't given). */
static void picture_done(struct webimg *im)
{
    if (!im->attr_w || !im->attr_h || im->state == IMG_FAILED)
        relayout_needed++;
}

static void relayout(void)
{
    int keep = scroll;
    layout();
    scroll = keep;
    int max = content_h - HEIGHT;
    if (scroll > max) scroll = max > 0 ? max : 0;
    relayout_needed = 0;
}

/* Start on the next picture still to load (one internet fetch at a time). */
static void next_picture(void)
{
    if (loading || img_loading >= 0)
        return;

    for (int i = 0; i < image_count_on_page; i++)
    {
        struct webimg *im = &images[i];

        if (im->state != IMG_WAITING)
            continue;

        if (is_web(im->url))
        {
            img_fetch_id = net_fetch(im->url);
            img_loading = i;
            im->state = IMG_LOADING;
            return;
        }

        /* A picture on the disk, or inside the page (data:). */
        u32 mark = mem_mark();
        int ok = 0;

        if (starts_with(im->url, "data:"))
        {
            unsigned char *buf = im->data_len > 0 ? mem_alloc((u32)im->data_len) : 0;
            char saved = 0;

            if (buf)
            {
                /* Decode up to the end of the attribute. */
                saved = page[im->data_at + im->data_len];
                page[im->data_at + im->data_len] = 0;
                int n = base64_decode(page + im->data_at, buf, im->data_len);
                page[im->data_at + im->data_len] = saved;
                ok = store_picture(im, mark, buf, n, 0);
            }
        }
        else
        {
            int size = file_info(im->url);
            unsigned char *buf = size > 0 ? mem_alloc((u32)size) : 0;
            if (buf && file_read(im->url, buf, size) == size)
                ok = store_picture(im, mark, buf, size, 0);
        }

        if (!ok)
            mem_release(mark);
        im->state = ok ? IMG_READY : IMG_FAILED;
        picture_done(im);
    }

    /* All done. */
    if (relayout_needed)
        relayout();
}

/* A picture arrived from the internet. */
static void picture_arrived(void)
{
    struct app_fetch_info info;
    struct webimg *im = &images[img_loading];

    net_result(img_fetch_id, &info, 0, 0);
    if (info.state == FETCH_LOADING)
        return;

    int ok = 0;
    u32 mark = mem_mark();

    if (info.state == FETCH_DONE && info.status < 400 && info.length > 0)
    {
        unsigned char *buf = mem_alloc((u32)info.length);
        if (buf)
        {
            int n = net_result(img_fetch_id, &info, (char *)buf, info.length);
            ok = n > 0 && store_picture(im, mark, buf, n, 0);
        }
    }

    if (!ok)
        mem_release(mark);
    im->state = ok ? IMG_READY : IMG_FAILED;
    img_loading = -1;
    img_fetch_id = -1;
    picture_done(im);

    /* Show progress every few pictures (laying out a long page takes a moment). */
    if (relayout_needed >= 3)
        relayout();
    next_picture();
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

/* The end of `s` that fits in w pixels. */
static const char *tail_fitting(const char *s, int w, int font)
{
    while (s[0] && s[1] && text_width(s, font) > w)
        s++;
    return s;
}

static void draw_field(struct box *b, int y)
{
    int i = b->text;
    if (i < 0 || i >= field_count)
        return;

    struct field *f = &fields[i];
    int focused = i == focus;
    int hovering = hover(b->x, y, b->w, b->h);
    u32 border = focused ? theme.accent : hovering ? theme.text_faint : theme.divider;

    switch (b->type)
    {
    case BOX_BUTTON:
    {
        const char *label = f->label >= 0 ? pool + f->label : f->value;
        u32 back = i == pressed_button ? mix(theme.accent, 0x000000, 60)
                 : hovering ? mix(theme.accent, 0xFFFFFF, 30) : theme.accent;
        round_rect(b->x, y, b->w, b->h, 9, back, 255);
        text(b->x + (b->w - text_width(label, FONT_UI_BOLD)) / 2,
             y + (b->h - font_height(FONT_UI_BOLD)) / 2, label, 0xFFFFFF, FONT_UI_BOLD);
        break;
    }

    case BOX_CHECK:
    {
        int r = f->type == FIELD_RADIO ? 9 : 5;
        round_rect(b->x - 1, y - 1, b->w + 2, b->h + 2, r + 1, f->checked ? theme.accent : border, 255);
        round_rect(b->x + 1, y + 1, b->w - 2, b->h - 2, r - 1, f->checked ? theme.accent : theme.field, 255);
        if (f->checked && f->type == FIELD_RADIO)
            circle(b->x + 9, y + 9, 4, 0xFFFFFF, 255);
        else if (f->checked)
        {
            line(b->x + 4, y + 9, b->x + 8, y + 13, 2, 0xFFFFFF, 255);
            line(b->x + 8, y + 13, b->x + 14, y + 5, 2, 0xFFFFFF, 255);
        }
        break;
    }

    case BOX_SELECT:
    {
        round_rect(b->x - 1, y - 1, b->w + 2, b->h + 2, 9, border, 255);
        round_rect(b->x, y, b->w, b->h, 8, theme.field, 255);
        const char *label = f->options ? pool + option_text[f->first_option + f->chosen] : "";
        char shown_text[96];
        str_copy(shown_text, label, sizeof(shown_text));
        while (str_len(shown_text) > 1 && text_width(shown_text, FONT_UI) > b->w - 50)
            shown_text[str_len(shown_text) - 1] = 0;
        text(b->x + 12, y + (b->h - font_height(FONT_UI)) / 2, shown_text, theme.text, FONT_UI);
        int cx = b->x + b->w - 20, cy = y + b->h / 2;
        line(cx - 5, cy - 2, cx, cy + 3, 2, theme.text_dim, 255);
        line(cx, cy + 3, cx + 5, cy - 2, 2, theme.text_dim, 255);
        break;
    }

    default:    /* BOX_INPUT */
    {
        if (focused)
            round_rect(b->x - 3, y - 3, b->w + 6, b->h + 6, 11, theme.accent, 90);
        round_rect(b->x - 1, y - 1, b->w + 2, b->h + 2, 9, border, 255);
        round_rect(b->x, y, b->w, b->h, 8, theme.field, 255);

        int fh = font_height(FONT_UI), tx = b->x + 12, inner = b->w - 24;
        char shown_text[VALUE_MAX];

        if (f->type == FIELD_PASSWORD)
        {
            int k = 0;
            for (; f->value[k] && k < VALUE_MAX - 1; k++)
                shown_text[k] = '*';
            shown_text[k] = 0;
        }
        else
            str_copy(shown_text, f->value, sizeof(shown_text));

        if (!shown_text[0] && !focused && f->placeholder >= 0)
        {
            char ph[96];
            str_copy(ph, pool + f->placeholder, sizeof(ph));
            while (str_len(ph) > 1 && text_width(ph, FONT_UI) > inner)
                ph[str_len(ph) - 1] = 0;
            text(tx, y + (f->type == FIELD_TEXTAREA ? 8 : (b->h - fh) / 2), ph, theme.text_faint, FONT_UI);
            break;
        }

        if (f->type == FIELD_TEXTAREA)
        {
            /* Wrap the text over the lines of the box; keep the end in view. */
            int starts[64], count = 0, at = 0, len = str_len(shown_text);
            while (at <= len && count < 64)
            {
                starts[count++] = at;
                int end = at, last_space = -1;
                char piece[VALUE_MAX];
                while (end < len && shown_text[end] != '\n')
                {
                    int k = end - at + 1;
                    for (int j = 0; j < k; j++)
                        piece[j] = shown_text[at + j];
                    piece[k] = 0;
                    if (text_width(piece, FONT_UI) > inner)
                        break;
                    if (shown_text[end] == ' ')
                        last_space = end;
                    end++;
                }
                if (end < len && shown_text[end] != '\n' && last_space > at)
                    end = last_space + 1;
                at = end < len && shown_text[end] == '\n' ? end + 1 : end;
                if (end >= len)
                    break;
            }
            int rows = (b->h - 14) / 22, first = count > rows ? count - rows : 0, cx = tx, cy = y + 7;
            for (int r = first; r < count; r++)
            {
                int end = r + 1 < count ? starts[r + 1] : len;
                char piece[VALUE_MAX];
                int k = 0;
                for (int j = starts[r]; j < end && shown_text[j] != '\n'; j++)
                    piece[k++] = shown_text[j];
                piece[k] = 0;
                cx = text(tx, cy, piece, theme.text, FONT_UI);
                if (r + 1 < count)
                    cy += 22;
            }
            if (len && shown_text[len - 1] == '\n')
                cx = tx;
            if (focused)
                fill(cx + 1, cy, 2, fh, theme.accent, 255);
            break;
        }

        const char *visible = tail_fitting(shown_text, inner, FONT_UI);
        int end = text(tx, y + (b->h - fh) / 2, visible, theme.text, FONT_UI);
        if (focused)
            fill(end + 1, y + (b->h - fh) / 2, 2, fh, theme.accent, 255);
        break;
    }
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

        if (b->link >= 0 && hover(b->x - 4, y, b->w + 8, b->h + 2))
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
        case BOX_INPUT: case BOX_BUTTON: case BOX_CHECK: case BOX_SELECT:
            draw_field(b, y);
            break;
        case BOX_IMAGE:
        {
            struct webimg *im = b->text >= 0 && b->text < image_count_on_page ? &images[b->text] : 0;

            if (im && im->state == IMG_READY && im->pic.pixels)
                picture(im->pic.pixels, im->pic.w, im->pic.h, b->x, y, b->w, b->h);
            else
                round_rect(b->x, y, b->w, b->h, 6, theme.light ? 0xE9EDF3 : 0x1A2030, 255);
            if (b->link >= 0 && b->link == hovered_link)
                round_rect(b->x - 2, y - 2, b->w + 4, b->h + 4, 7, theme.accent, 70);
            break;
        }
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

        /* https pages: whether the site was confirmed. */
        int label_w = 0;

        if (starts_with(path, "https://") && page_secure != -1)
        {
            const char *label = page_secure == 1 ? "Secure" : "Not secure";
            u32 color = page_secure == 1 ? 0x2FB463 : 0xE5484D;
            label_w = text_width(label, FONT_SMALL) + 20;
            int lx = ax + aw - label_w - 10;
            round_rect(lx, ay + 7, label_w, ah - 14, (ah - 14) / 2, color, theme.light ? 50 : 60);
            text(lx + 10, ay + (ah - font_height(FONT_SMALL)) / 2, label, color, FONT_SMALL);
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
    focus = -1;

    /* Form fields. */
    for (int i = 0; i < box_count; i++)
    {
        struct box *b = &boxes[i];

        if (b->type < BOX_INPUT || b->text < 0 || b->text >= field_count ||
            !inside(x, y, b->x - 2, b->y - scroll - 2, b->w + 4, b->h + 4))
            continue;

        int fi = b->text;
        struct field *f = &fields[fi];

        if (b->type == BOX_INPUT)
            focus = fi;
        else if (b->type == BOX_BUTTON)
            submit(f->form, fi);
        else if (b->type == BOX_SELECT && f->options)
            f->chosen = (f->chosen + 1) % f->options;      /* click: the next choice */
        else if (f->type == FIELD_CHECK)
            f->checked = !f->checked;
        else if (f->type == FIELD_RADIO)
        {
            for (int j = 0; j < field_count; j++)
                if (fields[j].type == FIELD_RADIO && fields[j].form == f->form && f->name >= 0 &&
                    fields[j].name >= 0 && str_eq(pool + fields[j].name, pool + f->name))
                    fields[j].checked = 0;
            f->checked = 1;
        }
        return;
    }

    for (int i = 0; i < box_count; i++)
    {
        struct box *b = &boxes[i];

        if (b->link >= 0 && inside(x, y, b->x - 4, b->y - scroll, b->w + 8, b->h + 2))
        {
            char href[URL_MAX];

            if (pool[links[b->link]] == '#')
                return;                     /* a jump within the page */

            if (str_eq(pool + links[b->link], "matrix:continue") && warned_url[0])
            {
                char host[96];
                site_of(warned_url, host, sizeof(host));
                if (exception_count < 16)
                    str_copy(exceptions[exception_count++], host, sizeof(exceptions[0]));
                load(warned_url, 0);
                return;
            }

            if (str_eq(pool + links[b->link], "matrix:save") && download)
            {
                char where[96];
                folder_create("/Downloads");
                str_copy(where, "/Downloads/", sizeof(where));
                str_append(where, download_name, sizeof(where));
                int saved = file_write(where, download, download_length) == 0;
                system_sound(saved ? "notification" : "error");
                build_file_page(saved ? 1 : -1);
                relayout();
                return;
            }

            resolve_link(pool + links[b->link], path, href, sizeof(href));
            load(href, 1);
            return;
        }
    }
}

/* Typing in a form field. */
static void field_key(int k)
{
    struct field *f = &fields[focus];
    int n = str_len(f->value);

    if (k == '\n' && f->type != FIELD_TEXTAREA)
        submit(f->form, -1);
    else if (k == 27)
        focus = -1;
    else if (k == '\t')
    {
        /* The next box to type in. */
        for (int i = 1; i <= field_count; i++)
        {
            int j = (focus + i) % field_count;
            if ((fields[j].type == FIELD_TEXT || fields[j].type == FIELD_PASSWORD ||
                 fields[j].type == FIELD_TEXTAREA) && fields[j].box >= 0)
            {
                focus = j;
                break;
            }
        }
    }
    else if (k == '\b')
    {
        if (n)
            f->value[n - 1] = 0;
    }
    else if (k == KEY_SELECT_ALL || k == KEY_CUT)
    {
        if (k == KEY_CUT && f->type != FIELD_PASSWORD)
            clipboard_set(f->value, n);
        f->value[0] = 0;                        /* select all + type replaces: keep it simple */
    }
    else if (k == KEY_COPY)
    {
        if (f->type != FIELD_PASSWORD)
            clipboard_set(f->value, n);
    }
    else if (k == KEY_PASTE)
    {
        char clip[VALUE_MAX];
        int len = clipboard_get(clip, sizeof(clip));

        for (int i = 0; i < len && n < VALUE_MAX - 1; i++)
            if ((clip[i] >= ' ' && clip[i] <= '~') || (clip[i] == '\n' && f->type == FIELD_TEXTAREA))
                f->value[n++] = clip[i];
        f->value[n] = 0;
    }
    else if (((k >= ' ' && k <= '~') || k == '\n') && n < VALUE_MAX - 1)
    {
        f->value[n] = (char)k;
        f->value[n + 1] = 0;
    }
}

static void key(int k)
{
    if (focus >= 0 && focus < field_count && !editing)
    {
        field_key(k);
        return;
    }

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
    page_memory = mem_mark();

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
            else if (img_loading >= 0 && e.key == img_fetch_id)
                picture_arrived();
            draw();
            break;

        case EVENT_APP_TIMER:
            if (loading)
                draw();                     /* progress */
            break;
        }
    }
}
