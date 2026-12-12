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
 * or some words to search the web (DuckDuckGo). Enter to go.
 *
 * 4.9: tabs (Ctrl+T, Ctrl+W, Ctrl+Tab), bookmarks (the star), history,
 * downloads saved to /Downloads, simple CSS and tables, and the window can
 * be resized and snapped.
 */
#include "matrix.h"
#include "webdom.h"
#include "lib/ttf.h"

void *malloc(unsigned long n);
void *realloc(void *p, unsigned long n);
void free(void *p);

/* For webdom.c (document.cookie), which doesn't see the system calls. */
int web_cookie_get(const char *url, char *out, int size) { return cookie_get(url, out, size); }
void web_cookie_set(const char *url, const char *line) { cookie_set(url, line); }

APP_WITH_MEMORY("Web", APP_ICON_WEB, 32);
void heap_init(void *memory, unsigned int bytes);

static int WIDTH = 900, HEIGHT = 600;    /* the window: it can be resized */
#define TAB_H     44
#define TOOL_H    58
#define BAR_H     (TAB_H + TOOL_H)
#define TOOL_CY   (TAB_H + TOOL_H / 2)
#define SIDE_FULL 220                   /* the sidebar (Home, Bookmarks... and the tabs) */
#define TABS_X    112                   /* tabs start after "M Web" */

/* The Chrome bridge (bridge/matrix_bridge.py on the PC, reached at 10.0.2.2). */
#define BRIDGE    "http://10.0.2.2:8765"
#define FRAME_MAX (900 * 1024)
#define MARGIN    40
#define MAX_PAGE  (512 * 1024)
#define MAX_BOXES 16000
#define MAX_LINKS 2000
#define POOL_SIZE 400000
#define URL_MAX   512
#define SEARCH    "https://lite.duckduckgo.com/lite/?q="
#define SIMPLIFY  "http://frogfind.com/read.php?a="
#define HOME      "/System/Web/home.html"
#define BOOKMARKS "/System/Web/bookmarks.txt"
#define HISTORY   "/System/Web/history.txt"

enum { BOX_TEXT, BOX_RULE, BOX_BULLET, BOX_BACK, BOX_INPUT, BOX_BUTTON, BOX_CHECK, BOX_SELECT, BOX_IMAGE, BOX_VIDEO };

struct box
{
    unsigned char type, font, underline, pad;
    signed char layer;          /* drawing order: 0 the page, above it positioned things (z-index) */
    unsigned char group;        /* pinned in place: an entry in pins[], 0 = scrolls with the page */
    unsigned char face, fpx;    /* text in a font from a file (faces[]) at fpx pixels; face 0 = built-in */
    short x, y, w, h;
    u32 color;
    short link;                 /* -1 = not a link */
    int text;                   /* offset into the pool */
    int node;                   /* its element in the document (scripts), -1 = none */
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
    int node;                   /* the <form> element (scripts) */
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
    int node;                   /* its element (scripts), -1 = none */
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
    int data_kind;              /* 0 base64, 1 %-escaped text (data:image/svg+xml,...), 2 an <svg> in the page */
    u32 color;                  /* SVG: what currentColor is */
    short attr_w, attr_h;       /* width= / height= (0 = not given) */
    int nat_w, nat_h;           /* its real size, once known */
    int state;
    struct pic pic;
};

static struct webimg images[MAX_IMAGES];
static int image_count_on_page;
static struct webimg saved_images[MAX_IMAGES];  /* the pictures before a script's change */
static int saved_image_count;
/* Pictures come in several at a time (the system has 6 download lines). */
#define IMG_PARALLEL 3
static int img_fetch_ids[IMG_PARALLEL] = { -1, -1, -1 }, img_indexes[IMG_PARALLEL] = { -1, -1, -1 };
static int img_loading = -1;            /* >= 0 while any picture is being fetched */

static void img_forget(void)
{
    for (int i = 0; i < IMG_PARALLEL; i++)
        img_fetch_ids[i] = img_indexes[i] = -1;
    img_loading = -1;
}

static int img_free_line(void)
{
    for (int i = 0; i < IMG_PARALLEL; i++)
        if (img_fetch_ids[i] < 0)
            return i;
    return -1;
}

static void img_recount(void)
{
    img_loading = -1;
    for (int i = 0; i < IMG_PARALLEL; i++)
        if (img_fetch_ids[i] >= 0)
            img_loading = img_indexes[i];
}
static int relayout_needed = 0;
static u32 page_memory;             /* app memory from here on belongs to this page */

/* https: was the site confirmed? 1 yes, 0 no (you chose to go on), -1 not https */
static int page_secure = -1;
static char page_security[260];   /* see net_security: "1|authority|site|issuer|expires|TLS|cipher" */
static int page_mixed;             /* an https page that loaded parts over plain http */
static int lock_open;              /* the lock's details are showing */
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

/* Tabs: the one shown uses the variables above; the others are kept here. */
#define MAX_TABS 8
struct tab
{
    char path[URL_MAX];
    char title[96];
    char history[32][URL_MAX];
    int history_len, history_pos;
    int scroll;
    char *html;                 /* its page, kept so switching back is instant */
    int html_ok;
    int uid;                    /* its number at the bridge */
    int bridge;                 /* shown by real Chrome (the bridge), not this engine */
    int had_js;                 /* its page ran scripts: open it again to get them back */
};
static struct tab tabs[MAX_TABS];
static int tab_count = 1, tab_current = 0;
static int bookmarked = 0;          /* is the page shown in the bookmarks? */
static int play_after_download = 0; /* a video was clicked: open it once it's saved */

static int sidebar_open = 1;
static int bridge_ok = -1;          /* -1 still asking, 0 no bridge, 1 the bridge is there */
static int bridge_hello = -1;       /* the fetch asking */
static u32 bridge_asked;
static int cur_uid = 1, next_uid = 2;
static int cur_bridge = 0;          /* this tab is shown by the bridge */
static char cmds[1400];             /* clicks, keys... waiting to go to the bridge */
static int cmd_len = 0;
static int frame_fetch = -1;
static u32 frame_sent;
static char *frame_buf;
static struct pic frame_pic;        /* the latest picture of the page */
static int frame_ok = 0;
static int bridge_loading = 0;
static int move_x = -1, move_y = -1, move_pending = 0;
static int wheel_pending = 0;
static int close_uids[MAX_TABS], close_count = 0;
static char last_recorded[URL_MAX];

static int side_w(void) { return sidebar_open && WIDTH >= 820 ? SIDE_FULL : 0; }

static int editing = 0;
static char address[URL_MAX];

/* A page being fetched from the internet. */
static int loading = 0, loading_id = -1, loading_remember = 0;
static char loading_url[URL_MAX];
static struct app_fetch_info fetch_info;


static void resolve_link(const char *href, const char *from, char *out, int max);
static int is_web(const char *p);
static int is_bookmarked(const char *url);
static void next_picture(void);
static void update_timer(void);
static void dom_sync(void);
#define SCRIPT_MAX (1536 * 1024)
static char *script_buf;                /* a script or a page's request, as it arrives */
static int script_fetch_id = -1;
static int scripts_waiting = 0;         /* the page's scripts: still to fetch and run */
static int js_request_id = -1, js_request_num = -1;
static int page_generation = 0;         /* goes up each time a new page is shown */
static void go_back(int delta);
static void remember(const char *where);
static void load(const char *where, int keep);
static void load_post(const char *where, int keep, const char *post);
static void file_page(const char *url, int keep);
struct webimg;
static int store_picture(struct webimg *im, u32 mark, unsigned char *data, int length, int keep_data);
extern u32 svg_current_color;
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

/* contains(), within the first n characters. */
static int contains_n(const char *s, int n, const char *what)
{
    int wl = 0;
    while (what[wl]) wl++;
    for (int i = 0; i + wl <= n; i++)
        if (starts_with(s + i, what))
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
    u32 color;                  /* CSS colour, if has_color */
    int has_color, link_colored;
    int align;                  /* 0 left, 2 centre, 3 right */
    u32 bg;                     /* the background it's on (for readable text) */
    int big;                    /* CSS font-size: 1 larger, 2 heading size */
    int hidden;                 /* display: none on something that may be left open (<p>, <li>) */
    int lh;                     /* line-height: 0 normal, > 0 pixels, < 0 a multiple (-150 = 1.5) */
    int mono;                   /* font-family: a monospace one */
    int face;                   /* a font from a file (faces[]), 0 = the built-in ones */
    int weight;                 /* font-weight 100..900, 0 = from bold / headings */
    int px;                     /* font-size in pixels (only for faces), 0 = the usual size */
    const char *family;         /* font-family as written (for faces) */
    int family_len;
};

static int cursor_x, cursor_y, line_h, line_start;
static int right_edge;
static int block_left = 22;         /* left side of the current block (a table cell, a quote) */
static int cur_align;               /* how the current line lines up */
static int list_depth, list_number[8], list_ordered[8], list_plain[8];
static int pending_space;
static int back_box = -1;           /* background box of an open <pre> */
static int line_first_box, line_pad;    /* for lines with form boxes in them */

/* Positioned things (MatrixOS 5.0). */
static int cur_layer;               /* new boxes: their drawing order */
static int cur_group;               /* new boxes: pinned (pins[]) or 0 */
static int layers_used;             /* bit (layer + 1) set: something is drawn in that layer */
static int apart;                   /* laying out something out of the page's flow (boxes get group bit 0x80) */

#define MAX_PINS 48
struct pin
{
    unsigned char kind;             /* 1 fixed: where it is on the screen; 2 sticky */
    short y0, h, top, limit;        /* sticky: its place on the page, height, gap from the top, how far down it can go */
};
static struct pin pins[MAX_PINS];
static int pin_count = 1;           /* 0 = not pinned */

/* Floats: the text goes around them until it's past their bottom. */
#define MAX_FLOATS 16
struct floater { int side, amount, bottom; };
static struct floater floats[MAX_FLOATS];
static int float_count, float_l, float_r;

/* Where a box is on the screen: scrolled with the page, or pinned. */
static int box_y(const struct box *b)
{
    int g = b->group & 0x7F;
    if (!g || g >= pin_count)
        return b->y - scroll;
    const struct pin *p = &pins[g];
    if (p->kind == 1)
        return b->y;                                    /* fixed: laid out in screen places */
    int y = b->y - scroll;
    int top = p->y0 - scroll, want = BAR_H + p->top;   /* sticky */
    if (top < want)
    {
        int push = want - top;
        int limit = p->limit > 0 ? p->limit : 32000;
        int room = limit - (p->y0 + p->h);
        if (push > room) push = room > 0 ? room : 0;
        y += push;
    }
    return y;
}

static int font_for(struct style *s)
{
    if (s->heading == 1 || (s->big == 2 && !s->pre && !s->code)) return FONT_TITLE;
    if (s->heading || s->big == 1) return FONT_UI_BOLD;
    if (s->pre || s->code || s->mono) return FONT_MONO;
    return s->bold ? FONT_UI_BOLD : FONT_UI;
}

static int left_edge(void)
{
    return block_left + list_depth * 26;
}

static int table_depth;

/* Past the bottom of a float: the line is full width again. */
static void expire_floats(void)
{
    if (table_depth || apart)
        return;                     /* cells keep their sides until the table ends */
    for (int i = 0; i < float_count; i++)
        if (cursor_y >= floats[i].bottom)
        {
            if (floats[i].side == 1) { block_left -= floats[i].amount; float_l -= floats[i].amount; }
            else { right_edge += floats[i].amount; float_r -= floats[i].amount; }
            floats[i--] = floats[--float_count];
            if (cursor_x == line_start)
                cursor_x = line_start = left_edge();
        }
}

static void new_line(void)
{
    /* Centred or right-aligned text: move the finished line over. */
    if (cur_align >= 2 && cursor_x > line_start && cursor_x < right_edge)
    {
        int shift = cur_align == 2 ? (right_edge - cursor_x) / 2 : right_edge - cursor_x;

        for (int i = line_first_box; i < box_count; i++)
            if ((boxes[i].type != BOX_BACK || boxes[i].h) && (apart || !(boxes[i].group & 0x80)))
                boxes[i].x = (short)(boxes[i].x + shift);
    }

    if (cursor_x > line_start)
        cursor_y += line_h;
    expire_floats();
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

/* Which document element the layout is inside (pages with scripts). */
static int node_stack[256], node_name[256], node_depth;
static int void_node = -1;
static int dom_relaying = 0;            /* laying out after a script changed the page */

static int mx_number(const char *tag, int n)
{
    const char *m = 0;
    for (int k = 0; k + 9 <= n; k++)
        if (tag[k] == 'd' && starts_with(tag + k, "data-mx=\""))
            m = tag + k + 9;
    if (!m)
        return -1;
    int v = 0;
    while (*m >= '0' && *m <= '9')
        v = v * 10 + *m++ - '0';
    return v;
}

static int current_node(void)
{
    return void_node >= 0 ? void_node : node_depth ? node_stack[node_depth - 1] : -1;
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
    b->pad = 0;                 /* backgrounds: corner radius + 1 (0 = the usual 6) */
    b->node = current_node();
    b->layer = (signed char)cur_layer;
    b->face = b->fpx = 0;
    b->group = (unsigned char)(cur_group | (apart ? 0x80 : 0));
    return b;
}

static u32 readable(u32 want, u32 bg);

static u32 color_for(struct style *s)
{
    u32 c;

    if (s->link >= 0)
        c = s->link_colored ? s->color : theme.accent;
    else if (s->has_color)
        c = s->color;
    else if (s->italic)
        c = mix(theme.text, theme.accent, 110);
    else if (s->heading == 2)
        c = theme.accent;
    else if (s->heading)
        c = theme.text;
    else
        c = s->code || s->pre ? mix(theme.text, 0xFF6EB4, 70) : theme.text;

    return readable(c, s->bg);
}

/* ---------- fonts from files (TrueType): Sora is built in, pages add theirs with @font-face ---------- */

#define MAX_FACES 24
struct face
{
    char family[40];
    int weight, builtin;
    char url[IMG_URL];
    int state;                  /* 0 not loaded, 1 loading, 2 ready, 3 failed */
    int wanted;                 /* text on the page asked for it */
    unsigned char *data;
    struct ttf_font *font;
};
static struct face faces[MAX_FACES];   /* [0] unused: face 0 = the built-in fonts */
static int face_count = 1, face_fetch_id = -1, face_fetching, face_generation;

static int same_name(const char *a, int an, const char *b)
{
    int i = 0;
    for (; i < an && b[i]; i++)
        if (lower(a[i]) != lower(b[i]))
            return 0;
    return i == an && !b[i];
}

static void face_add(const char *family, int flen, int weight, const char *url, int builtin)
{
    while (flen && (*family == ' ' || *family == '"' || *family == '\'')) { family++; flen--; }
    while (flen && (family[flen - 1] == ' ' || family[flen - 1] == '"' || family[flen - 1] == '\'')) flen--;
    if (!flen || flen >= 40 || face_count >= MAX_FACES)
        return;
    for (int i = 1; i < face_count; i++)
        if (str_eq(faces[i].url, url) && faces[i].weight == weight)
            return;
    struct face *f = &faces[face_count++];
    for (int i = 0; i < flen; i++) f->family[i] = family[i];
    f->family[flen] = 0;
    f->weight = weight ? weight : 400;
    f->builtin = builtin;
    str_copy(f->url, url, IMG_URL);
    f->state = 0;
    f->wanted = 0;
    f->data = 0;
    f->font = 0;
}

static void face_ready(struct face *f, unsigned char *data, int length)
{
    f->font = length > 0 ? ttf_open(data, (unsigned int)length) : 0;
    if (f->font)
    {
        f->data = data;
        f->state = 2;
        face_generation++;
    }
    else
    {
        if (data) free(data);
        f->state = 3;
    }
}

static void face_load_file(struct face *f)
{
    unsigned char *buf = malloc(1 << 19);
    int n = buf ? file_read(f->url, buf, 1 << 19) : 0;
    if (n > 0)
    {
        unsigned char *b2 = realloc(buf, (unsigned long)n);
        if (b2) buf = b2;
    }
    face_ready(f, buf, n);
}

/* The face for a style: its font-family list, the nearest weight we have. 0 = built-in fonts. */
static int face_lookup(const char *fam, int len, int weight)
{
    static const char *last_fam;
    static int last_len, last_weight, last_gen = -1, last_result;
    if (fam == last_fam && len == last_len && weight == last_weight && last_gen == face_generation)
        return last_result;

    int result = 0;
    for (int k = 0; k < len && !result;)
    {
        while (k < len && (fam[k] == ' ' || fam[k] == ',')) k++;
        int st = k;
        char q = 0;
        while (k < len && (q || fam[k] != ','))
        {
            if (fam[k] == '"' || fam[k] == '\'') q = q ? 0 : fam[k];
            k++;
        }
        int a = st, b = k;
        while (a < b && (fam[a] == ' ' || fam[a] == '"' || fam[a] == '\'')) a++;
        while (b > a && (fam[b - 1] == ' ' || fam[b - 1] == '"' || fam[b - 1] == '\'' || fam[b - 1] == '!')) b--;
        if (b <= a) continue;

        int best = 0, best_d = 99999, waiting = 0;
        for (int i = 1; i < face_count; i++)
        {
            struct face *f = &faces[i];
            if (f->state == 3 || !same_name(fam + a, b - a, f->family))
                continue;
            int d = f->weight - weight;
            if (d < 0) d = -d * 2 + 1;          /* a bit bolder beats a bit lighter */
            if (d < best_d) { best_d = d; best = i; }
        }
        if (!best)
            continue;
        struct face *f = &faces[best];
        f->wanted = 1;
        if (f->state == 0 && !is_web(f->url))
            face_load_file(f);
        if (f->state == 2)
            result = best;
        else
        {
            /* not here yet: another weight of the same family, if one is */
            for (int i = 1; i < face_count; i++)
                if (faces[i].state == 2 && same_name(fam + a, b - a, faces[i].family))
                    result = i;
            waiting = 1;
        }
        if (!result && waiting)
            break;                              /* comes later: built-in until then */
    }
    last_fam = fam;
    last_len = len;
    last_weight = weight;
    last_gen = face_generation;
    last_result = result;
    return result;
}

/* Fonts from the last page go (the built-in ones stay). */
static void faces_forget_page(void);

static void faces_init(void)
{
    static const struct { int w; const char *file; } sora[4] = {
        { 300, "/System/Fonts/Sora-Light.ttf" }, { 400, "/System/Fonts/Sora-Regular.ttf" },
        { 600, "/System/Fonts/Sora-SemiBold.ttf" }, { 700, "/System/Fonts/Sora-Bold.ttf" },
    };
    for (int i = 0; i < 4; i++)
        face_add("Sora", 4, sora[i].w, sora[i].file, 1);
}

/* Letters drawn once per face and size. */
#define GC_COUNT 12
#define GC_SLOTS 236
struct gslot { short w, h, left, top; int adv; unsigned char *a; char done; };
struct gcache { int face, px; unsigned int used; int asc, desc; struct gslot g[GC_SLOTS]; };
static struct gcache *gcaches[GC_COUNT];
static unsigned int gc_clock;
static const unsigned short gc_extra[12] = { 0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026,
                                             0x20AC, 0x2122, 0xFFFD, 0 };

static void gcache_free(struct gcache *c)
{
    for (int i = 0; i < GC_SLOTS; i++)
        if (c->g[i].a) free(c->g[i].a);
    free(c);
}

static struct gcache *gcache_get(int face, int px)
{
    int oldest = 0;
    for (int i = 0; i < GC_COUNT; i++)
    {
        if (gcaches[i] && gcaches[i]->face == face && gcaches[i]->px == px)
        {
            gcaches[i]->used = ++gc_clock;
            return gcaches[i];
        }
        if (!gcaches[i] || (gcaches[oldest] && gcaches[i]->used < gcaches[oldest]->used))
            oldest = i;
    }
    if (gcaches[oldest])
        gcache_free(gcaches[oldest]);
    struct gcache *c = malloc(sizeof(struct gcache));
    gcaches[oldest] = c;
    if (!c)
        return 0;
    for (u32 i = 0; i < sizeof(*c); i++) ((char *)c)[i] = 0;
    c->face = face;
    c->px = px;
    c->used = ++gc_clock;
    int gap;
    ttf_metrics(faces[face].font, px, &c->asc, &c->desc, &gap);
    return c;
}

static void faces_forget_page(void)
{
    for (int i = 0; i < GC_COUNT; i++)
        if (gcaches[i] && !faces[gcaches[i]->face].builtin)
        {
            gcache_free(gcaches[i]);
            gcaches[i] = 0;
        }
    int k = 1;
    for (int i = 1; i < face_count; i++)
        if (faces[i].builtin)
            faces[k++] = faces[i];
        else
        {
            if (faces[i].font) ttf_close(faces[i].font);
            if (faces[i].data) free(faces[i].data);
        }
    face_count = k;
    face_fetch_id = -1;
    face_generation++;
}

/* Next character (UTF-8 or a single byte). */
static int next_char(const char **p)
{
    const unsigned char *s = (const unsigned char *)*p;
    int c = *s++;
    if (c >= 0xC0 && (s[0] & 0xC0) == 0x80)
    {
        if (c < 0xE0) { c = ((c & 31) << 6) | (s[0] & 63); s++; }
        else if (c < 0xF0 && (s[1] & 0xC0) == 0x80) { c = ((c & 15) << 12) | ((s[0] & 63) << 6) | (s[1] & 63); s += 2; }
        else if ((s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) { c = 0xFFFD; s += 3; }
    }
    *p = (const char *)s;
    return c;
}

static struct gslot *glyph_of(struct gcache *c, int cp)
{
    int slot = -1;
    if (cp >= 32 && cp < 256) slot = cp - 32;
    else
        for (int i = 0; gc_extra[i]; i++)
            if (gc_extra[i] == cp) { slot = 224 + i; break; }
    if (slot < 0) { slot = '?' - 32; cp = '?'; }
    struct gslot *g = &c->g[slot];
    if (!g->done)
    {
        struct ttf_glyph tg;
        g->done = 1;
        if (!ttf_glyph(faces[c->face].font, cp, c->px, &tg) && cp != '?')
            return glyph_of(c, '?');
        g->w = (short)tg.w; g->h = (short)tg.h; g->left = (short)tg.left; g->top = (short)tg.top;
        g->adv = tg.advance;
        g->a = tg.alpha;
    }
    return g;
}

static int face_width(const char *str, int face, int px)
{
    struct gcache *c = gcache_get(face, px);
    if (!c) return text_width(str, FONT_UI);
    int w = 0;
    while (*str)
        w += glyph_of(c, next_char(&str))->adv;
    return (w + 32) >> 6;
}

static int face_height(int face, int px)
{
    struct gcache *c = gcache_get(face, px);
    return c ? c->asc + c->desc : font_height(FONT_UI);
}

static void face_draw(int x, int y, const char *str, u32 color, int face, int px, int w, int h)
{
    struct gcache *c = gcache_get(face, px);
    if (!c || w <= 0 || h <= 0)
        return;
    int pad = 4, bw = w + pad * 2;
    u32 mark = mem_mark();
    u32 *buf = mem_alloc((u32)(bw * h) * 4);
    unsigned char *cov = mem_alloc((u32)(bw * h));
    if (!buf || !cov)
    {
        mem_release(mark);
        return;
    }
    for (int i = 0; i < bw * h; i++) cov[i] = 0;
    int pen = pad << 6;
    while (*str)
    {
        struct gslot *g = glyph_of(c, next_char(&str));
        int ox = (pen >> 6) + g->left, oy = c->asc + g->top;
        for (int yy = 0; yy < g->h; yy++)
        {
            int Y = oy + yy;
            if (Y < 0 || Y >= h) continue;
            for (int xx = 0; xx < g->w; xx++)
            {
                int X = ox + xx;
                if (X < 0 || X >= bw) continue;
                int v = cov[Y * bw + X] + g->a[yy * g->w + xx];
                cov[Y * bw + X] = (unsigned char)(v > 255 ? 255 : v);
            }
        }
        pen += g->adv;
    }
    u32 rgb = color & 0xFFFFFF;
    for (int i = 0; i < bw * h; i++)
        buf[i] = ((u32)cov[i] << 24) | rgb;
    picture(buf, bw, h, x - pad, y, bw, h);
    mem_release(mark);
}

/* Which face (0 = built-in) and size a piece of text uses. */
static int style_face(struct style *s, int *px)
{
    if (!s->family || s->pre || s->code || s->mono || !face_count)
        return 0;
    int weight = s->weight ? s->weight : s->heading == 1 ? 700 : s->heading ? 600 : s->bold ? 700 : 400;
    int face = face_lookup(s->family, s->family_len, weight);
    if (!face)
        return 0;
    *px = s->px ? s->px : s->heading == 1 || s->big == 2 ? 28 : s->heading == 2 ? 22 : s->heading == 3 ? 18 :
          s->heading || s->big == 1 ? 17 : 15;
    if (*px > 160) *px = 160;
    return face;
}

static int word_width(const char *word, int font, int face, int px)
{
    return face ? face_width(word, face, px) : text_width(word, font);
}

static void add_word(const char *w, int n, struct style *s)
{
    int font = font_for(s);
    char word[128];
    int fpx = 0, face = style_face(s, &fpx);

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

    int width = word_width(word, font, face, fpx);

    /* Longer than a whole line (a long link, say): split it where it fills the line. */
    if (width > right_edge - left_edge() && n > 1 && !s->pre)
    {
        int room = right_edge - (cursor_x > line_start ? cursor_x + word_width(" ", font, face, fpx) : cursor_x);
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
            int fits = word_width(word, font, face, fpx) <= room;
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

    int space = pending_space ? word_width(" ", font, face, fpx) : 0;
    int h = (face ? face_height(face, fpx) : font_height(font)) + (s->heading == 1 ? 8 : s->heading ? 6 : 4);
    int lift = 0;

    /* line-height: more (or less) room around the line. */
    if (s->lh)
    {
        int fh = (face ? face_height(face, fpx) : font_height(font));
        int want = s->lh > 0 ? s->lh : fh * -s->lh / 100 + 2;
        if (want < fh + 1) want = fh + 1;
        if (want > fh * 4) want = fh * 4;
        lift = (want - fh) / 2 - 2;
        if (lift < 0) lift = 0;
        h = want;
    }

    if (cursor_x + space + width > right_edge && cursor_x > line_start)
    {
        new_line();
        space = 0;
    }

    cursor_x += space;

    if (h > line_h)
        line_h = h;

    if (s->code && !s->pre)
        add_box(BOX_BACK, cursor_x - 3, cursor_y, width + 6, (face ? face_height(face, fpx) : font_height(font)) + 1,
                theme.light ? 0xE9EDF3 : 0x232A36);

    struct box *b = add_box(BOX_TEXT, cursor_x, cursor_y + lift, width, (face ? face_height(face, fpx) : font_height(font)), color_for(s));

    if (b)
    {
        b->font = (unsigned char)font;
        b->face = (unsigned char)face;
        b->fpx = (unsigned char)fpx;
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

    if (s->hidden)
        return;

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


/* ---------- CSS (the simple parts) ---------- */

/*
 * Rules from <style> blocks, style sheets (<link rel=stylesheet>) and
 * style="" attributes. Only simple selectors are used: tag, .class, #id
 * and tag.class (rules with spaces, >, :hover and so on are skipped, so a
 * rule meant for a few elements never lands on all of them). Understood:
 * display: none, color, background(-color), font-weight, font-style,
 * font-size (big or not), text-decoration, text-align, visibility: hidden.
 */
#define TRACKS 12

struct css_props
{
    signed char display;        /* 0 not set, 1 none, 2 block, 3 inline, 4 flex (a row), 5 grid */
    signed char bold, italic, underline;    /* 0 not set, 1 on, 2 off */
    signed char align;          /* 0 not set, 1 left, 2 center, 3 right */
    signed char big;            /* 0 not set, 1 larger, 2 heading size */
    unsigned char has_color, has_bg;
    u32 color, bg;

    /* Boxes (MatrixOS 2.0). Lengths in pixels; *_pct: a percentage instead. */
    short width, max_width, basis;
    unsigned char width_pct, max_pct, basis_pct, has_width, has_max, has_basis;
    signed char pad[4];         /* top right bottom left, -1 = not set */
    unsigned char has_pad, margin_auto, radius, has_radius;
    unsigned char has_border, wrap, column, justify, gap, has_gap, grow;
    u32 border;
    signed char grid_n;         /* columns (0 = as many as fit grid_min) */
    short grid_min;
    short track[TRACKS];        /* > 0 pixels, < 0 fr units */

    /* Positioning (MatrixOS 5.0). */
    signed char position;       /* 0 not set, 1 static, 2 relative, 3 absolute, 4 fixed, 5 sticky */
    signed char float_side;     /* 0 not set, 1 left, 2 right, 3 none */
    signed char clear;          /* 0 not set, 1 left, 2 right, 3 both, 4 none */
    signed char overflow;       /* 0 not set, 1 visible, 2 hidden / clip, 3 auto / scroll */
    unsigned char off_set, off_pct, has_z, has_height, has_minh, has_lh, family, clipped;
    short off[4];               /* top right bottom left */
    short z, height, min_height;
    short lh;                   /* line-height: > 0 pixels, < 0 a multiple (-150 = 1.5) */
    unsigned char list_none;    /* list-style: none (1), or a marker again (2) */
    short weight;               /* font-weight 100..900 */
    short font_px;              /* font-size in pixels */
    const char *family_name;    /* font-family as written */
    short family_len;
};

struct css_rule
{
    char tag[12];
    char cls[2][28];
    char id[28];
    char a_tag[12], a_cls[28], a_id[28];    /* "A B": the element must be inside one like A */
    struct css_props p;
};

#define MAX_RULES  800
#define CSS_MAX    (320 * 1024)
#define MAX_SHEETS 6

static struct css_rule rules[MAX_RULES];
static int rule_count;
static char css_text[CSS_MAX + 1];      /* style sheets that came from the internet */
static int css_len;
static char sheet_urls[MAX_SHEETS][IMG_URL];
static int sheet_count, sheet_next, sheet_fetch_id = -1;
static u32 page_bg;                     /* the page's background colour */

static int hexval(int c)
{
    c = lower(c);
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static int is_space(int c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r' || c == '\f'; }

/* A colour: #rgb, #rrggbb, rgb(...), or a name. 1 = understood (transparent = 0). */
static int parse_color(const char *v, int n, u32 *out)
{
    while (n > 0 && is_space(*v)) { v++; n--; }
    while (n > 0 && is_space(v[n - 1])) n--;

    if (n >= 4 && v[0] == '#')
    {
        int digits = 0;
        while (digits + 1 < n && hexval(v[digits + 1]) >= 0)
            digits++;
        if (digits == 3 || digits == 4)
        {
            *out = (u32)(hexval(v[1]) * 17) << 16 | (u32)(hexval(v[2]) * 17) << 8 | (u32)(hexval(v[3]) * 17);
            return 1;
        }
        if (digits == 6 || digits == 8)
        {
            u32 c = 0;
            for (int i = 1; i <= 6; i++)
                c = c << 4 | (u32)hexval(v[i]);
            *out = c;
            return 1;
        }
        return 0;
    }

    if (n > 4 && (starts_with(v, "rgb(") || starts_with(v, "rgba(")))
    {
        int part[4] = { 0, 0, 0, 255 }, k = 0, i = v[3] == 'a' ? 5 : 4;
        int percent = 0;
        while (i < n && k < 4)
        {
            while (i < n && (is_space(v[i]) || v[i] == ',' || v[i] == '/'))
                i++;
            int val = 0, any = 0, frac = 0, fd = 0;
            while (i < n && v[i] >= '0' && v[i] <= '9')
                val = val * 10 + v[i++] - '0', any = 1;
            if (i < n && v[i] == '.')
                for (i++; i < n && v[i] >= '0' && v[i] <= '9'; i++)
                    if (fd < 2) { frac = frac * 10 + v[i] - '0'; fd++; }
            if (!any && !fd)
                break;
            percent = i < n && v[i] == '%';
            if (percent)
                i++;
            if (k == 3)
                val = percent ? val * 255 / 100 : (val * 100 + (fd == 1 ? frac * 10 : frac)) * 255 / 100;
            else if (percent)
                val = val * 255 / 100;
            part[k++] = val > 255 ? 255 : val;
        }
        if (k < 3)
            return 0;
        if (part[3] < 40)
            return 0;                   /* (nearly) see-through: as if not set */
        *out = (u32)part[0] << 16 | (u32)part[1] << 8 | (u32)part[2];
        return 1;
    }

    static const struct { const char *name; u32 rgb; } names[] = {
        { "black", 0x000000 }, { "white", 0xFFFFFF }, { "red", 0xFF0000 }, { "green", 0x008000 },
        { "blue", 0x0000FF }, { "gray", 0x808080 }, { "grey", 0x808080 }, { "silver", 0xC0C0C0 },
        { "navy", 0x000080 }, { "maroon", 0x800000 }, { "purple", 0x800080 }, { "teal", 0x008080 },
        { "olive", 0x808000 }, { "orange", 0xFFA500 }, { "yellow", 0xFFFF00 }, { "lime", 0x00FF00 },
        { "aqua", 0x00FFFF }, { "fuchsia", 0xFF00FF }, { "darkgray", 0xA9A9A9 }, { "darkgrey", 0xA9A9A9 },
        { "lightgray", 0xD3D3D3 }, { "lightgrey", 0xD3D3D3 }, { "whitesmoke", 0xF5F5F5 },
        { "darkblue", 0x00008B }, { "darkred", 0x8B0000 }, { "darkgreen", 0x006400 },
        { "gold", 0xFFD700 }, { "pink", 0xFFC0CB }, { "brown", 0xA52A2A }, { "beige", 0xF5F5DC },
        { "ivory", 0xFFFFF0 }, { "linen", 0xFAF0E6 }, { "snow", 0xFFFAFA }, { "dimgray", 0x696969 },
        { "steelblue", 0x4682B4 }, { "royalblue", 0x4169E1 }, { "crimson", 0xDC143C },
    };
    for (unsigned int i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        if (str_len(names[i].name) == n && starts_with(v, names[i].name))
        {
            *out = names[i].rgb;
            return 1;
        }
    return 0;
}

/* "16px", "1.5em", "x-large" -> 2 heading size, 1 larger, 0 normal. */
static int font_size_class(const char *v, int n)
{
    if (starts_with(v, "xx-large") || starts_with(v, "x-large") || starts_with(v, "xxx-large"))
        return 2;
    if (starts_with(v, "large") || starts_with(v, "larger"))
        return 1;

    int whole = 0, frac = 0, i = 0;
    while (i < n && v[i] >= '0' && v[i] <= '9')
        whole = whole * 10 + v[i++] - '0';
    if (i < n && v[i] == '.')
        for (i++; i < n && v[i] >= '0' && v[i] <= '9'; i++)
            if (frac < 10) frac = frac * 10 + v[i] - '0';
    int tenths = whole * 10 + (frac >= 10 ? frac / 10 : frac);

    if (starts_with(v + i, "px"))
        return whole >= 26 ? 2 : whole >= 19 ? 1 : 0;
    if (starts_with(v + i, "pt"))
        return whole >= 20 ? 2 : whole >= 14 ? 1 : 0;
    if (starts_with(v + i, "em") || starts_with(v + i, "rem") || v[i] == '%')
    {
        if (v[i] == '%')
            tenths = whole / 10;
        return tenths >= 16 ? 2 : tenths >= 12 ? 1 : 0;
    }
    return 0;
}

/* "color: red; display: none" -> props. */
/* "12px" "1.5em" "2rem" "50%" "0" -> pixels (or the percentage, *pct = 1). -9999: not a length. */
static int css_length(const char *v, int vl, int *pct)
{
    int whole = 0, frac = 0, fdig = 0, k = 0, neg = 0, any = 0;

    *pct = 0;
    if (k < vl && v[k] == '-') { neg = 1; k++; }
    for (; k < vl && v[k] >= '0' && v[k] <= '9'; k++) { whole = whole * 10 + v[k] - '0'; any = 1; if (whole > 100000) whole = 100000; }
    if (k < vl && v[k] == '.')
        for (k++; k < vl && v[k] >= '0' && v[k] <= '9'; k++)
            if (fdig < 2) { frac = frac * 10 + v[k] - '0'; fdig++; any = 1; }
    if (!any)
        return starts_with(v, "auto") ? -9998 : -9999;
    while (fdig < 2) { frac *= 10; fdig++; }
    int hundredths = whole * 100 + frac;
    int px;
    if (k < vl && v[k] == '%') { *pct = 1; px = hundredths / 100; }
    else if (k + 1 < vl && (v[k] == 'e' || v[k] == 'r') && (v[k + 1] == 'm' || v[k + 1] == 'e'))
        px = hundredths * 16 / 100;                     /* em / rem */
    else if (k + 1 < vl && v[k] == 'v' && v[k + 1] == 'w')
    {
        *pct = 1;
        px = hundredths / 100;
    }
    else if (k + 1 < vl && v[k] == 'c' && v[k + 1] == 'h')
        px = hundredths * 8 / 100;
    else if (k + 1 < vl && v[k] == 'p' && v[k + 1] == 't')
        px = hundredths * 4 / 300;
    else
        px = hundredths / 100;
    return neg ? -px : px;
}

/* The next word of a value ("10px 20px"): its start and length. */
static int css_word(const char *v, int vl, int *k, int *len)
{
    while (*k < vl && (is_space(v[*k]) || v[*k] == ','))
        (*k)++;
    if (*k >= vl)
        return 0;
    int s = *k, par = 0;
    while (*k < vl && ((!is_space(v[*k]) && v[*k] != ',') || par))
    {
        if (v[*k] == '(') par++;
        if (v[*k] == ')' && par) par--;
        (*k)++;
    }
    *len = *k - s;
    *k = s;
    return 1;
}

static void css_tracks(const char *v, int vl, struct css_props *p)
{
    int k = 0, len, n = 0;

    p->grid_n = 0;
    p->grid_min = 0;
    while (n < TRACKS && css_word(v, vl, &k, &len))
    {
        const char *w = v + k;
        if (starts_with(w, "repeat("))
        {
            /* repeat(3, 1fr) / repeat(auto-fill, minmax(200px, 1fr)) */
            const char *a = w + 7;
            int pct;
            if (starts_with(a, "auto-fill") || starts_with(a, "auto-fit"))
            {
                const char *m = a;
                while (m < w + len && !(*m >= '0' && *m <= '9'))
                    m++;
                int min = css_length(m, (int)(w + len - m), &pct);
                p->grid_min = (short)(min > 40 && !pct ? min : 200);
                p->grid_n = 0;
                return;
            }
            int count = 0;
            while (*a >= '0' && *a <= '9') count = count * 10 + *a++ - '0';
            while (*a == ',' || *a == ' ') a++;
            int t = -1;
            if (!starts_with(a, "minmax"))
            {
                int l = css_length(a, (int)(w + len - a), &pct);
                if (l > 0 && !pct && !contains(a, "fr")) t = l;
            }
            for (int i = 0; i < count && n < TRACKS; i++)
                p->track[n++] = (short)t;
        }
        else
        {
            int pct, l = css_length(w, len, &pct);
            int fr = len > 2 && w[len - 2] == 'f' && w[len - 1] == 'r';
            p->track[n++] = (short)(fr || l <= 0 || pct || starts_with(w, "minmax") || starts_with(w, "auto") ? -1 : l);
        }
        k += len;
    }
    p->grid_n = (signed char)n;
}

static void parse_decls(const char *d, int n, struct css_props *p)
{
    int i = 0;

    while (i < n)
    {
        while (i < n && (is_space(d[i]) || d[i] == ';'))
            i++;
        int ns = i;
        while (i < n && d[i] != ':' && d[i] != ';')
            i++;
        int ne = i;
        if (i >= n || d[i] != ':')
        {
            while (i < n && d[i] != ';') i++;
            continue;
        }
        i++;
        while (i < n && is_space(d[i]))
            i++;
        int vs = i;
        int paren = 0;
        while (i < n && (d[i] != ';' || paren))
        {
            if (d[i] == '(') paren++;
            if (d[i] == ')' && paren) paren--;
            i++;
        }
        int ve = i;
        while (ne > ns && is_space(d[ne - 1])) ne--;
        while (ve > vs && is_space(d[ve - 1])) ve--;

        /* Drop "!important". */
        for (int k = vs; k < ve; k++)
            if (d[k] == '!')
            {
                ve = k;
                while (ve > vs && is_space(d[ve - 1])) ve--;
                break;
            }

        const char *name = d + ns, *v = d + vs;
        int nl = ne - ns, vl = ve - vs;
        #define PROP(s) (nl == str_len(s) && starts_with(name, s))

        int pct;
        if (PROP("display"))
            p->display = starts_with(v, "none") ? 1 : (starts_with(v, "inline") ? 3 :
                         starts_with(v, "flex") ? 4 : starts_with(v, "grid") ? 5 :
                         (starts_with(v, "block") || starts_with(v, "list-item") || starts_with(v, "table")) ? 2 : p->display);
        else if (PROP("flex-direction"))
            p->column = (unsigned char)(starts_with(v, "column") ? 1 : 2);
        else if (PROP("flex-wrap"))
            p->wrap = (unsigned char)(starts_with(v, "wrap") ? 1 : 2);
        else if (PROP("flex-flow"))
        {
            if (contains(v, "column")) p->column = 1; else if (contains(v, "row")) p->column = 2;
            if (contains(v, "nowrap")) p->wrap = 2; else if (contains(v, "wrap")) p->wrap = 1;
        }
        else if (PROP("justify-content"))
            p->justify = (unsigned char)(contains(v, "center") ? 2 : contains(v, "between") || contains(v, "around") ||
                                         contains(v, "evenly") ? 3 : contains(v, "end") ? 4 : 1);
        else if (PROP("gap") || PROP("column-gap") || PROP("grid-gap") || PROP("grid-column-gap"))
        {
            int k = 0, len;
            if (PROP("gap") && css_word(v, vl, &k, &len) && k + len < vl)
            {
                k += len;                       /* gap: rows columns */
                css_word(v, vl, &k, &len);
            }
            int g = css_length(v + k, vl - k, &pct);
            if (g >= 0 && !pct) { p->gap = (unsigned char)(g > 80 ? 80 : g); p->has_gap = 1; }
        }
        else if (PROP("grid-template-columns"))
            css_tracks(v, vl, p);
        else if (PROP("width") || PROP("max-width") || PROP("flex-basis") || PROP("min-width"))
        {
            int l = css_length(v, vl, &pct);
            if (l > 0 && l < 4000)
            {
                if (PROP("width")) { p->width = (short)l; p->width_pct = (unsigned char)pct; p->has_width = 1; }
                else if (PROP("max-width")) { p->max_width = (short)l; p->max_pct = (unsigned char)pct; p->has_max = 1; }
                else if (PROP("flex-basis")) { p->basis = (short)l; p->basis_pct = (unsigned char)pct; p->has_basis = 1; }
            }
        }
        else if (PROP("flex-grow"))
            p->grow = (unsigned char)(v[0] >= '1' && v[0] <= '9' ? 1 : 2);
        else if (PROP("flex"))
        {
            p->grow = (unsigned char)((v[0] >= '1' && v[0] <= '9') || starts_with(v, "auto") ? 1 : 2);
            /* flex: 0 0 240px -> the last word is the size */
            int k = 0, len, last = -1, last_len = 0;
            while (css_word(v, vl, &k, &len)) { last = k; last_len = len; k += len; }
            if (last >= 0)
            {
                int l = css_length(v + last, last_len, &pct);
                int unit = last_len > 0 && (v[last + last_len - 1] == 'x' || v[last + last_len - 1] == '%' ||
                                            v[last + last_len - 1] == 'm');
                if (l > 0 && unit) { p->basis = (short)l; p->basis_pct = (unsigned char)pct; p->has_basis = 1; }
            }
        }
        else if (PROP("padding") || PROP("padding-top") || PROP("padding-right") || PROP("padding-bottom") ||
                 PROP("padding-left") || PROP("padding-inline") || PROP("padding-block"))
        {
            int val[4], cnt = 0, k = 0, len;
            while (cnt < 4 && css_word(v, vl, &k, &len))
            {
                int l = css_length(v + k, len, &pct);
                val[cnt++] = l < 0 || pct ? 0 : l > 100 ? 100 : l;
                k += len;
            }
            if (!cnt) continue;
            if (!p->has_pad)
                for (int q = 0; q < 4; q++) p->pad[q] = -1;
            p->has_pad = 1;
            if (PROP("padding"))
            {
                int t = val[0], r = cnt > 1 ? val[1] : t, b = cnt > 2 ? val[2] : t, l = cnt > 3 ? val[3] : r;
                p->pad[0] = (signed char)t; p->pad[1] = (signed char)r; p->pad[2] = (signed char)b; p->pad[3] = (signed char)l;
            }
            else if (PROP("padding-inline")) { p->pad[1] = p->pad[3] = (signed char)val[0]; if (cnt > 1) p->pad[1] = (signed char)val[1]; }
            else if (PROP("padding-block")) { p->pad[0] = p->pad[2] = (signed char)val[0]; if (cnt > 1) p->pad[2] = (signed char)val[1]; }
            else p->pad[PROP("padding-top") ? 0 : PROP("padding-right") ? 1 : PROP("padding-bottom") ? 2 : 3] = (signed char)val[0];
        }
        else if (PROP("margin") || PROP("margin-inline"))
        {
            /* Only "auto" on both sides matters: centred. */
            int k = 0, len, words[4], cnt = 0;
            while (cnt < 4 && css_word(v, vl, &k, &len))
            {
                words[cnt++] = starts_with(v + k, "auto");
                k += len;
            }
            if (cnt == 1 || (PROP("margin-inline") && cnt == 1)) p->margin_auto = (unsigned char)words[0];
            else if (cnt >= 2) p->margin_auto = (unsigned char)(words[1] && (cnt < 4 || words[3]));
        }
        else if (PROP("margin-left") || PROP("margin-right"))
        {
            if (starts_with(v, "auto")) p->margin_auto = 1;
        }
        else if (PROP("border-radius"))
        {
            int l = css_length(v, vl, &pct);
            if (l >= 0) { p->radius = (unsigned char)(pct ? 24 : l > 40 ? 40 : l); p->has_radius = 1; }
        }
        else if (PROP("border") || PROP("border-top") || PROP("border-bottom") || PROP("outline"))
        {
            u32 c;
            int k = 0, len;
            if (starts_with(v, "none") || starts_with(v, "0"))
                continue;
            while (css_word(v, vl, &k, &len))
            {
                if (parse_color(v + k, len, &c)) { p->border = c; p->has_border = PROP("border") ? 1 : 2; break; }
                k += len;
            }
        }
        else if (PROP("visibility"))
        {
            if (starts_with(v, "hidden"))
                p->display = 1;
        }
        else if (PROP("color"))
        {
            u32 c;
            if (parse_color(v, vl, &c)) { p->color = c; p->has_color = 1; }
        }
        else if (PROP("background-color") || PROP("background"))
        {
            /* The colour among the values (background: url(x) #fff no-repeat). */
            u32 c;
            int k = 0;
            while (k < vl)
            {
                while (k < vl && is_space(v[k])) k++;
                int s0 = k, par = 0;
                while (k < vl && (!is_space(v[k]) || par))
                {
                    if (v[k] == '(') par++;
                    if (v[k] == ')' && par) par--;
                    k++;
                }
                if (k > s0 && parse_color(v + s0, k - s0, &c))
                {
                    p->bg = c;
                    p->has_bg = 1;
                    break;
                }
                if (k - s0 >= 11 && starts_with(v + s0, "transparent"))
                    break;
            }
        }
        else if (PROP("list-style") || PROP("list-style-type"))
            p->list_none = starts_with(v, "none") ? 1 : 2;
        else if (PROP("position"))
            p->position = starts_with(v, "relative") ? 2 : starts_with(v, "absolute") ? 3 :
                          starts_with(v, "fixed") ? 4 : starts_with(v, "sticky") || starts_with(v, "-webkit-sticky") ? 5 : 1;
        else if (PROP("top") || PROP("right") || PROP("bottom") || PROP("left") || PROP("inset"))
        {
            int val[4], cnt = 0, k = 0, len, pcts = 0;
            while (cnt < 4 && css_word(v, vl, &k, &len))
            {
                int pc;
                val[cnt] = css_length(v + k, len, &pc);
                if (pc) pcts |= 1 << cnt;
                cnt++;
                k += len;
            }
            if (!cnt) continue;
            for (int q = 0; q < 4; q++)
            {
                int from = PROP("inset") ? (cnt == 1 ? 0 : cnt == 2 ? q & 1 : cnt == 3 ? (q == 3 ? 1 : q) : q) : 0;
                int side = PROP("inset") ? q : PROP("top") ? 0 : PROP("right") ? 1 : PROP("bottom") ? 2 : 3;
                if (!PROP("inset") && q) break;
                p->off_set &= (unsigned char)~(1 << side);
                p->off_pct &= (unsigned char)~(1 << side);
                if (val[from] <= -9998) continue;           /* auto */
                p->off[side] = (short)(val[from] > 9000 ? 9000 : val[from] < -9000 ? -9000 : val[from]);
                p->off_set |= (unsigned char)(1 << side);
                if (pcts & (1 << from)) p->off_pct |= (unsigned char)(1 << side);
            }
        }
        else if (PROP("z-index"))
        {
            if (!starts_with(v, "auto"))
            {
                int z = css_length(v, vl, &pct);
                if (z > -9998) { p->z = (short)(z > 9999 ? 9999 : z < -9999 ? -9999 : z); p->has_z = 1; }
            }
        }
        else if (PROP("float"))
            p->float_side = starts_with(v, "left") || starts_with(v, "inline-start") ? 1 :
                            starts_with(v, "right") || starts_with(v, "inline-end") ? 2 : 3;
        else if (PROP("clear"))
            p->clear = starts_with(v, "left") ? 1 : starts_with(v, "right") ? 2 :
                       starts_with(v, "both") ? 3 : 4;
        else if (PROP("overflow") || PROP("overflow-y"))
            p->overflow = starts_with(v, "hidden") || starts_with(v, "clip") ? 2 :
                          starts_with(v, "auto") || starts_with(v, "scroll") || starts_with(v, "overlay") ? 3 : 1;
        else if (PROP("clip") || PROP("clip-path"))
        {
            if (contains_n(v, vl, "rect(0") || contains_n(v, vl, "inset(50%") || contains_n(v, vl, "rect(1px"))
                p->clipped = 1;
        }
        else if (PROP("height") || PROP("min-height"))
        {
            int l = css_length(v, vl, &pct);
            int vh = contains_n(v, vl, "vh");
            if (vh && l > 0)
                l = (HEIGHT - BAR_H) * l / 100, pct = 0;
            if (l > -9998 && !pct)
            {
                if (l < 0) l = 0;
                if (l > 4000) l = 4000;
                if (PROP("height")) { p->height = (short)l; p->has_height = 1; }
                else { p->min_height = (short)l; p->has_minh = 1; }
            }
        }
        else if (PROP("line-height"))
        {
            if (starts_with(v, "normal"))
            {
                p->lh = 0;
                p->has_lh = 1;
            }
            else
            {
                int l = css_length(v, vl, &pct);
                int bare = vl > 0 && ((v[vl - 1] >= '0' && v[vl - 1] <= '9') || v[vl - 1] == '.');
                if (l > -9998)
                {
                    if (bare || pct)
                    {
                        /* a multiple: css_length gave whole pixels, so work from the text again */
                        int whole = 0, frac = 0, fd = 0, k = 0;
                        for (; k < vl && v[k] >= '0' && v[k] <= '9'; k++) whole = whole * 10 + v[k] - '0';
                        if (k < vl && v[k] == '.')
                            for (k++; k < vl && v[k] >= '0' && v[k] <= '9'; k++)
                                if (fd < 2) { frac = frac * 10 + v[k] - '0'; fd++; }
                        while (fd < 2) { frac *= 10; fd++; }
                        int m = whole * 100 + frac;
                        if (pct) m = whole;             /* 150% */
                        if (m >= 50 && m <= 400) { p->lh = (short)-m; p->has_lh = 1; }
                    }
                    else if (l >= 6 && l <= 200)
                    {
                        p->lh = (short)l;
                        p->has_lh = 1;
                    }
                }
            }
        }
        else if (PROP("font-family"))
        {
            /* The first family we can show. */
            int mono = 0, k = 0;
            for (; k + 4 <= vl; k++)
                if (starts_with(v + k, "mono") || starts_with(v + k, "Mono") || starts_with(v + k, "Courier") ||
                    starts_with(v + k, "courier") || starts_with(v + k, "Consolas") || starts_with(v + k, "Menlo"))
                {
                    mono = 1;
                    break;
                }
            /* Only if the first choice is a monospace one: "Inter, monospace" stays normal. */
            int comma = 0;
            for (int q = 0; q < k && q < vl; q++)
                if (v[q] == ',') comma = 1;
            p->family = mono && !comma ? 2 : 1;
            p->family_name = v;
            p->family_len = (short)vl;
        }
        else if (PROP("font-weight"))
        {
            p->bold = (starts_with(v, "bold") || (v[0] >= '6' && v[0] <= '9' && vl == 3)) ? 1 : 2;
            p->weight = (short)(starts_with(v, "bold") ? 700 : starts_with(v, "normal") ? 400 :
                                starts_with(v, "lighter") ? 300 : starts_with(v, "bolder") ? 700 :
                                vl == 3 && v[0] >= '1' && v[0] <= '9' ? (v[0] - '0') * 100 : 0);
        }
        else if (PROP("font-style"))
            p->italic = starts_with(v, "italic") || starts_with(v, "oblique") ? 1 : 2;
        else if (PROP("text-decoration") || PROP("text-decoration-line"))
            p->underline = contains(v, "underline") && !starts_with(v, "none") ? 1 : 2;
        else if (PROP("text-align"))
            p->align = starts_with(v, "center") ? 2 : starts_with(v, "right") || starts_with(v, "end") ? 3 : 1;
        else if (PROP("font-size"))
        {
            int big = font_size_class(v, vl);
            p->big = big ? (signed char)big : 3;          /* 3: explicitly normal */
            int l = css_length(v, vl, &pct);
            if (l > -9998 && !pct && l >= 6 && l <= 160)
                p->font_px = (short)l;
        }
        else if (PROP("font"))
        {
            /* font: bold 20px sans-serif */
            if (contains(v, "bold"))
                p->bold = 1;
            for (int k = 0; k < vl; k++)
                if (v[k] >= '0' && v[k] <= '9' && (k == 0 || is_space(v[k - 1])))
                {
                    int big = font_size_class(v + k, vl - k);
                    if (big) p->big = (signed char)big;
                    break;
                }
        }
        #undef PROP
    }
}

/* Later settings win. */
static void merge_props(struct css_props *to, const struct css_props *from)
{
    if (from->display) to->display = from->display;
    if (from->bold) to->bold = from->bold;
    if (from->italic) to->italic = from->italic;
    if (from->underline) to->underline = from->underline;
    if (from->align) to->align = from->align;
    if (from->big) to->big = from->big;
    if (from->has_color) { to->has_color = 1; to->color = from->color; }
    if (from->has_bg) { to->has_bg = 1; to->bg = from->bg; }
    if (from->has_width) { to->has_width = 1; to->width = from->width; to->width_pct = from->width_pct; }
    if (from->has_max) { to->has_max = 1; to->max_width = from->max_width; to->max_pct = from->max_pct; }
    if (from->has_basis) { to->has_basis = 1; to->basis = from->basis; to->basis_pct = from->basis_pct; }
    if (from->has_pad)
    {
        if (!to->has_pad)
            for (int q = 0; q < 4; q++) to->pad[q] = -1;
        to->has_pad = 1;
        for (int q = 0; q < 4; q++)
            if (from->pad[q] >= 0) to->pad[q] = from->pad[q];
    }
    if (from->margin_auto) to->margin_auto = from->margin_auto;
    if (from->has_radius) { to->has_radius = 1; to->radius = from->radius; }
    if (from->has_border) { to->has_border = from->has_border; to->border = from->border; }
    if (from->wrap) to->wrap = from->wrap;
    if (from->grow) to->grow = from->grow;
    if (from->column) to->column = from->column;
    if (from->justify) to->justify = from->justify;
    if (from->has_gap) { to->has_gap = 1; to->gap = from->gap; }
    if (from->position) to->position = from->position;
    if (from->list_none) to->list_none = from->list_none;
    if (from->weight) to->weight = from->weight;
    if (from->font_px) to->font_px = from->font_px;
    if (from->family_name) { to->family_name = from->family_name; to->family_len = from->family_len; }
    if (from->float_side) to->float_side = from->float_side;
    if (from->clear) to->clear = from->clear;
    if (from->overflow) to->overflow = from->overflow;
    if (from->clipped) to->clipped = 1;
    if (from->family) to->family = from->family;
    for (int q = 0; q < 4; q++)
        if (from->off_set & (1 << q))
        {
            to->off[q] = from->off[q];
            to->off_set |= (unsigned char)(1 << q);
            to->off_pct = (unsigned char)((to->off_pct & ~(1 << q)) | (from->off_pct & (1 << q)));
        }
    if (from->has_z) { to->has_z = 1; to->z = from->z; }
    if (from->has_height) { to->has_height = 1; to->height = from->height; }
    if (from->has_minh) { to->has_minh = 1; to->min_height = from->min_height; }
    if (from->has_lh) { to->has_lh = 1; to->lh = from->lh; }
    if (from->grid_n || from->grid_min)
    {
        to->grid_n = from->grid_n;
        to->grid_min = from->grid_min;
        for (int q = 0; q < TRACKS; q++) to->track[q] = from->track[q];
    }
}

/* One simple selector ("div.note", ".x", "#main", "p") -> a rule; 0 if it isn't simple. */
/* One compound ("div.card#main") into tag / classes / id. 0 = can't use it. */
static int parse_compound(const char *s, int n, char *tag, char cls[][28], int max_cls, char *id)
{
    int i = 0, classes = 0;

    tag[0] = id[0] = 0;
    for (int k = 0; k < max_cls; k++)
        cls[k][0] = 0;
    if (n <= 0)
        return 0;
    while (i < n)
    {
        char kind = 't';
        if (s[i] == '.' || s[i] == '#')
            kind = s[i++];
        else if (i > 0)
            return 0;               /* :hover, [attr], ::before...: not used */

        int st = i;
        while (i < n && ((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z') ||
                         (s[i] >= '0' && s[i] <= '9') || s[i] == '-' || s[i] == '_'))
            i++;
        int len = i - st;
        if (len <= 0)
            return 0;

        char *to = kind == 't' ? tag : kind == '#' ? id : classes < max_cls ? cls[classes++] : 0;
        int max = kind == 't' ? 12 : 28;
        if (!to || len >= max)
            return 0;
        for (int k = 0; k < len; k++)
            to[k] = (char)lower(s[st + k]);
        to[len] = 0;
    }
    return 1;
}

static int parse_selector(const char *s, int n, struct css_rule *r)
{
    while (n > 0 && is_space(*s)) { s++; n--; }
    while (n > 0 && is_space(s[n - 1])) n--;
    if (n <= 0)
        return 0;

    /* The last compound is the element; the one before it (if any) an ancestor. */
    int end = n, start = n;
    while (start > 0 && !is_space(s[start - 1]) && s[start - 1] != '>' && s[start - 1] != '+' && s[start - 1] != '~')
        start--;
    if (!parse_compound(s + start, end - start, r->tag, r->cls, 2, r->id))
        return 0;

    r->a_tag[0] = r->a_cls[0] = r->a_id[0] = 0;
    int k = start;
    while (k > 0 && (is_space(s[k - 1]) || s[k - 1] == '>'))
        k--;
    if (k > 0)
    {
        if (s[k - 1] == '+' || s[k - 1] == '~')
            return 0;               /* siblings: not followed */
        int a_end = k;
        while (k > 0 && !is_space(s[k - 1]) && s[k - 1] != '>' && s[k - 1] != '+' && s[k - 1] != '~')
            k--;
        char cls[1][28];
        if (!parse_compound(s + k, a_end - k, r->a_tag, cls, 1, r->a_id))
            return 0;
        str_copy(r->a_cls, cls[0], sizeof(r->a_cls));
        if (!r->a_tag[0] && !r->a_cls[0] && !r->a_id[0])
            return 0;
        /* "html body", "body .x": every element is inside those. */
        if (!r->a_cls[0] && !r->a_id[0] && (str_eq(r->a_tag, "html") || str_eq(r->a_tag, "body")))
            r->a_tag[0] = 0;
    }
    return 1;
}

/* "(min-width: 768px) and (max-width: 1200px)", "screen", "print"... */
static const char *strstr_local(const char *h, const char *w)
{
    for (; *h; h++)
        if (starts_with(h, w))
            return h;
    return 0;
}

static int media_matches(const char *c, int n)
{
    char q[160];
    int k = n < 159 ? n : 159;
    for (int i = 0; i < k; i++)
        q[i] = (char)lower(c[i]);
    q[k] = 0;
    int room = WIDTH - side_w();

    if (contains(q, "print") && !contains(q, "screen"))
        return 0;
    if (contains(q, "prefers-color-scheme"))
        return contains(q, "dark") ? !theme.light : theme.light;
    if (contains(q, "prefers-reduced-motion") || contains(q, "hover: none") || contains(q, "pointer: coarse") ||
        contains(q, "orientation: portrait"))
        return 0;
    for (const char *p = q; (p = strstr_local(p, "width")); p += 5)
    {
        int is_min = p >= q + 4 && starts_with(p - 4, "min-");
        int is_max = p >= q + 4 && starts_with(p - 4, "max-");
        const char *v = p + 5;
        while (*v == ':' || *v == ' ')
            v++;
        int pct, px = css_length(v, str_len(v), &pct);
        if (px <= 0 || pct)
            continue;
        if (is_min && room < px) return 0;
        if (is_max && room > px) return 0;
    }
    return 1;
}

/* @font-face { font-family: X; src: url(a.woff2) format("woff2"), url(a.ttf); font-weight: 600 } */
static void font_face_rule(const char *d, int n)
{
    const char *fam = 0, *src = 0;
    int fl = 0, sl = 0, weight = 400;
    for (int i = 0; i < n;)
    {
        while (i < n && (is_space(d[i]) || d[i] == ';')) i++;
        int ps = i;
        while (i < n && d[i] != ':' && d[i] != ';') i++;
        int pe = i;
        if (i >= n || d[i] != ':') continue;
        i++;
        while (i < n && is_space(d[i])) i++;
        int vs = i;
        char q = 0;
        while (i < n && (q || d[i] != ';'))
        {
            if (d[i] == '"' || d[i] == '\'') q = q == d[i] ? 0 : q ? q : d[i];
            i++;
        }
        int ve = i;
        while (ve > vs && is_space(d[ve - 1])) ve--;
        if (pe - ps == 11 && starts_with(d + ps, "font-family")) { fam = d + vs; fl = ve - vs; }
        else if (pe - ps == 3 && starts_with(d + ps, "src")) { src = d + vs; sl = ve - vs; }
        else if (pe - ps == 11 && starts_with(d + ps, "font-weight"))
        {
            int w = 0;
            for (int k = vs; k < ve && d[k] >= '0' && d[k] <= '9'; k++) w = w * 10 + d[k] - '0';
            weight = starts_with(d + vs, "bold") ? 700 : w >= 100 && w <= 900 ? w : 400;
        }
    }
    if (!fam || !src)
        return;

    /* The first url() we can read: TrueType, OpenType with TrueType inside, or WOFF (not WOFF2). */
    for (int k = 0; k + 4 < sl; k++)
    {
        if (!starts_with(src + k, "url("))
            continue;
        int a = k + 4, b = a;
        while (b < sl && src[b] != ')') b++;
        int e = b;
        while (a < e && (src[a] == '"' || src[a] == '\'' || src[a] == ' ')) a++;
        while (e > a && (src[e - 1] == '"' || src[e - 1] == '\'' || src[e - 1] == ' ')) e--;
        char href[IMG_URL];
        int len = e - a < IMG_URL - 1 ? e - a : IMG_URL - 1;
        for (int c = 0; c < len; c++) href[c] = src[a + c];
        href[len] = 0;
        /* format(...) after it */
        int f = b + 1;
        while (f < sl && src[f] != ',' && !starts_with(src + f, "format(")) f++;
        int woff2 = contains_n(href, len, ".woff2") || (f < sl && starts_with(src + f, "format(") &&
                                                        contains_n(src + f, sl - f < 24 ? sl - f : 24, "woff2"));
        int known = contains_n(href, len, ".ttf") || contains_n(href, len, ".otf") ||
                    (contains_n(href, len, ".woff") && !contains_n(href, len, ".woff2")) ||
                    (f < sl && starts_with(src + f, "format(") &&
                     (contains_n(src + f, 24, "truetype") || contains_n(src + f, 24, "opentype") ||
                      (contains_n(src + f, 24, "woff") && !contains_n(src + f, 24, "woff2"))));
        if (woff2 || !known || starts_with(href, "data:"))
        {
            k = b;
            continue;
        }
        char url[IMG_URL];
        resolve_link(href, path, url, IMG_URL);
        face_add(fam, fl, weight, url, 0);
        return;
    }
}

static void parse_css(const char *t, int n)
{
    int i = 0;

    while (i < n && rule_count < MAX_RULES)
    {
        while (i < n && is_space(t[i]))
            i++;
        if (i >= n)
            break;

        if (t[i] == '/' && i + 1 < n && t[i + 1] == '*')
        {
            i += 2;
            while (i + 1 < n && !(t[i] == '*' && t[i + 1] == '/'))
                i++;
            i += 2;
            continue;
        }

        if (t[i] == '<' || t[i] == '-' || t[i] == '}')
        {
            i++;                        /* <!-- -->, stray braces */
            continue;
        }

        if (t[i] == '@')
        {
            /* @media for this window's width: its rules count. Other @ blocks: skipped. */
            int at = i;
            while (i < n && t[i] != '{' && t[i] != ';')
                i++;
            if (i < n && t[i] == '{' && starts_with(t + at, "@font-face"))
            {
                int start = ++i;
                while (i < n && t[i] != '}')
                    i++;
                font_face_rule(t + start, i - start);
                i++;
                continue;
            }
            if (i < n && t[i] == '{' && starts_with(t + at, "@media") && media_matches(t + at + 6, i - at - 6))
            {
                int nest = 0, start = i + 1;
                for (; i < n; i++)
                {
                    if (t[i] == '{') nest++;
                    else if (t[i] == '}' && --nest == 0) break;
                }
                parse_css(t + start, i - start);
                i++;
                continue;
            }
            if (i < n && t[i] == '{')
            {
                int nest = 0;
                for (; i < n; i++)
                {
                    if (t[i] == '{') nest++;
                    else if (t[i] == '}' && --nest == 0) { i++; break; }
                }
            }
            else
                i++;
            continue;
        }

        int sel = i;
        while (i < n && t[i] != '{' && t[i] != '}')
            i++;
        if (i >= n || t[i] == '}')
        {
            i++;
            continue;
        }
        int sel_end = i++;
        int dec = i;
        while (i < n && t[i] != '}')
            i++;
        int dec_end = i++;

        struct css_props props = { 0 };
        parse_decls(t + dec, dec_end - dec, &props);
        if (!props.display && !props.bold && !props.italic && !props.underline && !props.align &&
            !props.big && !props.has_color && !props.has_bg && !props.has_width && !props.has_max &&
            !props.has_basis && !props.has_pad && !props.margin_auto && !props.has_radius &&
            !props.has_border && !props.wrap && !props.column && !props.justify && !props.has_gap && !props.grow &&
            !props.grid_n && !props.grid_min && !props.position && !props.float_side && !props.clear &&
            !props.overflow && !props.off_set && !props.has_z && !props.has_height && !props.has_minh &&
            !props.has_lh && !props.family && !props.clipped && !props.list_none && !props.weight &&
            !props.font_px && !props.family_name)
            continue;

        /* "a, b, c { }": each selector on its own. */
        int s0 = sel;
        for (int k = sel; k <= sel_end && rule_count < MAX_RULES; k++)
            if (k == sel_end || t[k] == ',')
            {
                struct css_rule *r = &rules[rule_count];
                if (parse_selector(t + s0, k - s0, r))
                {
                    r->p = props;
                    rule_count++;
                }
                s0 = k + 1;
            }
    }
}

/* All the CSS for this page: style sheets, then <style> blocks. */
static void collect_css(void)
{
    rule_count = 0;
    parse_css(css_text, css_len);

    for (const char *p = page; *p; p++)
        if (*p == '<' && starts_with(p + 1, "style"))
        {
            while (*p && *p != '>')
                p++;
            if (!*p)
                break;
            const char *start = ++p;
            while (*p && !starts_with(p, "</style"))
                p++;
            parse_css(start, (int)(p - start));
            if (!*p)
                break;
        }
}

/* Is word one of the classes in "a b c"? */
static int has_class(const char *list, const char *word)
{
    int k = str_len(word);

    for (const char *p = list; *p; )
    {
        while (*p && is_space(*p))
            p++;
        const char *s = p;
        while (*p && !is_space(*p))
            p++;
        if (p - s == k)
        {
            int same = 1;
            for (int i = 0; i < k; i++)
                if (lower(s[i]) != word[i])
                    same = 0;
            if (same)
                return 1;
        }
    }
    return 0;
}

/* What CSS says about this element (tag name, then the tag's text for its attributes). */
static int inside_like(const char *a_tag, const char *a_cls, const char *a_id);

static void element_props(const char *name, int name_len, const char *tag, int n, struct css_props *out)
{
    char cls[160], id[40], st[512];
    int have_cls = attribute(tag, n, "class", cls, sizeof(cls));
    int have_id = attribute(tag, n, "id", id, sizeof(id));

    for (int i = 0; id[i] && have_id; i++)
        id[i] = (char)lower(id[i]);

    for (int r = 0; r < rule_count; r++)
    {
        struct css_rule *rule = &rules[r];

        if (rule->tag[0] && (str_len(rule->tag) != name_len || !starts_with(name, rule->tag)))
            continue;
        if (rule->id[0] && (!have_id || !str_eq(rule->id, id)))
            continue;
        if (rule->cls[0][0] && (!have_cls || !has_class(cls, rule->cls[0])))
            continue;
        if (rule->cls[1][0] && (!have_cls || !has_class(cls, rule->cls[1])))
            continue;
        if ((rule->a_tag[0] || rule->a_cls[0] || rule->a_id[0]) && !inside_like(rule->a_tag, rule->a_cls, rule->a_id))
            continue;
        merge_props(out, &rule->p);
    }

    /* Old-style attributes. */
    char v[40];
    u32 c;
    if (attribute(tag, n, "bgcolor", v, sizeof(v)) && parse_color(v, str_len(v), &c))
    {
        out->bg = c;
        out->has_bg = 1;
    }
    if (name_len == 4 && starts_with(name, "font") && attribute(tag, n, "color", v, sizeof(v)) &&
        parse_color(v, str_len(v), &c))
    {
        out->color = c;
        out->has_color = 1;
    }
    if (attribute(tag, n, "align", v, sizeof(v)) && name_len != 3 && name_len != 5)  /* not img / table */
        out->align = starts_with(v, "center") || starts_with(v, "middle") ? 2 : starts_with(v, "right") ? 3 : 1;
    if (has_attr(tag, n, "hidden") && !(name_len == 5 && starts_with(name, "input")))
        out->display = 1;

    /* style="...": last, so it wins. */
    if (attribute(tag, n, "style", st, sizeof(st)))
    {
        struct css_props inl = { 0 };
        parse_decls(st, str_len(st), &inl);
        merge_props(out, &inl);
    }
}

/* How bright a colour looks, 0..255. */
static int brightness(u32 c)
{
    return (int)(((c >> 16) & 255) * 299 + ((c >> 8) & 255) * 587 + (c & 255) * 114) / 1000;
}

/* A text colour that can be read on bg: the one asked for, unless it's too close. */
static u32 readable(u32 want, u32 bg)
{
    int a = brightness(want), b = brightness(bg);
    int diff = a > b ? a - b : b - a;

    if (diff >= 70)
        return want;
    return b > 140 ? 0x1A1F29 : 0xE8ECF4;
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
            if ((apart || !(boxes[i].group & 0x80)) && (boxes[i].type != BOX_BACK || boxes[i].h))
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
    f->node = mx_number(tag, n);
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
            f->node = mx_number(tag, n);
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

static void image_tag(const char *tag, int n, struct style *st, int side)
{
    char src[IMG_URL], alt[96];

    if (st->hidden)
        return;

    if ((!attribute(tag, n, "src", src, sizeof(src)) || !src[0] || starts_with(src, "data:image/gif")) && !attribute(tag, n, "data-src", src, sizeof(src)))
        src[0] = 0;
    if (!attribute_text(tag, n, "alt", alt, sizeof(alt)))
        alt[0] = 0;

    int aw = number_attr(tag, n, "width"), ah = number_attr(tag, n, "height");
    int idx = -1;

    /* Tracking pixels aren't worth showing. */
    int skip = !src[0] || (aw && aw <= 2) || (ah && ah <= 2);

    if (!skip && image_count_on_page < MAX_IMAGES)
    {
        idx = image_count_on_page++;
        struct webimg *im = &images[idx];

        if (fields_fresh)
        {
            im->data_at = im->data_len = im->data_kind = 0;
            im->color = 0xFF000000u;
            if (starts_with(src, "data:"))
            {
                /* The picture is in the page itself, after "base64," (or after the comma: text). */
                str_copy(im->url, "data:", IMG_URL);
                int at = -1;
                for (int k = 0; k + 5 < n && at < 0; k++)
                    if (starts_with(tag + k, "data:"))
                        at = k;
                for (int k = at; at >= 0 && k < n && tag[k] != '"' && tag[k] != '\''; k++)
                {
                    if (starts_with(tag + k, "base64,"))
                    {
                        k += 7;
                        int e = k;
                        while (e < n && tag[e] != '"' && tag[e] != '\'' && tag[e] != ' ' && tag[e] != '>')
                            e++;
                        im->data_at = (int)(tag + k - page);
                        im->data_len = e - k;
                        break;
                    }
                    if (tag[k] == ',')
                    {
                        k++;
                        char q = '"';
                        for (int b = at; b > 0; b--)
                            if (tag[b - 1] == '"' || tag[b - 1] == '\'') { q = tag[b - 1]; break; }
                        int e = k;
                        while (e < n && tag[e] != q)
                            e++;
                        im->data_at = (int)(tag + k - page);
                        im->data_len = e - k;
                        im->data_kind = 1;
                        break;
                    }
                }
            }
            else
                resolve_link(src, path, im->url, IMG_URL);
            im->attr_w = (short)aw;
            im->attr_h = (short)ah;
            im->nat_w = im->nat_h = 0;
            im->state = IMG_WAITING;
            im->pic.pixels = 0;

            /* A script changed the page: pictures already here stay. */
            for (int k = 0; dom_relaying && k < saved_image_count; k++)
                if ((saved_images[k].state == IMG_READY || saved_images[k].state == IMG_FAILED) &&
                    str_eq(saved_images[k].url, im->url) && !im->data_len)
                {
                    im->nat_w = saved_images[k].nat_w;
                    im->nat_h = saved_images[k].nat_h;
                    im->state = saved_images[k].state;
                    im->pic = saved_images[k].pic;
                    break;
                }
        }
    }

    int w = 0, h = 0;
    if (idx >= 0 && images[idx].state != IMG_FAILED)
        image_size_shown(&images[idx], &w, &h);

    if (idx >= 0 && w && h && side && !table_depth && !apart && float_count < MAX_FLOATS)
    {
        /* A floating picture. */
        if (cursor_x > line_start)
            new_line();
        if (right_edge - left_edge() - w < 80 && float_count)
        {
            for (int i = 0; i < float_count; i++)
                if (cursor_y < floats[i].bottom)
                    cursor_y = floats[i].bottom;
            expire_floats();
        }
        if (w > right_edge - left_edge())
        {
            h = h * (right_edge - left_edge()) / w;
            w = right_edge - left_edge();
        }
        int x = side == 1 ? left_edge() : right_edge - w;
        struct box *b = add_box(BOX_IMAGE, x, cursor_y + 2, w, h, 0);
        if (b)
        {
            b->text = idx;
            b->link = (short)st->link;
        }
        int amount = w + 14;
        if (right_edge - left_edge() - amount >= 120)
        {
            floats[float_count].side = side;
            floats[float_count].amount = amount;
            floats[float_count].bottom = cursor_y + h + 10;
            float_count++;
            if (side == 1) { block_left += amount; float_l += amount; }
            else { right_edge -= amount; float_r += amount; }
        }
        else
            cursor_y += h + 10;             /* too narrow beside it: underneath */
        cursor_x = line_start = left_edge();
        pending_space = 0;
    }
    else if (idx >= 0 && w && h)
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

/* ---------- elements: styles that last until the element ends ---------- */

#define MAX_FRAMES 96

struct frame
{
    char tag[12];
    char cls[64], id[28];       /* for CSS rules like ".card h2" */
    int flex;                   /* a flex / grid container: its tables[] entry, -1 = no */
    int pad_bottom;
    struct style saved;         /* the style before the element */
    int back_box, back_y;       /* its background box (being stretched), -1 = none */
    int made_block;             /* display: block on something inline */
    int saved_left, saved_right, edges;

    /* Positioning. */
    int position;               /* as in css_props */
    int first_box;              /* its boxes: first_box .. box_count */
    int ox, oy, cw;             /* where it is: a container for absolute children */
    int content_top;            /* below its top padding */
    int height, min_height, overflow, pad_r;
    int fl_push, fr_push;       /* floats beside it when it began */
    int saved_layer, saved_group;
    int pin;                    /* its sticky pins[] entry, 0 = none */
    int out;                    /* laid out apart from the page: 1 absolute / fixed, 2 float */
    int off[4], off_set;        /* top right bottom left, resolved to pixels */
    int width_given, x_start, y_start, avail_right;
    int anc_x, anc_y, anc_w, anc_h, cont;   /* what it's positioned in (cont: frames[] index, -1 = the page) */
    int float_side, hide_all;
    struct { int cx, cy, lh, ls, ps, lfb, lp, bl, re, al; } flow;   /* the page, to go back to */
};

/* Bottom-anchored absolute things: moved once their container's height is known. */
#define MAX_PENDING 24
static struct { int cont, first, last, bottom, top, h; } pending[MAX_PENDING];
static int pending_count;
static short pin_parent[MAX_PINS];

static struct frame frames[MAX_FRAMES];
static int frame_count;

static int flex_open(const struct css_props *cp, const char *after);
static void flex_close(int ti);

/* Is the element being laid out inside one like this (tag / class / id)? */
static int inside_like(const char *a_tag, const char *a_cls, const char *a_id)
{
    for (int i = frame_count - 1; i >= 0; i--)
    {
        struct frame *f = &frames[i];
        if (a_tag[0] && !str_eq(f->tag, a_tag))
            continue;
        if (a_id[0] && !str_eq(f->id, a_id))
            continue;
        if (a_cls[0] && !has_class(f->cls, a_cls))
            continue;
        return 1;
    }
    return 0;
}

static int name_is(const char *name, int nl, const char *word)
{
    int k = str_len(word);
    if (k != nl)
        return 0;
    for (int i = 0; i < k; i++)
        if (lower(name[i]) != word[i])
            return 0;
    return 1;
}

static int is_void(const char *name, int nl)
{
    static const char *const v[] = { "img", "br", "hr", "input", "meta", "link", "wbr", "source", "col",
                                     "area", "base", "embed", "param", "track", "keygen" };
    for (unsigned int i = 0; i < sizeof(v) / sizeof(v[0]); i++)
        if (name_is(name, nl, v[i]))
            return 1;
    return 0;
}

/* Elements whose contents this browser handles itself (or skips). */
static int no_frame(const char *name, int nl)
{
    static const char *const v[] = { "script", "style", "title", "select", "textarea", "option",
                                     "svg", "noscript", "template", "iframe", "head", "!--" };
    if (name[0] == '!' || name[0] == '?')
        return 1;
    for (unsigned int i = 0; i < sizeof(v) / sizeof(v[0]); i++)
        if (name_is(name, nl, v[i]))
            return 1;
    return 0;
}

static int is_block(const char *name, int nl)
{
    static const char *const v[] = { "div", "p", "section", "article", "header", "footer", "nav", "main",
                                     "aside", "ul", "ol", "li", "h1", "h2", "h3", "h4", "h5", "h6", "table",
                                     "tr", "td", "th", "form", "blockquote", "pre", "center", "figure",
                                     "dd", "dt", "dl", "body", "html", "address", "details", "summary",
                                     "fieldset", "caption", "figcaption" };
    for (unsigned int i = 0; i < sizeof(v) / sizeof(v[0]); i++)
        if (name_is(name, nl, v[i]))
            return 1;
    return 0;
}

/* Tags that may be left open: hiding one of those can't skip to its end safely. */
static int may_stay_open(const char *name, int nl)
{
    return name_is(name, nl, "p") || name_is(name, nl, "li") || name_is(name, nl, "td") ||
           name_is(name, nl, "th") || name_is(name, nl, "tr") || name_is(name, nl, "dt") ||
           name_is(name, nl, "dd") || name_is(name, nl, "body") || name_is(name, nl, "html") ||
           name_is(name, nl, "tbody") || name_is(name, nl, "thead");
}

/* Jump past the end of a hidden element (counting ones of the same name inside it). */
static const char *skip_element(const char *name, int nl, const char *p)
{
    int nest = 1;

    for (; *p; p++)
    {
        if (*p != '<')
            continue;
        int closing = p[1] == '/';
        const char *q = p + 1 + closing;
        int same = 1;
        for (int i = 0; i < nl; i++)
            if (lower(q[i]) != lower(name[i]))
                same = 0;
        if (!same || !(q[nl] == '>' || is_space(q[nl]) || q[nl] == '/'))
            continue;
        if (!closing)
            nest++;
        else if (--nest == 0)
        {
            while (*p && *p != '>')
                p++;
            return *p ? p + 1 : p;
        }
    }
    return p;
}

static void shift_boxes(int from, int to, int dx, int dy)
{
    for (int i = from; i < to && i < box_count; i++)
    {
        boxes[i].x = (short)(boxes[i].x + dx);
        boxes[i].y = (short)(boxes[i].y + dy);
    }
}

static void finish_frame(struct frame *f, struct style *s)
{
    int fi = (int)(f - frames);

    if (f->flex >= 0)
        flex_close(f->flex);

    /* height / min-height: at least that tall. overflow: hidden cuts off pictures past it
       (text is never cut: it may wrap differently here than on a bigger screen). */
    if (f->height || f->min_height)
    {
        new_line();
        int target = f->content_top + (f->height > f->min_height ? f->height : f->min_height);
        if (cursor_y < target)
            cursor_y = target;
        else if (f->height && f->overflow == 2 && cursor_y > target)
        {
            int text = 0;
            for (int i = f->first_box; i < box_count; i++)
                if (i != f->back_box && boxes[i].type != BOX_BACK && boxes[i].type != BOX_IMAGE &&
                    boxes[i].type != BOX_RULE && boxes[i].y + boxes[i].h > target)
                    text = 1;
            if (!text)
            {
                for (int i = f->first_box; i < box_count; i++)
                {
                    if (i == f->back_box || boxes[i].y + boxes[i].h <= target)
                        continue;
                    if (boxes[i].y >= target)
                        boxes[i].y = -30000;
                    else if (boxes[i].type == BOX_BACK)
                        boxes[i].h = (short)(target - boxes[i].y);
                    else if (boxes[i].type == BOX_IMAGE && !boxes[i].underline && !boxes[i].pad)
                    {
                        boxes[i].underline = (unsigned char)(boxes[i].h & 255);
                        boxes[i].pad = (unsigned char)(boxes[i].h >> 8);
                        boxes[i].h = (short)(target - boxes[i].y);
                    }
                }
                cursor_y = target;
            }
        }
    }

    /* overflow other than visible: the floats inside stay inside. */
    if (f->overflow >= 2 && float_count && !apart)
    {
        new_line();
        for (int i = 0; i < float_count; i++)
            if (cursor_y < floats[i].bottom)
                cursor_y = floats[i].bottom;
        expire_floats();
    }

    if (f->pad_bottom)
    {
        new_line();
        cursor_y += f->pad_bottom;
    }

    /* Absolute things at its bottom, now that its height is known. */
    for (int i = 0; i < pending_count; i++)
        if (pending[i].cont == fi)
        {
            new_line();
            shift_boxes(pending[i].first, pending[i].last, 0, cursor_y - pending[i].bottom - pending[i].h - pending[i].top);
            pending[i--] = pending[--pending_count];
        }
        else if (pending[i].cont > fi)
            pending[i--] = pending[--pending_count];    /* its container is gone */

    /* Sticky things inside it: they stop at its end. */
    for (int i = 1; i < pin_count; i++)
        if (pins[i].kind == 2 && pins[i].limit < 0 && pin_parent[i] == fi)
        {
            new_line();
            pins[i].limit = (short)cursor_y;
        }

    if (f->back_box >= 0 && f->back_box < box_count)
    {
        new_line();
        int h = cursor_y - f->back_y + (f->pad_bottom ? 0 : 4);
        boxes[f->back_box].h = (short)(h > 0 ? h : 1);
        cursor_y += 6;
    }
    if (f->made_block)
        new_line();
    *s = f->saved;
    if (f->edges)
    {
        new_line();
        block_left = f->saved_left - f->fl_push + float_l;
        right_edge = f->saved_right + f->fr_push - float_r;
        cursor_x = line_start = left_edge();
    }

    if (f->pin)
    {
        new_line();
        pins[f->pin].h = (short)(cursor_y - pins[f->pin].y0);
    }

    /* position: relative - moved, but its place on the page stays. */
    if (f->position == 2 && f->off_set)
    {
        int dx = (f->off_set & 8) ? f->off[3] : (f->off_set & 2) ? -f->off[1] : 0;
        int dy = (f->off_set & 1) ? f->off[0] : (f->off_set & 4) ? -f->off[2] : 0;
        shift_boxes(f->first_box, box_count, dx, dy);
    }

    if (f->out)
    {
        new_line();
        int end_y = cursor_y;

        /* How wide it turned out (it shrinks to what's in it). */
        int ext = f->x_start;
        for (int i = f->first_box; i < box_count; i++)
            if (boxes[i].type != BOX_BACK && boxes[i].y > -30000 && boxes[i].x + boxes[i].w > ext)
                ext = boxes[i].x + boxes[i].w;
        if (f->width_given)
            ext = f->avail_right;
        else
        {
            ext += f->pad_r;
            if (ext > f->avail_right) ext = f->avail_right;
            for (int i = f->first_box; i < box_count; i++)
                if (boxes[i].type == BOX_BACK && boxes[i].x + boxes[i].w >= f->avail_right - 1 && ext > boxes[i].x)
                    boxes[i].w = (short)(ext - boxes[i].x);
        }

        if (f->hide_all)
            box_count = f->first_box;

        if (f->out == 2)
        {
            /* A float: put on its side, the text goes around it. */
            int dx = f->float_side == 2 ? f->avail_right - ext : 0;
            shift_boxes(f->first_box, box_count, dx, 0);
            int amount = ext - f->x_start + 12;
            apart--;
            block_left = f->flow.bl;
            right_edge = f->flow.re;
            if (end_y > f->y_start && float_count < MAX_FLOATS && box_count > f->first_box)
            {
                floats[float_count].side = f->float_side;
                floats[float_count].amount = amount;
                floats[float_count].bottom = end_y + 6;
                float_count++;
                if (f->float_side == 1) { block_left += amount; float_l += amount; }
                else { right_edge -= amount; float_r += amount; }
            }
            cursor_y = f->flow.cy;
            cursor_x = line_start = left_edge();
            line_h = f->flow.lh;
            pending_space = 0;
            line_first_box = box_count;
            line_pad = 0;
            cur_align = f->flow.al;
        }
        else
        {
            int dx = 0, dy = 0;
            if ((f->off_set & 2) && !(f->off_set & 8))
                dx = f->anc_x + f->anc_w - f->off[1] - ext;
            if ((f->off_set & 4) && !(f->off_set & 1))
            {
                if (f->cont < 0)
                    dy = f->anc_y + f->anc_h - f->off[2] - (end_y - f->y_start) - f->y_start;
                else if (f->cont >= 0 && pending_count < MAX_PENDING && box_count > f->first_box)
                {
                    pending[pending_count].cont = f->cont;
                    pending[pending_count].first = f->first_box;
                    pending[pending_count].last = box_count;
                    pending[pending_count].bottom = f->off[2];
                    pending[pending_count].top = f->y_start;
                    pending[pending_count].h = end_y - f->y_start;
                    pending_count++;
                }
            }
            shift_boxes(f->first_box, box_count, dx, dy);
            apart--;
            cursor_x = f->flow.cx; cursor_y = f->flow.cy; line_h = f->flow.lh; line_start = f->flow.ls;
            pending_space = f->flow.ps; line_first_box = f->flow.lfb; line_pad = f->flow.lp;
            block_left = f->flow.bl; right_edge = f->flow.re; cur_align = f->flow.al;
            if (line_first_box > box_count) line_first_box = box_count;
        }
    }
    else
        cur_align = s->align;

    cur_layer = f->saved_layer;
    cur_group = f->saved_group;
}

/* An element ends: back to the style from before it (and before anything left open inside it). */
static void pop_frames(const char *name, int nl, struct style *s)
{
    for (int i = frame_count - 1; i >= 0 && i >= frame_count - 24; i--)
        if (name_is(name, nl, frames[i].tag))
        {
            while (frame_count > i)
                finish_frame(&frames[--frame_count], s);
            return;
        }
}

/* <p> inside <p>, <li> after <li>...: the first one ends there. */
static void auto_close(const char *name, int nl, struct style *s)
{
    if (!frame_count)
        return;

    const char *top = frames[frame_count - 1].tag;

    if ((name_is(name, nl, "p") || name_is(name, nl, "dt") || name_is(name, nl, "dd")) &&
        str_eq(top, name_is(name, nl, "p") ? "p" : top) &&
        (str_eq(top, "p") || str_eq(top, "dt") || str_eq(top, "dd")))
        finish_frame(&frames[--frame_count], s);
    else if (name_is(name, nl, "li"))
    {
        for (int i = frame_count - 1; i >= 0 && i >= frame_count - 4; i--)
        {
            if (str_eq(frames[i].tag, "li"))
            {
                while (frame_count > i)
                    finish_frame(&frames[--frame_count], s);
                return;
            }
            if (str_eq(frames[i].tag, "ul") || str_eq(frames[i].tag, "ol"))
                return;
        }
    }
    else if (name_is(name, nl, "td") || name_is(name, nl, "th") || name_is(name, nl, "tr"))
    {
        int want_row = name_is(name, nl, "tr");
        for (int i = frame_count - 1; i >= 0 && i >= frame_count - 6; i--)
        {
            const char *t = frames[i].tag;
            if (str_eq(t, "table") || str_eq(t, "tbody") || str_eq(t, "thead"))
                return;
            if ((!want_row && (str_eq(t, "td") || str_eq(t, "th"))) || (want_row && str_eq(t, "tr")))
            {
                while (frame_count > i)
                    finish_frame(&frames[--frame_count], s);
                return;
            }
            if (want_row && (str_eq(t, "td") || str_eq(t, "th")))
                continue;
        }
    }
}

/* An element starts: its CSS takes effect until it ends. */
static void push_frame(const char *name, int nl, const struct style *before, const struct css_props *cp,
                       struct style *s, const char *tag, int n, const char *after)
{
    if (frame_count >= MAX_FRAMES)
        return;

    struct frame *f = &frames[frame_count++];
    int k = nl < 11 ? nl : 11;
    for (int i = 0; i < k; i++)
        f->tag[i] = (char)lower(name[i]);
    f->tag[k] = 0;
    f->saved = *before;
    f->back_box = -1;
    f->made_block = 0;
    f->edges = 0;
    f->flex = -1;
    f->pad_bottom = 0;
    if (!attribute(tag, n, "class", f->cls, sizeof(f->cls)))
        f->cls[0] = 0;
    if (!attribute(tag, n, "id", f->id, sizeof(f->id)))
        f->id[0] = 0;
    for (int i = 0; f->id[i]; i++)
        f->id[i] = (char)lower(f->id[i]);

    int block = is_block(name, nl);
    int root = name_is(name, nl, "body") || name_is(name, nl, "html");

    f->position = root ? 0 : cp->position;
    f->out = 0;
    f->pin = 0;
    f->hide_all = 0;
    f->float_side = 0;
    f->height = cp->has_height && block ? cp->height : 0;
    f->min_height = cp->has_minh && block ? cp->min_height : 0;
    f->overflow = root ? 0 : cp->overflow;
    f->pad_r = cp->has_pad && cp->pad[1] > 0 ? cp->pad[1] : 0;
    f->saved_layer = cur_layer;
    f->saved_group = cur_group;
    f->fl_push = float_l;
    f->fr_push = float_r;
    f->width_given = 0;

    /* clear: below the floats. */
    if (block && cp->clear >= 1 && cp->clear <= 3 && float_count && !apart && !table_depth)
    {
        new_line();
        for (int i = 0; i < float_count; i++)
            if ((cp->clear == 3 || cp->clear == floats[i].side) && cursor_y < floats[i].bottom)
                cursor_y = floats[i].bottom;
        expire_floats();
        cursor_x = line_start = left_edge();
    }

    /* Drawn above the page: positioned things, in z-index order. */
    if (f->position >= 2)
    {
        int layer = cur_layer > 1 ? cur_layer : 1;
        if (cp->has_z)
            layer = cp->z < 0 ? -1 : cp->z > 12 ? 13 : 1 + cp->z;
        if (layer < cur_layer && cur_layer > 0 && !(cp->has_z && cp->z < 0))
            layer = cur_layer;
        cur_layer = layer;
        layers_used |= 1 << (layer + 1);
    }

    /* Taken out of the page: absolute / fixed, and floats (not in tables or flex rows). */
    int is_float = !root && !apart && !table_depth && cp->float_side >= 1 && cp->float_side <= 2 &&
                   f->position != 3 && f->position != 4;
    if (f->position == 3 || f->position == 4 || is_float)
    {
        f->out = is_float ? 2 : 1;
        f->float_side = is_float ? cp->float_side : 0;
        if (cursor_x > line_start && is_float)
            new_line();
        int static_x = cursor_x > line_start ? cursor_x : left_edge();
        f->flow.cx = cursor_x; f->flow.cy = cursor_y; f->flow.lh = line_h; f->flow.ls = line_start;
        f->flow.ps = pending_space; f->flow.lfb = line_first_box; f->flow.lp = line_pad;
        f->flow.bl = block_left; f->flow.re = right_edge; f->flow.al = cur_align;

        /* What it's positioned in. */
        f->cont = -1;
        f->anc_x = side_w();
        f->anc_y = BAR_H;
        f->anc_w = WIDTH - side_w() - 10;
        f->anc_h = HEIGHT - BAR_H;
        if (f->position == 3)
            for (int i = frame_count - 2; i >= 0; i--)
                if (frames[i].position >= 2)
                {
                    f->cont = i;
                    f->anc_x = frames[i].ox;
                    f->anc_y = frames[i].oy;
                    f->anc_w = frames[i].cw;
                    f->anc_h = frames[i].height ? frames[i].height : -1;
                    break;
                }
        if (is_float)
        {
            f->anc_x = left_edge();
            f->anc_w = right_edge - left_edge();
        }

        /* The offsets, in pixels. */
        f->off_set = is_float ? 0 : cp->off_set;
        for (int q = 0; q < 4; q++)
        {
            int v = cp->off[q];
            if (cp->off_pct & (1 << q))
                v = (q & 1) ? f->anc_w * v / 100 : f->anc_h > 0 ? f->anc_h * v / 100 : 0;
            f->off[q] = v;
        }

        /* How wide. */
        int room = f->anc_w, w = 0;
        if (cp->has_width)
        {
            w = cp->width_pct ? room * cp->width / 100 : cp->width;
            if (cp->has_max)
            {
                int m = cp->max_pct ? room * cp->max_width / 100 : cp->max_width;
                if (w > m) w = m;
            }
            f->width_given = 1;
        }
        else if ((f->off_set & 10) == 10)
        {
            w = room - f->off[1] - f->off[3];
            f->width_given = 1;
        }
        if (f->width_given && cp->has_width && cp->width <= 2 && !cp->width_pct)
            f->hide_all = 1;                /* "screen reader only" text */
        if (cp->clipped || (cp->has_height && cp->height <= 2 && cp->overflow == 2))
            f->hide_all = 1;

        if (is_float)
        {
            int avail = right_edge - left_edge();
            if (f->width_given && w > avail - 40 && float_count)
            {
                /* No room beside the floats already here: below them. */
                for (int i = 0; i < float_count; i++)
                    if (cursor_y < floats[i].bottom)
                        cursor_y = floats[i].bottom;
                expire_floats();
                f->flow.cy = cursor_y;
                f->flow.bl = block_left;
                f->flow.re = right_edge;
                avail = right_edge - left_edge();
            }
            if (!f->width_given || w > avail)
                w = f->width_given ? avail : avail;
            f->x_start = cp->float_side == 1 ? left_edge() : right_edge - w;
            f->y_start = cursor_y;
        }
        else
        {
            if (!f->width_given)
            {
                int from = (f->off_set & 8) ? f->anc_x + f->off[3] : static_x;
                w = f->anc_x + room - from - ((f->off_set & 2) ? f->off[1] : 0);
                if (w > 640) w = 640;
            }
            if (f->off_set & 8)
                f->x_start = f->anc_x + f->off[3];
            else if (f->off_set & 2)
                f->x_start = f->anc_x + room - f->off[1] - w;
            else
                f->x_start = static_x;
            if (f->off_set & 1)
                f->y_start = f->anc_y + f->off[0];
            else if ((f->off_set & 4) && f->cont < 0)
                f->y_start = f->anc_y;          /* moved to the bottom at the end */
            else
                f->y_start = f->position == 4 ? BAR_H : cursor_y;
            if (f->off[3] <= -999 || f->off[1] <= -999 || f->off[0] <= -999)
                f->hide_all = 1;                /* parked off the page */
        }
        if (w < 40) w = 40;

        apart++;
        block_left = f->x_start - list_depth * 26;
        right_edge = f->x_start + w;
        f->avail_right = right_edge;
        cursor_y = f->y_start;
        cursor_x = line_start = left_edge();
        line_h = font_height(FONT_UI) + 4;
        pending_space = 0;
        line_first_box = box_count;
        line_pad = 0;

        /* Fixed: pinned to the screen. */
        if (f->position == 4 && pin_count < MAX_PINS && !cur_group)
        {
            pins[pin_count].kind = 1;
            cur_group = pin_count++;
        }
    }

    /* Sticky: scrolls until it reaches the top, then stays while its container is on the screen. */
    if (f->position == 5 && (cp->off_set & 1) && !apart && !cur_group && pin_count < MAX_PINS)
    {
        if (block)
            new_line();
        f->pin = pin_count++;
        pins[f->pin].kind = 2;
        pins[f->pin].y0 = (short)cursor_y;
        pins[f->pin].top = (short)cp->off[0];
        pins[f->pin].limit = -1;
        pin_parent[f->pin] = (short)(frame_count - 2);
        cur_group = f->pin;
    }
    if (f->position == 2)
    {
        f->off_set = cp->off_set;
        for (int q = 0; q < 4; q++)
            f->off[q] = (cp->off_pct & (1 << q)) ? 0 : cp->off[q];
    }

    f->first_box = box_count;
    f->ox = block ? left_edge() : cursor_x;
    f->oy = cursor_y;
    f->cw = right_edge - left_edge();

    if ((cp->display == 2 || cp->display == 4 || cp->display == 5) && !block)
    {
        new_line();
        f->made_block = 1;
        block = 1;
    }
    int cell = name_is(name, nl, "td") || name_is(name, nl, "th") || name_is(name, nl, "tr") ||
               name_is(name, nl, "table") || name_is(name, nl, "body") || name_is(name, nl, "html");

    /* width / max-width, and margin: auto (centred). */
    if (block && !cell && !f->out && (cp->has_width || cp->has_max))
    {
        new_line();
        int room = right_edge - left_edge();
        int w = room;
        if (cp->has_width)
            w = cp->width_pct ? room * cp->width / 100 : cp->width;
        if (cp->has_max)
        {
            int m = cp->max_pct ? room * cp->max_width / 100 : cp->max_width;
            if (w > m)
                w = m;
        }
        if (w >= 40 && w < room - 1)
        {
            f->edges = 1;
            f->saved_left = block_left;
            f->saved_right = right_edge;
            int x = left_edge() + (cp->margin_auto ? (room - w) / 2 : 0);
            block_left = x - list_depth * 26;
            right_edge = x + w;
            cursor_x = line_start = left_edge();
        }
    }
    if (block)
    {
        f->ox = left_edge();
        f->oy = cursor_y;
        f->cw = right_edge - left_edge();
    }

    if (cp->bold) s->bold = cp->bold == 1;
    if (cp->italic) s->italic = cp->italic == 1;
    if (cp->underline) s->underline = cp->underline == 1;
    if (cp->align) s->align = cp->align == 1 ? 0 : cp->align;
    if (cp->big) s->big = cp->big == 3 ? 0 : cp->big;
    if (cp->has_lh) s->lh = cp->lh;
    if (cp->family) s->mono = cp->family == 2;
    if (cp->weight) s->weight = cp->weight;
    if (cp->font_px) s->px = cp->font_px;
    if (cp->family_name) { s->family = cp->family_name; s->family_len = cp->family_len; }
    if (cp->has_color)
    {
        s->color = cp->color;
        s->has_color = 1;
        if (s->link >= 0)
            s->link_colored = 1;
    }

    if (cp->has_bg && cp->bg != s->bg)
    {
        if (name_is(name, nl, "body") || name_is(name, nl, "html"))
        {
            page_bg = cp->bg;
            s->bg = cp->bg;
        }
        else if (block)
        {
            /* A box behind the element, stretched to its end later. */
            int boxed = f->edges || cp->has_pad;
            int x = boxed ? left_edge() : left_edge() - 6, w = right_edge - left_edge() + (boxed ? 0 : 12);
            int y = cp->has_pad ? cursor_y : cursor_y - 4;
            struct box *b = add_box(BOX_BACK, x, y, w, 0, cp->bg);
            if (b)
            {
                f->back_box = box_count - 1;
                f->back_y = y;
                s->bg = cp->bg;
                if (cp->has_radius)
                    b->pad = (unsigned char)(cp->radius + 1);
                if (cp->has_border == 1)
                {
                    b->underline = 3;           /* with a border */
                    b->text = (int)cp->border;
                }
            }
        }
    }
    else if (block && cp->has_border == 1 && !cell)
    {
        /* Only a border: an outline, stretched to the end later. */
        new_line();
        int y = cp->has_pad ? cursor_y : cursor_y - 4;
        struct box *b = add_box(BOX_BACK, left_edge() - (f->edges || cp->has_pad ? 0 : 6), y,
                                right_edge - left_edge() + (f->edges || cp->has_pad ? 0 : 12), 0, cp->border);
        if (b)
        {
            f->back_box = box_count - 1;
            f->back_y = y;
            b->underline = 2;
            b->text = (int)s->bg;
            if (cp->has_radius)
                b->pad = (unsigned char)(cp->radius + 1);
        }
    }

    /* padding: the content moves in. */
    if (block && !cell && cp->has_pad)
    {
        new_line();
        if (!f->edges)
        {
            f->edges = 1;
            f->saved_left = block_left;
            f->saved_right = right_edge;
        }
        int t = cp->pad[0] > 0 ? cp->pad[0] : 0, r = cp->pad[1] > 0 ? cp->pad[1] : 0;
        int b = cp->pad[2] > 0 ? cp->pad[2] : 0, l = cp->pad[3] > 0 ? cp->pad[3] : 0;
        if (right_edge - left_edge() - l - r < 60)
            l = r = 0;
        cursor_y += t;
        block_left += l;
        right_edge -= r;
        f->pad_bottom = b;
        cursor_x = line_start = left_edge();
    }

    f->content_top = cursor_y;

    /* display: flex (a row) or grid: the children side by side. */
    if ((cp->display == 4 && cp->column != 1) || cp->display == 5)
        f->flex = flex_open(cp, after);

    /* Quotes: indented. */
    if (name_is(name, nl, "blockquote"))
    {
        f->edges = 1;
        f->saved_left = block_left;
        f->saved_right = right_edge;
        new_line();
        block_left += 30;
        cursor_x = line_start = left_edge();
    }

    cur_align = s->align;
}


/* ---------- tables: cells side by side ---------- */

#define MAX_TABLES 12
#define MAX_COLS   16

struct table_ctx
{
    int flex, gap;              /* a flex / grid container (CSS), its gap */
    int left, right, cols;
    int col_x[MAX_COLS + 1];
    int row_y, row_max, col, in_row, in_cell;
    int saved_left, saved_right, saved_depth;
};

static struct table_ctx tables[MAX_TABLES];

/* "40%" / "120" / "120px" -> width in pixels (of `room`), 0 = not given. */
static int width_value(const char *v, int room)
{
    int n = 0, k = 0;
    while (v[k] == ' ')
        k++;
    for (; v[k] >= '0' && v[k] <= '9' && n < 100000; k++)
        n = n * 10 + v[k] - '0';
    if (v[k] == '%')
        return n > 100 ? room : room * n / 100;
    return n;
}

/* Look at the table's first row: how many columns, and how wide. */
static void plan_columns(struct table_ctx *t, const char *p)
{
    int widths[MAX_COLS], spans = 0, nest = 0, room = t->right - t->left;

    for (int i = 0; i < MAX_COLS; i++)
        widths[i] = 0;

    for (; *p; p++)
    {
        if (*p != '<')
            continue;
        if (starts_with(p, "<table"))
            nest++;
        else if (starts_with(p, "</table"))
        {
            if (nest-- == 0)
                break;
        }
        else if (nest == 0 && (starts_with(p, "</tr") || (spans && starts_with(p, "<tr"))))
            break;
        else if (nest == 0 && (starts_with(p, "<td") || starts_with(p, "<th")) &&
                 (p[3] == ' ' || p[3] == '>'))
        {
            const char *tag = p + 1;
            int n = 0;
            while (tag[n] && tag[n] != '>')
                n++;
            char v[16];
            int span = attribute(tag, n, "colspan", v, sizeof(v)) ? width_value(v, 0) : 1;
            if (span < 1) span = 1;
            if (span > MAX_COLS) span = MAX_COLS;
            int w = attribute(tag, n, "width", v, sizeof(v)) ? width_value(v, room) : 0;
            for (int k = 0; k < span && spans < MAX_COLS; k++)
                widths[spans++] = w / span;
        }
    }

    t->cols = spans ? spans : 1;

    /* Columns with a width keep it (if it fits); the rest share what's left. */
    int fixed = 0, flexible = 0;
    for (int i = 0; i < t->cols; i++)
        if (widths[i] > 0) fixed += widths[i]; else flexible++;
    if (fixed > room * 9 / 10)
    {
        for (int i = 0; i < t->cols; i++)
            widths[i] = widths[i] * (room * 9 / 10) / (fixed ? fixed : 1);
        fixed = room * 9 / 10;
    }
    int share = flexible ? (room - fixed) / flexible : 0;

    int x = t->left;
    for (int i = 0; i < t->cols; i++)
    {
        t->col_x[i] = x;
        x += widths[i] > 0 ? widths[i] : share;
    }
    t->col_x[t->cols] = flexible ? t->right : x;
}

static void finish_cell(struct table_ctx *t)
{
    if (!t->in_cell)
        return;
    new_line();
    if (cursor_y > t->row_max)
        t->row_max = cursor_y;
    t->in_cell = 0;
}

static void finish_row(struct table_ctx *t)
{
    finish_cell(t);
    if (t->in_row)
    {
        cursor_y = t->row_max + (t->flex ? t->gap : 2);
        t->in_row = 0;
    }
    block_left = t->left;
    right_edge = t->right;
    cursor_x = line_start = left_edge();
}

static void table_open(const char *tag, int n, const char *p)
{
    new_line();
    if (table_depth >= MAX_TABLES)
        return;

    struct table_ctx *t = &tables[table_depth++];
    char v[16];

    t->flex = 0;
    t->gap = 0;
    t->saved_left = block_left;
    t->saved_right = right_edge;
    t->saved_depth = list_depth;
    t->left = left_edge();
    t->right = right_edge;

    if (attribute(tag, n, "width", v, sizeof(v)))
    {
        int w = width_value(v, t->right - t->left);
        if (w > 60 && w < t->right - t->left)
        {
            if (attribute(tag, n, "align", v, sizeof(v)) && starts_with(v, "center"))
                t->left += (t->right - t->left - w) / 2;
            t->right = t->left + w;
        }
    }

    list_depth = 0;
    block_left = t->left;
    right_edge = t->right;
    t->in_row = t->in_cell = 0;
    t->row_y = t->row_max = cursor_y;
    t->col = 0;
    plan_columns(t, p);
}

static void table_row(void)
{
    struct table_ctx *t = &tables[table_depth - 1];
    finish_row(t);
    t->in_row = 1;
    t->row_y = t->row_max = cursor_y;
    t->col = 0;
}

static void table_cell(const char *tag, int n)
{
    struct table_ctx *t = &tables[table_depth - 1];

    if (!t->in_row)
        table_row();
    finish_cell(t);

    char v[16];
    int span = attribute(tag, n, "colspan", v, sizeof(v)) ? width_value(v, 0) : 1;
    if (span < 1) span = 1;

    int c0 = t->col, c1 = c0 + span;
    if (c0 >= t->cols)
        c0 = t->cols - 1;
    if (c1 > t->cols)
        c1 = t->cols;
    if (c1 <= c0)
        c1 = c0 + 1;

    block_left = t->col_x[c0] + 4;
    right_edge = t->col_x[c1] - 6;
    if (right_edge < block_left + 24)
        right_edge = block_left + 24;

    cursor_y = t->row_y;
    cursor_x = line_start = left_edge();
    line_h = font_height(FONT_UI) + 4;
    pending_space = 0;
    line_first_box = box_count;
    line_pad = 0;
    t->in_cell = 1;
    t->col = c1;
}

static void table_close(void)
{
    if (!table_depth)
        return;

    struct table_ctx *t = &tables[--table_depth];
    finish_row(t);
    block_left = t->saved_left;
    right_edge = t->saved_right;
    list_depth = t->saved_depth;
    cursor_x = line_start = left_edge();
    new_line();
    cursor_y += 6;
}


/* ---------- flex and grid (CSS): laid out like a table's columns ---------- */

struct flex_child
{
    int w;                      /* its own width (pixels), 0 = none given */
    int content;                /* how wide its words are */
    int grow;                   /* flex: 1 - takes what's left */
};

/* The container's children, from the HTML after its tag. */
static int flex_children(const char *q, int room, struct flex_child *out, int max)
{
    int depth = 0, count = 0, text_run = 0;
    char words[160];
    int wl = 0, cur = -1, pad = 0;

    #define CHILD_DONE() do { if (cur >= 0) { words[wl] = 0; \
        int cw = text_width(words, FONT_UI) + pad + 4; out[cur].content = cw > room ? room : cw; } \
        cur = -1; wl = 0; } while (0)

    while (*q && count < max)
    {
        if (*q != '<')
        {
            if (depth == 0 && !is_space(*q) && !text_run)
            {
                CHILD_DONE();
                out[count].w = 0;
                out[count].grow = 0;
                out[count].content = 0;
                cur = count++;
                pad = 0;
                text_run = 1;
            }
            if (cur >= 0 && wl < 150 && !(is_space(*q) && (wl == 0 || words[wl - 1] == ' ')))
            {
                if (*q == '&')
                {
                    while (*q && *q != ';' && *q != '<') q++;   /* an entity: one letter's room */
                    words[wl++] = 'x';
                    if (*q == ';') q++;
                    continue;
                }
                words[wl++] = is_space(*q) ? ' ' : *q;
            }
            q++;
            continue;
        }
        if (starts_with(q, "<!--"))
        {
            while (*q && !starts_with(q, "-->"))
                q++;
            continue;
        }
        text_run = 0;
        const char *tg = q + 1;
        int tn = 0;
        while (tg[tn] && tg[tn] != '>')
            tn++;
        int cl = tg[0] == '/';
        const char *nm = cl ? tg + 1 : tg;
        int nml = 0;
        while (nm + nml < tg + tn && !is_space(nm[nml]) && nm[nml] != '/' && nm[nml] != '>')
            nml++;
        q = tg + tn + (tg[tn] ? 1 : 0);
        if (!nml || nm[0] == '!')
            continue;

        if (cl)
        {
            if (depth == 0)
                break;
            depth--;
            if (depth == 0)
                CHILD_DONE();
            continue;
        }
        if (depth == 0)
        {
            CHILD_DONE();
            struct css_props cp = { 0 };
            element_props(nm, nml, tg, tn, &cp);
            if (cp.display != 1 && !name_is(nm, nml, "script") && !name_is(nm, nml, "style") &&
                !name_is(nm, nml, "template") && !(name_is(nm, nml, "input") && contains(tg, "hidden")) &&
                !name_is(nm, nml, "br"))
            {
                int w = 0;
                if (cp.has_basis) w = cp.basis_pct ? room * cp.basis / 100 : cp.basis;
                else if (cp.has_width) w = cp.width_pct ? room * cp.width / 100 : cp.width;
                else if (name_is(nm, nml, "img")) w = number_attr(tg, tn, "width");
                if (cp.has_max)
                {
                    int m = cp.max_pct ? room * cp.max_width / 100 : cp.max_width;
                    if (w > m) w = m;
                }
                out[count].w = w > room ? room : w;
                out[count].grow = cp.grow == 1;
                out[count].content = name_is(nm, nml, "img") ? (w ? w : 120) :
                                     name_is(nm, nml, "input") || name_is(nm, nml, "select") ? 180 :
                                     name_is(nm, nml, "button") ? 60 : 0;
                pad = cp.has_pad ? (cp.pad[1] > 0 ? cp.pad[1] : 0) + (cp.pad[3] > 0 ? cp.pad[3] : 0) : 0;
                cur = is_void(nm, nml) ? -1 : count;
                wl = 0;
                count++;
            }
        }
        else if (cur >= 0 && wl > 0 && wl < 150 && is_block(nm, nml))
            words[wl++] = ' ';
        /* Elements whose insides are text: skip to their end. */
        if (name_is(nm, nml, "script") || name_is(nm, nml, "style") || name_is(nm, nml, "textarea") ||
            name_is(nm, nml, "title"))
        {
            for (; *q; q++)
            {
                if (q[0] != '<' || q[1] != '/')
                    continue;
                int k = 0;
                while (k < nml && q[2 + k] && lower(q[2 + k]) == lower(nm[k]))
                    k++;
                if (k == nml)
                    break;
            }
            continue;
        }
        if (!is_void(nm, nml) && tg[tn - 1] != '/')
            depth++;
    }
    CHILD_DONE();
    #undef CHILD_DONE
    return count;
}

static void plan_flex(struct table_ctx *t, const struct css_props *cp, const char *after)
{
    struct flex_child kids[64];
    int room = t->right - t->left, gap = t->gap;
    int n = flex_children(after, room, kids, 64);
    int widths[MAX_COLS];
    int cols;

    if (cp->display == 5)
    {
        /* grid-template-columns */
        if (cp->grid_n > 0)
        {
            cols = cp->grid_n > MAX_COLS ? MAX_COLS : cp->grid_n;
            for (int i = 0; i < cols; i++)
                widths[i] = cp->track[i] > 0 ? cp->track[i] : 0;
        }
        else if (cp->grid_min > 0)
        {
            cols = (room + gap) / (cp->grid_min + gap);
            if (cols > n && n > 0) cols = n;
            for (int i = 0; i < MAX_COLS; i++)
                widths[i] = 0;
        }
        else
        {
            cols = 1;
            widths[0] = 0;
        }
    }
    else
    {
        cols = n > 0 ? n : 1;
        if (cols > MAX_COLS) cols = MAX_COLS;

        /* Each item's width: its own, or its words' (flex: 1 items share what's left). */
        int want[MAX_COLS + 1];
        int fit = 0, used = 0;
        for (int i = 0; i < n && fit < MAX_COLS; i++)
        {
            int w = kids[i].w ? kids[i].w : kids[i].content ? kids[i].content : 160;
            if (fit && used + gap + w > room && (cp->wrap == 1 || room / (fit + 1) < 50))
                break;
            want[fit] = w;
            used += (fit ? gap : 0) + w;
            fit++;
        }
        if (fit && fit < cols)
            cols = fit;

        /* Fits on the row as they are: keep their widths (growing ones share the rest). */
        int all_fit = used <= room && cols == fit;
        for (int i = 0; i < cols; i++)
        {
            if (i >= n) widths[i] = 0;
            else if (kids[i].grow) widths[i] = 0;
            else if (kids[i].w) widths[i] = kids[i].w;
            else widths[i] = all_fit && cp->wrap != 1 ? want[i] : 0;
        }
    }
    if (cols < 1)
        cols = 1;
    if (cols > MAX_COLS)
        cols = MAX_COLS;

    /* Fixed widths keep theirs (if they fit); the rest share what's left. */
    int room_left = room - gap * (cols - 1);
    int fixed = 0, flexible = 0;
    for (int i = 0; i < cols; i++)
        if (widths[i] > 0) fixed += widths[i]; else flexible++;
    if (fixed > room_left)
    {
        for (int i = 0; i < cols; i++)
            widths[i] = widths[i] * room_left / (fixed ? fixed : 1);
        fixed = room_left;
    }
    int share = flexible ? (room_left - fixed) / flexible : 0;

    int x = t->left, extra_gap = 0;
    if (!flexible && fixed < room_left)
    {
        int spare = room_left - fixed;
        if (cp->justify == 2) x += spare / 2;
        else if (cp->justify == 4) x += spare;
        else if (cp->justify == 3 && cols > 1) extra_gap = spare / (cols - 1);
    }
    for (int i = 0; i < cols; i++)
    {
        t->col_x[i] = x;
        x += (widths[i] > 0 ? widths[i] : share) + gap + extra_gap;
    }
    t->col_x[cols] = x;
    t->gap = gap + extra_gap;
    t->cols = cols;
}

static int flex_open(const struct css_props *cp, const char *after)
{
    new_line();
    if (table_depth >= MAX_TABLES)
        return -1;

    struct table_ctx *t = &tables[table_depth++];
    t->flex = 1;
    t->gap = cp->has_gap ? cp->gap : (cp->display == 5 ? 0 : 0);
    t->saved_left = block_left;
    t->saved_right = right_edge;
    t->saved_depth = list_depth;
    t->left = left_edge();
    t->right = right_edge;
    list_depth = 0;
    block_left = t->left;
    right_edge = t->right;
    t->in_row = t->in_cell = 0;
    t->row_y = t->row_max = cursor_y;
    t->col = 0;
    plan_flex(t, cp, after);
    return table_depth - 1;
}

/* A child of a flex / grid container starts: the next column (or row). */
static void flex_item(int ti)
{
    struct table_ctx *t = &tables[ti];

    if (ti != table_depth - 1)
        return;                     /* a <table> inside was left open */
    if (!t->in_row || t->col >= t->cols)
    {
        finish_row(t);
        t->in_row = 1;
        t->row_y = t->row_max = cursor_y;
        t->col = 0;
    }
    finish_cell(t);

    int c = t->col;
    block_left = t->col_x[c];
    right_edge = t->col_x[c + 1] - t->gap;
    if (right_edge < block_left + 24)
        right_edge = block_left + 24;
    cursor_y = t->row_y;
    cursor_x = line_start = left_edge();
    line_h = font_height(FONT_UI) + 4;
    pending_space = 0;
    line_first_box = box_count;
    line_pad = 0;
    t->in_cell = 1;
    t->col = c + 1;
}

static void flex_close(int ti)
{
    while (table_depth > ti && table_depth > 0)
    {
        struct table_ctx *t = &tables[--table_depth];
        int had_row = t->in_row;
        finish_row(t);
        if (had_row && t->flex)
            cursor_y -= t->gap;
        block_left = t->saved_left;
        right_edge = t->saved_right;
        list_depth = t->saved_depth;
        cursor_x = line_start = left_edge();
        new_line();
    }
}

/* An <svg> picture in the page: shown like an <img>, drawn from the page's own text. */
static const char *inline_svg(const char *name, int nl, const char *tag, int n, const char *after, struct style *st)
{
    const char *q = after;
    int depth = 1;
    if (tag[n - 1] == '/')
        return after;
    while (*q)
    {
        if (q[0] == '<' && q[1] == '/' && starts_with(q + 2, "svg"))
        {
            if (--depth == 0)
                break;
        }
        else if (q[0] == '<' && starts_with(q + 1, "svg") && (q[4] == ' ' || q[4] == '>' || q[4] == '\n'))
            depth++;
        q++;
    }
    const char *end = q;
    while (*end && *end != '>')
        end++;
    if (*end)
        end++;
    if (st->hidden || image_count_on_page >= MAX_IMAGES)
        return end;

    struct css_props cp = { 0 };
    element_props(name, nl, tag, n, &cp);
    if (cp.display == 1)
        return end;

    /* How big: width= / height=, CSS, or a small icon in the shape of its viewBox. */
    char buf[64];
    int w = 0, h = 0, pct;
    if (attribute(tag, n, "width", buf, sizeof(buf)))
    {
        int l = css_length(buf, str_len(buf), &pct);
        if (l > 0 && !pct) w = l;
    }
    if (attribute(tag, n, "height", buf, sizeof(buf)))
    {
        int l = css_length(buf, str_len(buf), &pct);
        if (l > 0 && !pct) h = l;
    }
    if (cp.has_width && !cp.width_pct && cp.width > 0) w = cp.width;
    if (cp.has_height && cp.height > 0) h = cp.height;
    int vbw = 0, vbh = 0;
    if (attribute(tag, n, "viewBox", buf, sizeof(buf)) || attribute(tag, n, "viewbox", buf, sizeof(buf)))
    {
        int vals[4], k = 0, len, cnt = 0;
        while (cnt < 4 && css_word(buf, str_len(buf), &k, &len))
        {
            vals[cnt++] = css_length(buf + k, len, &pct);
            k += len;
        }
        if (cnt == 4) { vbw = vals[2]; vbh = vals[3]; }
    }
    if (!w && !h)
    {
        if (vbw <= 0 || vbh <= 0)
            return end;
        h = 20;
        w = h * vbw / vbh;
    }
    else if (!w)
        w = vbw > 0 && vbh > 0 ? h * vbw / vbh : h;
    else if (!h)
        h = vbw > 0 && vbh > 0 ? w * vbh / vbw : w;
    int room = right_edge - left_edge();
    if (w > room && room > 40)
    {
        h = h * room / w;
        w = room;
    }
    if (w <= 2 || h <= 2 || h > 3000)
        return end;

    int idx = image_count_on_page++;
    struct webimg *im = &images[idx];
    if (fields_fresh)
    {
        str_copy(im->url, "inline:svg", IMG_URL);
        im->data_at = (int)(tag - 1 - page);
        im->data_len = (int)(end - (tag - 1));
        im->data_kind = 2;
        im->color = 0xFF000000u | (color_for(st) & 0xFFFFFF);
        im->attr_w = (short)w;
        im->attr_h = (short)h;
        im->nat_w = im->nat_h = 0;
        im->state = IMG_WAITING;
        im->pic.pixels = 0;
    }
    place_inline(w, h);
    struct box *b = add_box(BOX_IMAGE, cursor_x, cursor_y + (font_height(FONT_UI) - h) / 2, w, h, 0);
    if (b)
    {
        b->text = idx;
        b->link = (short)st->link;
    }
    cursor_x += w;
    pending_space = 1;
    return end;
}

static int top_flex(void)
{
    return frame_count > 0 ? frames[frame_count - 1].flex : -1;
}

static void layout(void)
{
    struct style s = { FONT_UI, 0, 0, 0, 0, 0, -1, 0, 0, 0, 0, 0, 0, 0, 0 };
    const char *p = page;

    collect_css();
    page_bg = theme.window;
    s.bg = page_bg;
    frame_count = 0;
    table_depth = 0;
    block_left = side_w() + MARGIN;
    cur_align = 0;

    box_count = 0;
    pool_used = 0;
    link_count = 0;
    list_depth = 0;
    title[0] = 0;
    right_edge = WIDTH - MARGIN;
    cursor_y = BAR_H + 24;
    cursor_x = line_start = left_edge();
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
    node_depth = 0;
    void_node = -1;
    cur_layer = cur_group = apart = 0;
    layers_used = 2;                /* layer 0: the page */
    pin_count = 1;
    float_count = float_l = float_r = 0;
    pending_count = 0;

    while (*p)
    {
        void_node = -1;
        if (*p != '<')
        {
            const char *start = p;
            while (*p && *p != '<')
                p++;
            if (top_flex() >= 0 && !tables[top_flex()].in_cell)
            {
                int blank = 1;
                for (const char *q = start; q < p; q++)
                    if (!is_space(*q))
                        blank = 0;
                if (!blank)
                    flex_item(top_flex());
            }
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
                       name[str_len(t)] == '/' || name[str_len(t)] == '\n' || name + str_len(t) == tag + n))

        /* The element's name, and what its CSS says. */
        int nl = 0;
        while (name + nl < tag + n && !is_space(name[nl]) && name[nl] != '/' && name[nl] != '>')
            nl++;
        int framed = nl > 0 && !is_void(name, nl) && !no_frame(name, nl) && tag[n - 1] != '/';
        struct css_props cp = { 0 };

        /* Pages with scripts: which element this is (data-mx="N"). */
        if (dom_active() && nl > 0)
        {
            int h = 0;
            for (int k = 0; k < nl; k++)
                h = h * 31 + lower(name[k]);
            if (!closing)
            {
                int id = mx_number(tag, n);
                if (is_void(name, nl) || tag[n - 1] == '/')
                    void_node = id;
                else if (node_depth < 256)
                {
                    node_stack[node_depth] = id;
                    node_name[node_depth++] = h;
                    if (IS("textarea") || IS("select") || IS("button") || IS("option"))
                        void_node = id;
                }
            }
            else
            {
                int k = node_depth;
                while (k > 0 && node_name[k - 1] != h)
                    k--;
                if (k > 0)
                    node_depth = k - 1;
            }
        }

        if (framed && !closing)
        {
            auto_close(name, nl, &s);
            element_props(name, nl, tag, n, &cp);

            /* display: none - not shown at all. */
            if (cp.display == 1 && !may_stay_open(name, nl))
            {
                p = skip_element(name, nl, p);
                continue;
            }
        }
        struct style before = s;
        if (framed && !closing && cp.display == 1)
            s.hidden = 1;                   /* until it ends */

        /* A child of a flex / grid container: its own column. */
        if (!closing && nl > 0 && top_flex() >= 0 && !no_frame(name, nl) && !(IS("br") || IS("wbr")) &&
            cp.position != 3 && cp.position != 4 &&
            !(IS("input") && contains(tag, "hidden")))
            flex_item(top_flex());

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
                    add_box(BOX_RULE, left_edge(), cursor_y - 4, right_edge - left_edge(), 1, theme.divider);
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
            add_box(BOX_RULE, left_edge(), cursor_y, right_edge - left_edge(), 1, theme.divider);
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
                struct box *b = add_box(BOX_BACK, left_edge(), cursor_y - 6,
                                        right_edge - left_edge(), 0,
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
                list_plain[list_depth] = cp.list_none == 1;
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

                if ((list_plain[list_depth] && cp.list_none != 2) || cp.list_none == 1 ||
                    cp.float_side == 1 || cp.float_side == 2 || cp.display == 3 || cp.display == 4)
                    ;                           /* no marker */
                else if (list_ordered[list_depth])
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
        else if (IS("svg") && !closing)
            p = inline_svg(name, nl, tag, n, p, &s);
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
        else if (IS("video") && !closing)
        {
            /* A video: a box to click, which downloads it and plays it in Videos. */
            char src[IMG_URL], best[IMG_URL] = "";
            if (attribute(tag, n, "src", src, sizeof(src)) && src[0])
                str_copy(best, src, sizeof(best));

            /* <source> tags inside: an MPEG-1 one if there is one (that's what plays). */
            const char *end = p;
            while (*end && !starts_with(end, "</video"))
                end++;
            for (const char *q = p; q < end; q++)
                if (starts_with(q, "<source"))
                {
                    const char *st = q + 1;
                    int sn = 0;
                    while (st + sn < end && st[sn] != '>')
                        sn++;
                    if (attribute(st, sn, "src", src, sizeof(src)) && src[0] &&
                        (!best[0] || contains(src, ".mpg") || contains(src, ".mpeg")))
                        str_copy(best, src, sizeof(best));
                }
            p = *end ? end : p;

            if (best[0] && link_count < MAX_LINKS && !s.hidden)
            {
                char full[IMG_URL + 16];
                str_copy(full, "matrix:play:", sizeof(full));
                resolve_link(best, path, full + 12, (int)sizeof(full) - 12);
                links[link_count] = pool_add(full, str_len(full));

                int vw = right_edge - left_edge();
                if (vw > 560) vw = 560;
                int vh = vw * 9 / 16;
                new_line();
                struct box *b = add_box(BOX_VIDEO, left_edge(), cursor_y + 4, vw, vh, 0);
                if (b)
                {
                    b->link = (short)link_count;
                    /* Its name, shown on it. */
                    const char *nm = best;
                    for (const char *q = best; *q && *q != '?'; q++)
                        if (*q == '/')
                            nm = q + 1;
                    char label[64];
                    int k = 0;
                    while (nm[k] && nm[k] != '?' && k < 63) { label[k] = nm[k]; k++; }
                    label[k] = 0;
                    b->text = pool_add(label, k);
                }
                link_count++;
                cursor_y += vh + 12;
                cursor_x = line_start = left_edge();
            }
        }
        else if (IS("img"))
        {
            /* float: left / right (or the old align="left"): the text goes around it. */
            struct css_props icp = { 0 };
            char al[12];
            element_props(name, nl, tag, n, &icp);
            int side = icp.float_side == 1 || icp.float_side == 2 ? icp.float_side : 0;
            if (!side && attribute(tag, n, "align", al, sizeof(al)))
                side = starts_with(al, "left") ? 1 : starts_with(al, "right") ? 2 : 0;
            image_tag(tag, n, &s, side);
        }
        else if (IS("table"))
        {
            if (!closing)
                table_open(tag, n, p);
            else
                table_close();
        }
        else if (IS("tr"))
        {
            if (table_depth)
            {
                if (!closing)
                    table_row();
                else
                    finish_row(&tables[table_depth - 1]);
            }
            else
                new_line();
        }
        else if (IS("td") || IS("th"))
        {
            if (table_depth)
            {
                if (!closing)
                {
                    table_cell(tag, n);
                    if (IS("th"))
                        s.bold = 1;
                }
                else
                    finish_cell(&tables[table_depth - 1]);
            }
            else
                pending_space = cursor_x > line_start;
        }
        else if (IS("link"))
        {
            /* A style sheet: fetched after the page, then the page is laid out again. */
            char rel[32], href[IMG_URL], media[32];
            if (fields_fresh && !dom_relaying && sheet_count < MAX_SHEETS && attribute(tag, n, "rel", rel, sizeof(rel)) &&
                contains(rel, "stylesheet") && attribute(tag, n, "href", href, sizeof(href)) && href[0] &&
                !(attribute(tag, n, "media", media, sizeof(media)) && contains(media, "print")))
                resolve_link(href, path, sheet_urls[sheet_count++], IMG_URL);
        }
        else if (IS("div") || IS("section") || IS("header") || IS("footer") || IS("center") ||
                 IS("article") || IS("nav") || IS("main") || IS("caption") ||
                 IS("blockquote") || IS("dd") || IS("figure") || IS("aside") || IS("dl") ||
                 IS("address") || IS("details") || IS("summary") || IS("figcaption"))
            new_line();

        if (IS("center") && !closing)
            cp.align = 2;

        /* The element's own style, until it ends. */
        if (framed && !closing)
            push_frame(name, nl, &before, &cp, &s, tag, n, p);
        else if (framed && closing)
            pop_frames(name, nl, &s);
    }

    while (frame_count)
        finish_frame(&frames[--frame_count], &s);
    while (table_depth)
        table_close();

    new_line();
    for (int i = 0; i < float_count; i++)
        if (cursor_y < floats[i].bottom)
            cursor_y = floats[i].bottom;
    float_count = float_l = float_r = 0;
    for (int i = 1; i < pin_count; i++)
        if (pins[i].kind == 2 && pins[i].limit < 0)
            pins[i].limit = (short)cursor_y;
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
    css_len = 0;
    css_text[0] = 0;
    sheet_count = sheet_next = 0;
    sheet_fetch_id = -1;
    scroll = 0;
    fields_fresh = 1;
    focus = -1;
    img_forget();
    relayout_needed = 0;
    page_generation++;
    scripts_waiting = 0;
    script_fetch_id = -1;
    js_request_id = -1;
    layout();

    if (keep)
        remember(where);
    bookmarked = is_bookmarked(where);

    /* A page with scripts: they run once their files are here (next_picture). */
    tabs[tab_current].had_js = 0;
    if (!starts_with(where, "matrix:") && dom_start(page, where))
    {
        scripts_waiting = 1;
        tabs[tab_current].had_js = 1;
    }
    update_timer();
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

static int internal_page(const char *where);
static int is_bookmarked(const char *url);
static void record_history(const char *url, const char *name);
static void bridge_go(const char *where);
static void bridge_send(void);
static int sent_w = 0, sent_h = 0;

static void load_post(const char *where, int keep, const char *post)
{
    char target[URL_MAX];

    str_copy(target, where, sizeof(target));

    /* With the bridge, websites (and the start page) are shown by Chrome. */
    if (bridge_ok == 1 && !post && (str_eq(target, HOME) || is_web(target)))
    {
        loading = 0;
        img_forget();
        bridge_go(str_eq(target, HOME) ? "home" : target);
        return;
    }
    if (cur_bridge)
    {
        cur_bridge = 0;                     /* a page of ours, in this tab */
        tabs[tab_current].bridge = 0;
    }

    /* Pages made here: bookmarks, history, downloads. */
    if (starts_with(target, "matrix:"))
    {
        loading = 0;
        img_forget();
        dom_stop();
        mem_release(page_memory);
        download = 0;
        page_secure = -1;
        page_mixed = lock_open = 0;
        if (!internal_page(target))
            error_page("Page not found", "MatrixOS doesn't have that page.", 0);
        shown(target, keep);
        return;
    }

    tidy(target);
    loading = 0;
    img_forget();                   /* a new page: pictures still on the way are dropped */

    if (is_web(target))
    {
        loading_id = post ? net_post(target, post) : net_fetch(target);
        loading = 1;
        loading_remember = keep;
        str_copy(loading_url, target, sizeof(loading_url));
        js_request_id = script_fetch_id = -1;   /* the new page's fetch replaced them */
        update_timer();
        return;
    }

    for (int i = 0; target[i]; i++)         /* a page on the disk: no ?query */
        if (target[i] == '?')
            target[i] = 0;

    /* A song, a note...: open it in its own app, and stay on this page. */
    if (!pic_name(target) && !contains(target, ".htm") && file_info(target) >= 0 &&
        open_file(target) == 0)
    {
        system_sound("app_open");
        return;
    }

    dom_stop();
    mem_release(page_memory);
    download = 0;
    page_secure = -1;
    page_mixed = lock_open = 0;
    faces_forget_page();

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

    if (form < 0)
        return;                     /* a button outside any form: only scripts use it */

    /* The page's scripts get to see it first (and can stop it). */
    if (dom_active() && forms[form].node >= 0)
    {
        int gen = page_generation;
        int stopped = dom_submit(forms[form].node);
        dom_sync();
        next_picture();
        if (stopped || gen != page_generation)
            return;
    }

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
    dom_stop();
    update_timer();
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

    /* The system stopped before sending anything: the certificate didn't check out. */
    if (fetch_info.state == FETCH_FAILED && starts_with(fetch_info.error, "CERT:"))
    {
        char host[96];
        site_of(fetch_info.url[0] ? fetch_info.url : loading_url, host, sizeof(host));
        str_copy(warned_url, fetch_info.url[0] ? fetch_info.url : loading_url, sizeof(warned_url));
        str_copy(page, "<title>Not secure</title><h1>This might not be the real site</h1><p>MatrixOS couldn't confirm that this is really <b>", MAX_PAGE);
        add_escaped(page, host + (starts_with(host, "https://") ? 8 : 0), MAX_PAGE);
        str_append(page, "</b>: ", MAX_PAGE);
        add_escaped(page, fetch_info.error + 5, MAX_PAGE);
        str_append(page, ".</p><p>Someone could be pretending to be this site, or it could just be set up wrong. "
                         "Nothing was sent to it (no passwords, no cookies). "
                         "If you open it anyway, don't type passwords or card numbers into it.</p>"
                         "<p><a href=\"file:/System/Web/home.html\">Go back to the start page</a></p>"
                         "<p><a href=\"matrix:continue\">Open it anyway</a></p>", MAX_PAGE);
        shown(warned_url, loading_remember);
        page_secure = -2;               /* the warning itself */
        next_picture();
        return;
    }

    if (fetch_info.state == FETCH_FAILED)
    {
        play_after_download = 0;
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
    if (fetch_info.state == FETCH_DONE && fetch_info.status < 400)
        record_history(path, title);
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
        str_append(page, "<b>Downloaded</b> to /Downloads/", MAX_PAGE);
        add_escaped(page, download_name, MAX_PAGE);
        str_append(page, "</p><p><a href=\"file:/Downloads/", MAX_PAGE);
        add_escaped(page, download_name, MAX_PAGE);
        str_append(page, is_pic ? "\">Open it in Photos</a>" : "\">Open it</a>", MAX_PAGE);
        str_append(page, " &nbsp;&middot;&nbsp; <a href=\"matrix:downloads\">All downloads</a>", MAX_PAGE);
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

/* Save the file shown to /Downloads ("song.mp3", or "song 2.mp3" if that's taken). 1 = saved. */
static int save_download(void)
{
    char where[128], base[64], ext[24] = "";
    int dot = -1;

    folder_create("/Downloads");
    for (int i = 0; download_name[i]; i++)
        if (download_name[i] == '.')
            dot = i;
    str_copy(base, download_name, dot > 0 && dot < 63 ? dot + 1 : (int)sizeof(base));
    if (dot > 0)
        str_copy(ext, download_name + dot, sizeof(ext));

    for (int k = 1; k < 100; k++)
    {
        char num[8];
        str_copy(where, "/Downloads/", sizeof(where));
        str_append(where, base, sizeof(where));
        if (k > 1)
        {
            str_number(num, k);
            str_append(where, " ", sizeof(where));
            str_append(where, num, sizeof(where));
        }
        str_append(where, ext, sizeof(where));
        if (file_info(where) < 0)
            break;
    }

    if (file_write(where, download, download_length) != 0)
        return 0;
    str_copy(download_name, where + 11, sizeof(download_name));
    return 1;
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

    /* A file from the internet that isn't a picture: downloaded straight away. */
    if (is_web(url) && pic_kind(download, (u32)download_length) == PIC_UNKNOWN)
    {
        int ok = save_download();
        system_sound(ok ? "notification" : "error");
        build_file_page(ok ? 1 : -1);

        if (ok && play_after_download)
        {
            char where[96];
            str_copy(where, "/Downloads/", sizeof(where));
            str_append(where, download_name, sizeof(where));
            open_file(where);
        }
    }
    else
        build_file_page(is_web(url) ? 0 : 2);
    play_after_download = 0;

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
    svg_current_color = im->color ? im->color : 0xFF000000u;

    im->nat_w = nw;
    im->nat_h = nh;
    image_size_shown(im, &w, &h);
    if (pic_kind(data, (u32)length) != PIC_SVG)
    {
        if (w > nw) w = nw;         /* never bigger than it really is (SVG: drawn at any size) */
        if (h > nh) h = nh;
    }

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

/* ---------- scripts (the document and JavaScript are in webdom.c) ---------- */


static void update_timer(void)
{
    set_timer(dom_wants_timer() ? 2 : loading ? 5 : 0);
}

int web_file_read(const char *file, void *buf, int size) { return file_read(file, buf, size); }

int web_file_write(const char *file, const void *data, int size)
{
    folder_create("/System/Web/Storage");
    return file_write(file, data, size);
}

static int field_of_node(int node)
{
    if (node < 0)
        return -1;
    for (int i = 0; i < field_count; i++)
        if (fields[i].node == node)
            return i;
    return -1;
}

int web_field_value(int node, char *out, int max)
{
    int i = field_of_node(node);
    if (i < 0)
        return -1;
    str_copy(out, field_value(&fields[i]), max);
    return 0;
}

int web_field_set_value(int node, const char *value)
{
    int i = field_of_node(node);
    if (i < 0)
        return 0;
    struct field *f = &fields[i];
    if (f->type == FIELD_SELECT)
    {
        for (int k = 0; k < f->options; k++)
            if (str_eq(pool + option_value[f->first_option + k], value))
                f->chosen = k;
    }
    else
        str_copy(f->value, value, VALUE_MAX);
    return 1;
}

int web_field_checked(int node)
{
    int i = field_of_node(node);
    if (i < 0 || (fields[i].type != FIELD_CHECK && fields[i].type != FIELD_RADIO))
        return -1;
    return fields[i].checked;
}

void web_field_set_checked(int node, int on)
{
    int i = field_of_node(node);
    if (i < 0)
        return;
    struct field *f = &fields[i];
    if (on && f->type == FIELD_RADIO && f->name >= 0)
        for (int j = 0; j < field_count; j++)
            if (fields[j].type == FIELD_RADIO && fields[j].form == f->form && fields[j].name >= 0 &&
                str_eq(pool + fields[j].name, pool + f->name))
                fields[j].checked = 0;
    f->checked = (unsigned char)(on != 0);
}

int web_focus_node(int node)
{
    int i = field_of_node(node);
    if (i >= 0 && (fields[i].type == FIELD_TEXT || fields[i].type == FIELD_PASSWORD || fields[i].type == FIELD_TEXTAREA))
    {
        focus = i;
        editing = 0;
        return 1;
    }
    return 0;
}

void web_scroll_to(int node)
{
    for (int i = 0; i < box_count; i++)
        if (boxes[i].node == node)
        {
            scroll = boxes[i].y - BAR_H - 20;
            if (scroll > content_h - HEIGHT) scroll = content_h - HEIGHT;
            if (scroll < 0) scroll = 0;
            return;
        }
}

/* A script changed the page: write it out again and lay it out. */
static void dom_relayout(void)
{
    for (int i = 0; i < field_count; i++)
        if (fields[i].node >= 0)
            dom_field_sync(fields[i].node, field_value(&fields[i]), fields[i].checked);
    int focus_node = focus >= 0 && focus < field_count ? fields[focus].node : -1;

    for (int i = 0; i < image_count_on_page; i++)
        saved_images[i] = images[i];
    saved_image_count = image_count_on_page;

    dom_serialize(page, MAX_PAGE);
    dom_relaying = 1;
    fields_fresh = 1;
    relayout();
    dom_relaying = 0;
    focus = field_of_node(focus_node);

    const char *t = dom_title();
    if (t)
        str_copy(title, t, sizeof(title));
}

static void replace_fragment(char *url, const char *hash)
{
    for (int i = 0; url[i]; i++)
        if (url[i] == '#')
        {
            url[i] = 0;
            break;
        }
    if (hash[1])
        str_append(url, hash, URL_MAX);
}

/* What the page's scripts asked for, once they've finished running. */
static void dom_sync(void)
{
    if (!dom_active())
        return;

    const char *nav = dom_take_navigation();
    if (nav)
    {
        static char where[URL_MAX + 1600];
        str_copy(where, nav, sizeof(where));

        if (starts_with(where, "#push ") || starts_with(where, "#replace "))
        {
            const char *url = where + (where[1] == 'p' ? 6 : 9);
            if (where[1] == 'p')
                remember(url);
            else if (history_pos >= 0)
                str_copy(history[history_pos], url, URL_MAX);
            str_copy(path, url, sizeof(path));
        }
        else if (str_eq(where, "#back"))
            go_back(-1);
        else if (str_eq(where, "#forward"))
            go_back(1);
        else if (where[0] == '#')
            replace_fragment(path, where);
        else if (starts_with(where, "POST "))
        {
            char *body = where + 5;
            while (*body && *body != '\n')
                body++;
            if (*body)
                *body++ = 0;
            load_post(where + 5, 1, body);
            return;
        }
        else
        {
            load(where, 1);
            return;
        }
    }

    if (dom_dirty())
        dom_relayout();
    update_timer();
}

/* The page's own internet requests (fetch, XMLHttpRequest), one at a time. */
static void start_js_request(void)
{
    if (js_request_id >= 0 || loading || img_loading >= 0 || sheet_fetch_id >= 0 || script_fetch_id >= 0 || scripts_waiting)
        return;

    for (;;)
    {
        int id;
        const char *method, *body;
        const char *url = dom_next_request(&id, &method, &body);
        if (!url)
            return;

        char where[URL_MAX];
        resolve_link(url, path, where, sizeof(where));
        if (is_web(where))
        {
            js_request_id = str_eq(method, "POST") ? net_post(where, body ? body : "") : net_fetch(where);
            js_request_num = id;
            if (js_request_id >= 0)
                return;
            dom_request_done(id, 0, where, "", 0, 0);
        }
        else
        {
            int n = file_read(where, script_buf, SCRIPT_MAX);
            dom_request_done(id, n >= 0 ? 200 : 404, where, contains(where, ".json") ? "application/json" : "text/plain",
                             script_buf, n);
        }
        dom_sync();
    }
}

static void js_request_arrived(void)
{
    struct app_fetch_info info;
    int n = 0;

    net_result(js_request_id, &info, 0, 0);
    if (info.state == FETCH_LOADING)
        return;
    if (info.state == FETCH_DONE)
        n = net_result(js_request_id, &info, script_buf, SCRIPT_MAX);
    js_request_id = -1;
    dom_request_done(js_request_num, info.state == FETCH_DONE ? info.status : 0, info.url, info.type,
                     script_buf, n > 0 ? n : 0);
    dom_sync();
    next_picture();
}

static void script_arrived(void)
{
    struct app_fetch_info info;
    int n = -1;

    net_result(script_fetch_id, &info, 0, 0);
    if (info.state == FETCH_LOADING)
        return;
    if (info.state == FETCH_DONE && info.status < 400)
        n = net_result(script_fetch_id, &info, script_buf, SCRIPT_MAX);
    script_fetch_id = -1;
    dom_script_arrived(script_buf, n);
    next_picture();
}

/* The page's scripts: fetch them (one at a time), then run them all. 1 = still busy. */
static int scripts_step(void)
{
    if (!scripts_waiting)
        return 0;
    if (script_fetch_id >= 0)
        return 1;

    const char *u;
    while ((u = dom_next_script_url()))
    {
        char where[URL_MAX];
        resolve_link(u, path, where, sizeof(where));
        if (is_web(where))
        {
            script_fetch_id = net_fetch(where);
            if (starts_with(path, "https://") && starts_with(where, "http://"))
                page_mixed = 1;
            if (script_fetch_id >= 0)
                return 1;
            dom_script_arrived(0, -1);
        }
        else
        {
            int n = file_read(where, script_buf, SCRIPT_MAX);
            dom_script_arrived(script_buf, n);
        }
    }

    scripts_waiting = 0;
    int gen = page_generation;
    dom_run_scripts();
    if (!dom_active() || gen != page_generation)
        return 1;
    dom_relayout();                 /* now every element has its number */
    dom_sync();
    return gen != page_generation;
}

static void next_picture(void)
{
    if (loading || sheet_fetch_id >= 0 || js_request_id >= 0)
        return;
    if (img_loading >= 0)
        goto pictures;              /* more pictures alongside the ones on the way */

    /* Scripts first: they can change everything. */
    if (scripts_step())
        return;
    if (dom_active() && dom_next_request(&(int){0}, &(const char *){0}, &(const char *){0}))
    {
        start_js_request();
        if (js_request_id >= 0)
            return;
    }

    /* Style sheets first: they change how everything looks. */
    while (sheet_next < sheet_count)
    {
        const char *url = sheet_urls[sheet_next];
        if (is_web(url))
        {
            sheet_fetch_id = net_fetch(url);
            if (starts_with(path, "https://") && starts_with(url, "http://"))
                page_mixed = 1;
            return;
        }
        int n = file_read(url, css_text + css_len, CSS_MAX - css_len);
        if (n > 0)
        {
            css_len += n;
            css_text[css_len] = 0;
            relayout_needed++;
        }
        sheet_next++;
    }

    /* Fonts the page asked for (@font-face) that it uses: before pictures, then the text is drawn again. */
    if (face_fetch_id < 0)
        for (int i = 1; i < face_count; i++)
            if (faces[i].state == 0 && !faces[i].builtin && is_web(faces[i].url) && faces[i].wanted)
            {
                faces[i].state = 1;
                face_fetching = i;
                face_fetch_id = net_fetch(faces[i].url);
                return;
            }

pictures:
    for (int i = 0; i < image_count_on_page; i++)
    {
        struct webimg *im = &images[i];

        if (im->state != IMG_WAITING)
            continue;

        if (is_web(im->url))
        {
            int line = img_free_line();
            if (line < 0)
                return;             /* all lines busy: the next one starts when one arrives */
            img_fetch_ids[line] = net_fetch(im->url);
            if (starts_with(path, "https://") && starts_with(im->url, "http://"))
                page_mixed = 1;
            img_indexes[line] = i;
            img_loading = i;
            im->state = IMG_LOADING;
            continue;
        }

        /* A picture on the disk, or inside the page (data:). */
        u32 mark = mem_mark();
        int ok = 0;

        if (im->data_kind == 2 && im->data_len > 0 && im->data_at + im->data_len <= MAX_PAGE)
            ok = store_picture(im, mark, (unsigned char *)page + im->data_at, im->data_len, 0);
        else if (im->data_kind == 1 && starts_with(im->url, "data:"))
        {
            /* Text with %-escapes. */
            unsigned char *buf = im->data_len > 0 ? mem_alloc((u32)im->data_len + 1) : 0;
            if (buf)
            {
                int k = 0;
                for (int i = 0; i < im->data_len; i++)
                {
                    char c = page[im->data_at + i];
                    int h1, h2;
                    if (c == '%' && i + 2 < im->data_len && (h1 = hexval(page[im->data_at + i + 1])) >= 0 &&
                        (h2 = hexval(page[im->data_at + i + 2])) >= 0)
                    {
                        buf[k++] = (unsigned char)(h1 * 16 + h2);
                        i += 2;
                    }
                    else if (c == '&' && starts_with(page + im->data_at + i, "&quot;"))
                    {
                        buf[k++] = '"';
                        i += 5;
                    }
                    else
                        buf[k++] = (unsigned char)c;
                }
                ok = store_picture(im, mark, buf, k, 0);
            }
        }
        else if (starts_with(im->url, "data:"))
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

    if (img_loading >= 0)
        return;                     /* still some on the way */

    /* All done. */
    if (relayout_needed)
        relayout();
    start_js_request();
}

/* A font arrived from the internet. */
static void face_arrived(void)
{
    struct app_fetch_info info;
    net_result(face_fetch_id, &info, 0, 0);
    if (info.state == FETCH_LOADING)
        return;
    struct face *f = face_fetching > 0 && face_fetching < face_count ? &faces[face_fetching] : 0;
    if (f && info.state == FETCH_DONE && info.status < 400)
    {
        int size = info.length > 0 && info.length < (4 << 20) ? (int)info.length : 1 << 20;
        unsigned char *buf = malloc((unsigned long)size);
        int n = buf ? net_result(face_fetch_id, &info, (char *)buf, size) : 0;
        face_ready(f, buf, n);
        if (f->state == 2)
            relayout();
    }
    else if (f)
        f->state = 3;
    face_fetch_id = -1;
    next_picture();
}

/* A style sheet arrived from the internet. */
static void sheet_arrived(void)
{
    struct app_fetch_info info;

    net_result(sheet_fetch_id, &info, 0, 0);
    if (info.state == FETCH_LOADING)
        return;

    if (info.state == FETCH_DONE && info.status < 400 && css_len < CSS_MAX - 2)
    {
        int n = net_result(sheet_fetch_id, &info, css_text + css_len, CSS_MAX - 1 - css_len);
        if (n > 0)
        {
            css_len += n;
            css_text[css_len++] = '\n';
            css_text[css_len] = 0;
            relayout();
        }
    }

    sheet_fetch_id = -1;
    sheet_next++;
    next_picture();
}

/* A picture arrived from the internet. */
static void picture_arrived(int line)
{
    struct app_fetch_info info;
    int id = img_fetch_ids[line];
    struct webimg *im = &images[img_indexes[line]];

    net_result(id, &info, 0, 0);
    if (info.state == FETCH_LOADING)
        return;

    int ok = 0;
    u32 mark = mem_mark();

    if (info.state == FETCH_DONE && info.status < 400 && info.length > 0)
    {
        unsigned char *buf = mem_alloc((u32)info.length);
        if (buf)
        {
            int n = net_result(id, &info, (char *)buf, info.length);
            ok = n > 0 && store_picture(im, mark, buf, n, 0);
        }
    }
    else
        net_result(id, &info, (char *)&ok, 0);      /* lets the line go */

    if (!ok)
        mem_release(mark);
    im->state = ok ? IMG_READY : IMG_FAILED;
    img_fetch_ids[line] = img_indexes[line] = -1;
    img_recount();
    picture_done(im);

    /* Show progress every few pictures (laying out a long page takes a moment). */
    if (relayout_needed >= 3)
        relayout();
    next_picture();
}


/* ---------- bookmarks and history ---------- */

static char list_buf[16384];

/* Is url in the bookmarks file? */
static int is_bookmarked(const char *url)
{
    int n = file_read(BOOKMARKS, list_buf, sizeof(list_buf) - 1);
    if (n <= 0)
        return 0;
    list_buf[n] = 0;

    int k = str_len(url);
    for (char *line = list_buf; *line; )
    {
        int same = 1;
        for (int i = 0; i < k; i++)
            if (line[i] != url[i])
            {
                same = 0;
                break;
            }
        if (same && (line[k] == '|' || line[k] == '\n' || !line[k]))
            return 1;
        while (*line && *line != '\n')
            line++;
        if (*line)
            line++;
    }
    return 0;
}

/* Take url out of a "url|title" list (n = how many lines to keep at most). */
static int remove_line(char *buf, const char *url, int keep_lines)
{
    char *out = buf, *line = buf;
    int k = str_len(url), lines = 0, removed = 0;

    while (*line)
    {
        char *end = line;
        while (*end && *end != '\n')
            end++;
        int same = end - line >= k;
        for (int i = 0; same && i < k; i++)
            if (line[i] != url[i])
                same = 0;
        if (same && (line[k] == '|' || line + k == end))
            removed = 1;
        else if (lines < keep_lines)
        {
            while (line < end)
                *out++ = *line++;
            *out++ = '\n';
            lines++;
        }
        line = *end ? end + 1 : end;
    }
    *out = 0;
    return removed;
}

static void line_for(char *out, int max, const char *url, const char *name)
{
    str_copy(out, url, max);
    str_append(out, "|", max);
    for (int i = 0; name[i]; i++)
        if (name[i] == '|' || name[i] == '\n')
            ((char *)name)[i] = ' ';
    str_append(out, name[0] ? name : url, max);
    str_append(out, "\n", max);
}

static void toggle_bookmark(void)
{
    if (starts_with(path, "matrix:"))
        return;

    int n = file_read(BOOKMARKS, list_buf, sizeof(list_buf) - 1);
    list_buf[n > 0 ? n : 0] = 0;

    if (remove_line(list_buf, path, 500))
        bookmarked = 0;
    else
    {
        char line[URL_MAX + 100];
        line_for(line, sizeof(line), path, title);
        str_append(list_buf, line, sizeof(list_buf));
        bookmarked = 1;
        system_sound("button_click");
    }
    file_write(BOOKMARKS, list_buf, str_len(list_buf));
}

/* Every page you open goes at the top of the history (the last 150). */
static void record_history(const char *url, const char *name)
{
    if (starts_with(url, "matrix:"))
        return;

    static char hist[24000];
    int n = file_read(HISTORY, hist + 0, sizeof(hist) - 1);
    hist[n > 0 ? n : 0] = 0;
    remove_line(hist, url, 149);

    char line[URL_MAX + 100];
    line_for(line, sizeof(line), url, name);

    /* New line first. */
    int add = str_len(line), have = str_len(hist);
    if (add + have >= (int)sizeof(hist) - 1)
        have = (int)sizeof(hist) - 2 - add;
    for (int i = have; i >= 0; i--)
        hist[i + add] = hist[i];
    for (int i = 0; i < add; i++)
        hist[i] = line[i];
    file_write(HISTORY, hist, str_len(hist));
}

/* matrix:bookmarks, matrix:history, matrix:downloads: pages made here. */
static void list_page(const char *heading, const char *file, const char *empty, int can_clear)
{
    str_copy(page, "<title>", MAX_PAGE);
    str_append(page, heading, MAX_PAGE);
    str_append(page, "</title><h1>", MAX_PAGE);
    str_append(page, heading, MAX_PAGE);
    str_append(page, "</h1>", MAX_PAGE);

    int n = file_read(file, list_buf, sizeof(list_buf) - 1);
    list_buf[n > 0 ? n : 0] = 0;

    if (n <= 0)
    {
        str_append(page, "<p>", MAX_PAGE);
        str_append(page, empty, MAX_PAGE);
        str_append(page, "</p>", MAX_PAGE);
        return;
    }

    str_append(page, "<ul>", MAX_PAGE);
    for (char *line = list_buf; *line; )
    {
        char *end = line, *bar = 0;
        while (*end && *end != '\n')
        {
            if (*end == '|' && !bar)
                bar = end;
            end++;
        }
        char saved = *end;
        *end = 0;
        if (bar)
            *bar = 0;

        str_append(page, "<li><a href=\"", MAX_PAGE);
        if (line[0] == '/')
            str_append(page, "file:", MAX_PAGE);
        add_escaped(page, line, MAX_PAGE);
        str_append(page, "\">", MAX_PAGE);
        add_escaped(page, bar ? bar + 1 : line, MAX_PAGE);
        str_append(page, "</a> <font color=\"#8A98B8\">", MAX_PAGE);
        add_escaped(page, line, MAX_PAGE);
        str_append(page, "</font></li>", MAX_PAGE);

        *end = saved;
        line = saved ? end + 1 : end;
    }
    str_append(page, "</ul>", MAX_PAGE);

    if (can_clear)
        str_append(page, "<p><a href=\"matrix:clear-history\">Clear the history</a></p>", MAX_PAGE);
}

static void downloads_page(void)
{
    char name[64];

    str_copy(page, "<title>Downloads</title><h1>Downloads</h1>"
                   "<p>Files you download are saved in /Downloads. Click one to open it.</p><ul>", MAX_PAGE);
    int any = 0;
    for (int i = 0; ; i++)
    {
        int kind = file_list("/Downloads", i, name);
        if (!kind)
            break;
        if (kind != 1)
            continue;

        char full[96], num[16];
        str_copy(full, "/Downloads/", sizeof(full));
        str_append(full, name, sizeof(full));
        str_append(page, "<li><a href=\"file:", MAX_PAGE);
        add_escaped(page, full, MAX_PAGE);
        str_append(page, "\">", MAX_PAGE);
        add_escaped(page, name, MAX_PAGE);
        str_append(page, "</a> <font color=\"#8A98B8\">", MAX_PAGE);
        str_number(num, (file_info(full) + 1023) / 1024);
        str_append(page, num, MAX_PAGE);
        str_append(page, " KB</font></li>", MAX_PAGE);
        any = 1;
    }
    str_append(page, "</ul>", MAX_PAGE);
    if (!any)
        str_append(page, "<p>Nothing downloaded yet.</p>", MAX_PAGE);
}

/* An internal page: 1 if `where` was one. */
static int internal_page(const char *where)
{
    if (str_eq(where, "matrix:bookmarks"))
        list_page("Bookmarks", BOOKMARKS, "No bookmarks yet. Click the star in the address bar to keep a page here.", 0);
    else if (str_eq(where, "matrix:history"))
        list_page("History", HISTORY, "Nothing yet: pages you open show up here.", 1);
    else if (str_eq(where, "matrix:downloads"))
        downloads_page();
    else if (str_eq(where, "matrix:clear-history"))
    {
        file_write(HISTORY, "", 0);
        list_page("History", HISTORY, "The history is clear.", 0);
    }
    else
        return 0;
    return 1;
}

/* DuckDuckGo's result links go through a redirect: use the real address inside. */
static int unwrap_redirect(char *url, int max)
{
    if (!contains(url, "duckduckgo.com/l/") || !contains(url, "uddg="))
        return 0;

    char *v = url;
    while (*v && !starts_with(v, "uddg="))
        v++;
    v += 5;

    char out[URL_MAX];
    int o = 0;
    for (; *v && *v != '&' && o < (int)sizeof(out) - 1; v++)
    {
        if (*v == '%' && hexval(v[1]) >= 0 && hexval(v[2]) >= 0)
        {
            out[o++] = (char)(hexval(v[1]) * 16 + hexval(v[2]));
            v += 2;
        }
        else
            out[o++] = *v == '+' ? ' ' : *v;
    }
    out[o] = 0;
    if (!is_web(out))
        return 0;
    str_copy(url, out, max);
    return 1;
}


/* ---------- tabs ---------- */

/* Keep what the shown tab is doing, before showing another. */
static void save_tab(void)
{
    struct tab *t = &tabs[tab_current];

    str_copy(t->path, loading ? loading_url : path, URL_MAX);
    str_copy(t->title, title, sizeof(t->title));
    for (int i = 0; i < history_len; i++)
        str_copy(t->history[i], history[i], URL_MAX);
    t->history_len = history_len;
    t->history_pos = history_pos;
    t->scroll = scroll;
    t->uid = cur_uid;
    t->bridge = cur_bridge;
    t->html_ok = !cur_bridge && !loading && t->html;
    if (t->html_ok)
        str_copy(t->html, page, MAX_PAGE + 1);
}

static void show_tab(int i)
{
    struct tab *t = &tabs[i];

    tab_current = i;
    loading = 0;
    img_forget();
    editing = 0;
    focus = -1;

    for (int k = 0; k < t->history_len; k++)
        str_copy(history[k], t->history[k], URL_MAX);
    history_len = t->history_len;
    history_pos = t->history_pos;

    cur_uid = t->uid;
    cur_bridge = t->bridge;
    if (cur_bridge)
    {
        /* Chrome still has the page: ask for a new picture of it. */
        str_copy(path, t->path, sizeof(path));
        str_copy(title, t->title, sizeof(title));
        frame_ok = 0;
        sent_w = 0;                         /* that tab may not know the size */
        bookmarked = path[0] ? is_bookmarked(path) : 0;
        bridge_send();
        return;
    }

    if (t->html_ok && !t->had_js)
    {
        mem_release(page_memory);
        download = 0;
        page_secure = -1;
        page_mixed = lock_open = 0;
        str_copy(page, t->html, MAX_PAGE + 1);
        shown(t->path, 0);
        scroll = t->scroll;
        relayout();
        next_picture();
    }
    else
        load(t->path[0] ? t->path : HOME, 0);

    bookmarked = is_bookmarked(path);
}

static void new_tab(const char *where)
{
    if (tab_count >= MAX_TABS)
    {
        system_sound("error");
        return;
    }
    save_tab();
    struct tab *t = &tabs[tab_count];
    t->path[0] = 0;
    t->title[0] = 0;
    t->history_len = 0;
    t->history_pos = -1;
    t->scroll = 0;
    t->html_ok = 0;
    t->uid = next_uid++;
    t->bridge = 0;
    cur_uid = t->uid;
    cur_bridge = 0;
    frame_ok = 0;
    sent_w = 0;
    tab_current = tab_count++;
    history_len = 0;
    history_pos = -1;
    loading = 0;
    load(where, 1);
}

static void close_tab(int i)
{
    if (tab_count == 1)
    {
        /* The last tab: back to a fresh start page. */
        history_len = 0;
        history_pos = -1;
        load(HOME, 1);
        return;
    }

    if (i == tab_current)
        loading = 0;
    else
        save_tab();

    if (tabs[i].bridge || (i == tab_current && cur_bridge))
    {
        if (close_count < MAX_TABS)
            close_uids[close_count++] = i == tab_current ? cur_uid : tabs[i].uid;
    }
    if (i == tab_current)
        cur_bridge = 0;

    /* The html buffers move with their tabs (they're kept in place, swapped round). */
    char *keep = tabs[i].html;
    for (int k = i; k < tab_count - 1; k++)
        tabs[k] = tabs[k + 1];
    tabs[tab_count - 1].html = keep;
    tab_count--;

    if (i == tab_current)
        show_tab(i < tab_count ? i : tab_count - 1);
    else if (i < tab_current)
        tab_current--;
}

static int tab_width(void)
{
    int w = (WIDTH - TABS_X - 60) / (tab_count ? tab_count : 1);
    return w > 240 ? 240 : w;
}

/* ---------- drawing ---------- */

static void chevron(int cx, int cy, int dir, u32 color)
{
    line(cx + 4 * dir, cy - 8, cx - 4 * dir, cy, 3, color, 255);
    line(cx - 4 * dir, cy, cx + 4 * dir, cy + 8, 3, color, 255);
}

static void star(int cx, int cy, int r, u32 ink, int filled)
{
    /* Five points out, five in, going round. */
    static const int ox[5] = { 0, 951, 588, -588, -951 }, oy[5] = { -1000, -309, 809, 809, -309 };
    static const int ix[5] = { 588, 951, 0, -951, -588 }, iy[5] = { -809, 309, 1000, 309, -809 };
    int x[10], y[10], inner = r * 42 / 100;

    for (int k = 0; k < 5; k++)
    {
        x[k * 2] = cx + ox[k] * r / 1000;
        y[k * 2] = cy + oy[k] * r / 1000;
        x[k * 2 + 1] = cx + ix[k] * inner / 1000;
        y[k * 2 + 1] = cy + iy[k] * inner / 1000;
    }

    if (filled)
    {
        for (int k = 0; k < 10; k += 2)
            line(cx, cy, x[k], y[k], 3, ink, 255);
        circle(cx, cy, inner + 1, ink, 255);
    }
    for (int i = 0; i < 10; i++)
        line(x[i], y[i], x[(i + 1) % 10], y[(i + 1) % 10], 2, ink, 255);
}

static void outline_rect(int x, int y, int w, int h, int r, u32 ink, u32 bg)
{
    round_rect(x, y, w, h, r, ink, 255);
    round_rect(x + 2, y + 2, w - 4, h - 4, r > 2 ? r - 2 : 0, bg, 255);
}

static void icon(int kind, int cx, int cy, u32 ink, u32 bar_bg)
{
    int x = cx - 17;

    switch (kind)
    {
    case 0: case 1:
        chevron(cx, cy, kind == 0 ? 1 : -1, ink);
        break;
    case 2:
        /* A little house. */
        line(x + 9, cy, x + 17, cy - 8, 2, ink, 255);
        line(x + 17, cy - 8, x + 25, cy, 2, ink, 255);
        fill(x + 11, cy, 2, 9, ink, 255);
        fill(x + 22, cy, 2, 9, ink, 255);
        fill(x + 11, cy + 8, 13, 2, ink, 255);
        break;
    case 3:
        /* Reload: a ring with a gap and an arrow head. */
        circle(cx, cy, 8, ink, 255);
        circle(cx, cy, 6, bar_bg, 255);
        fill(cx + 1, cy - 9, 9, 7, bar_bg, 255);
        line(cx + 1, cy - 7, cx + 6, cy - 11, 2, ink, 255);
        line(cx + 1, cy - 7, cx + 6, cy - 3, 2, ink, 255);
        break;
    case 4:
        /* Bookmarks: a star. */
        star(cx, cy + 1, 9, ink, 0);
        break;
    case 5:
        /* History: a clock. */
        circle(cx, cy, 9, ink, 255);
        circle(cx, cy, 7, bar_bg, 255);
        line(cx, cy, cx, cy - 5, 2, ink, 255);
        line(cx, cy, cx + 4, cy + 2, 2, ink, 255);
        break;
    case 7:
        /* The sidebar: a panel with a line. */
        outline_rect(cx - 10, cy - 8, 20, 16, 3, ink, bar_bg);
        fill(cx - 4, cy - 8, 2, 16, ink, 255);
        break;
    case 8:
        /* Bookmarks: a ribbon. */
        outline_rect(cx - 7, cy - 9, 14, 18, 2, ink, bar_bg);
        line(cx - 6, cy + 8, cx, cy + 3, 2, bar_bg, 255);
        line(cx + 6, cy + 8, cx, cy + 3, 2, bar_bg, 255);
        line(cx - 6, cy + 9, cx, cy + 3, 2, ink, 255);
        line(cx + 6, cy + 9, cx, cy + 3, 2, ink, 255);
        break;
    case 6:
        /* Downloads: an arrow into a tray. */
        line(cx, cy - 9, cx, cy + 3, 2, ink, 255);
        line(cx - 5, cy - 2, cx, cy + 3, 2, ink, 255);
        line(cx + 5, cy - 2, cx, cy + 3, 2, ink, 255);
        fill(cx - 8, cy + 7, 16, 2, ink, 255);
        break;
    }
}

static u32 chrome_bg(void) { return theme.light ? 0xEEF2F8 : 0x0A1430; }
static u32 strip_bg(void) { return theme.light ? 0xDDE4EE : 0x060D22; }

static void toolbar_button(int x, int kind, int enabled)
{
    int cy = TOOL_CY;
    u32 ink = enabled ? theme.text : theme.text_faint;

    if (enabled && hover(x, cy - 17, 34, 34))
        circle(x + 17, cy, 17, theme.hover, 60);
    icon(kind, x + 17, cy, ink, chrome_bg());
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

static void draw_chrome(void);

static void draw(void)
{
    if (cur_bridge)
    {
        /* Real Chrome: the latest picture of the page. */
        int sw = side_w();
        fill(sw, BAR_H, WIDTH - sw, HEIGHT - BAR_H, 0x0B1020, 255);
        if (frame_ok && frame_pic.pixels)
            picture(frame_pic.pixels, frame_pic.w, frame_pic.h, sw, BAR_H, frame_pic.w, frame_pic.h);
        else
            text_centered(sw + (WIDTH - sw) / 2, BAR_H + (HEIGHT - BAR_H) / 2 - 10,
                          bridge_ok == 1 ? "Opening..." : "Connecting to Chrome...", 0x8A98B8, FONT_UI);
        draw_chrome();
        present();
        return;
    }

    fill(0, 0, WIDTH, HEIGHT, page_bg, 255);

    /* Page. */
    int hovered_link = -1;

    for (int i = 0; i < box_count; i++)
    {
        struct box *b = &boxes[i];
        int y = box_y(b);

        if (y + b->h < BAR_H || y > HEIGHT)
            continue;

        if (b->link >= 0 && hover(b->x - 4, y, b->w + 8, b->h + 2))
            hovered_link = b->link;
    }

    /* In layers: the page, then positioned things by z-index. */
    for (int pass = -1; pass <= 13; pass++)
    {
    if (!(layers_used & (1 << (pass + 1))))
        continue;
    for (int i = 0; i < box_count; i++)
    {
        struct box *b = &boxes[i];
        if (b->layer != pass)
            continue;
        int y = box_y(b);

        if (y + b->h < BAR_H - 20 || y > HEIGHT)
            continue;

        switch (b->type)
        {
        case BOX_BACK:
        {
            int r = b->pad ? b->pad - 1 : 6;
            if (r * 2 > b->h) r = b->h / 2;
            if (b->underline == 2)
            {
                /* an outline: the border, then what's inside it */
                round_rect(b->x, y, b->w, b->h, r, b->color, 255);
                round_rect(b->x + 1, y + 1, b->w - 2, b->h - 2, r > 0 ? r - 1 : 0, (u32)b->text, 255);
            }
            else if (b->underline == 3)
            {
                round_rect(b->x, y, b->w, b->h, r, (u32)b->text, 255);
                round_rect(b->x + 1, y + 1, b->w - 2, b->h - 2, r > 0 ? r - 1 : 0, b->color, 255);
            }
            else
                round_rect(b->x, y, b->w, b->h, r, b->color, 255);
            break;
        }
        case BOX_RULE:
            fill(b->x, y, b->w, b->h, b->color, 255);
            break;
        case BOX_BULLET:
            circle(b->x, y, 3, b->color, 255);
            break;
        case BOX_INPUT: case BOX_BUTTON: case BOX_CHECK: case BOX_SELECT:
            draw_field(b, y);
            break;
        case BOX_VIDEO:
        {
            int hov = b->link >= 0 && b->link == hovered_link;
            round_rect(b->x, y, b->w, b->h, 10, 0x0A0E18, 255);
            int cx = b->x + b->w / 2, cy = y + b->h / 2;
            circle(cx, cy, 32, theme.accent, hov ? 255 : 210);
            for (int c = 0; c < 22; c++)
            {
                int half = 13 * (22 - c) / 22;
                fill(cx - 8 + c, cy - half, 1, half * 2 + 1, 0xFFFFFF, 255);
            }
            if (b->text >= 0)
                text(b->x + 14, y + b->h - 28, pool + b->text, 0xC9D2E3, FONT_SMALL);
            text_right(b->x + b->w - 14, y + b->h - 28, "Play in Videos", 0x8A98B8, FONT_SMALL);
            break;
        }
        case BOX_IMAGE:
        {
            struct webimg *im = b->text >= 0 && b->text < image_count_on_page ? &images[b->text] : 0;

            int full = b->underline | (b->pad << 8);   /* cut off by overflow: hidden (its whole height) */
            if (im && im->state == IMG_READY && im->pic.pixels && full > b->h)
            {
                int sh = im->pic.h * b->h / full;
                if (sh > 0)
                    picture(im->pic.pixels, im->pic.w, sh, b->x, y, b->w, b->h);
            }
            else if (im && im->state == IMG_READY && im->pic.pixels)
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

            if (b->text >= 0 && b->face && b->face < face_count && faces[b->face].state == 2)
                face_draw(b->x, y, pool + b->text, c, b->face, b->fpx, b->w, b->h);
            else if (b->text >= 0)
                text(b->x, y, pool + b->text, c, b->font);

            if (b->underline && (b->link < 0 || b->link == hovered_link))
                fill(b->x, y + (b->face ? b->h : font_height(b->font)) - 2, b->w, 1, c, 255);
            break;
        }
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

    draw_chrome();
    present();
}




/* ---------- the Chrome bridge ---------- */

static int frame_is_close = 0;
static int bridge_failures = 0;

static void bridge_cmd(const char *line)
{
    int n = str_len(line);
    if (cmd_len + n + 2 >= (int)sizeof(cmds))
        return;
    for (int i = 0; i < n; i++)
        cmds[cmd_len++] = line[i];
    cmds[cmd_len++] = '\n';
    cmds[cmd_len] = 0;
}

static void bridge_cmd2(const char *word, int a, int b)
{
    char line[48], num[12];
    str_copy(line, word, sizeof(line));
    str_append(line, " ", sizeof(line));
    str_number(num, a);
    str_append(line, num, sizeof(line));
    if (b != -99999)
    {
        str_append(line, " ", sizeof(line));
        str_number(num, b);
        str_append(line, num, sizeof(line));
    }
    bridge_cmd(line);
}

/* Typed text goes as "text" with %XX for anything unusual. */
static void bridge_text(int c)
{
    static const char hex[] = "0123456789ABCDEF";
    char line[12] = "text ";
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
    {
        line[5] = (char)c;
        line[6] = 0;
    }
    else
    {
        line[5] = '%';
        line[6] = hex[(c >> 4) & 15];
        line[7] = hex[c & 15];
        line[8] = 0;
    }
    bridge_cmd(line);
}

static void url_for(char *out, int uid)
{
    char num[12];
    str_copy(out, BRIDGE "/frame?tab=", 64);
    str_number(num, uid);
    str_append(out, num, 64);
}

/* Ask the bridge for the next picture (taking whatever input is waiting). */
static void bridge_send(void)
{
    if (bridge_ok != 1 || frame_fetch >= 0 || loading || img_loading >= 0 || sheet_fetch_id >= 0)
        return;

    char url[64];

    if (close_count)
    {
        url_for(url, close_uids[--close_count]);
        frame_is_close = 1;
        frame_fetch = net_post(url, "close\n");
        return;
    }

    if (!cur_bridge)
        return;

    int vw = WIDTH - side_w(), vh = HEIGHT - BAR_H;
    if (vw != sent_w || vh != sent_h)
    {
        /* The size goes first. */
        char keep[sizeof(cmds)];
        str_copy(keep, cmds, sizeof(keep));
        cmd_len = 0;
        cmds[0] = 0;
        bridge_cmd2("size", vw, vh);
        str_append(cmds, keep, sizeof(cmds));
        cmd_len = str_len(cmds);
        sent_w = vw;
        sent_h = vh;
    }
    if (move_pending)
    {
        bridge_cmd2("move", move_x, move_y);
        move_pending = 0;
    }
    if (wheel_pending)
    {
        bridge_cmd2("wheel", wheel_pending, -99999);
        wheel_pending = 0;
    }

    url_for(url, cur_uid);
    frame_is_close = 0;
    frame_fetch = net_post(url, cmds);
    cmd_len = 0;
    cmds[0] = 0;
    frame_sent = ticks();
}

/* A tab moves over to the bridge (a web address was opened in it). */
static void bridge_go(const char *where)
{
    cur_bridge = 1;
    tabs[tab_current].bridge = 1;
    char line[URL_MAX + 8];
    str_copy(line, "nav ", sizeof(line));
    str_append(line, where, sizeof(line));
    bridge_cmd(line);
    str_copy(path, str_eq(where, "home") ? "" : where, sizeof(path));
    title[0] = 0;
    bridge_loading = 1;
    editing = 0;
    bridge_send();
}

static void bridge_lost(void)
{
    /* The bridge went away: this engine takes over. */
    bridge_ok = 0;
    frame_ok = 0;
    for (int i = 0; i < tab_count; i++)
        tabs[i].bridge = 0;
    cur_bridge = 0;
    load(path[0] ? path : HOME, 1);
}

static void frame_arrived(void)
{
    struct app_fetch_info info;
    net_result(frame_fetch, &info, 0, 0);
    if (info.state == FETCH_LOADING)
        return;

    int id = frame_fetch, closing = frame_is_close;
    frame_fetch = -1;

    if (info.state != FETCH_DONE || info.status != 200)
    {
        if (++bridge_failures >= 3)
            bridge_lost();
        return;
    }
    bridge_failures = 0;

    int n = net_result(id, &info, frame_buf, FRAME_MAX);
    if (closing || n < 6 || !starts_with(frame_buf, "MXF1"))
        return;

    /* Five lines: MXF1, address, title, loading, something to do. */
    char *line[5];
    char *p = frame_buf;
    for (int k = 0; k < 5; k++)
    {
        line[k] = p;
        while (p < frame_buf + n && *p != '\n')
            p++;
        if (p >= frame_buf + n)
            return;
        *p++ = 0;
    }

    if (!cur_bridge)
        return;                             /* the tab moved to a page of ours meanwhile */

    char old_path[URL_MAX];
    str_copy(old_path, path, sizeof(old_path));
    str_copy(path, line[1], sizeof(path));
    str_copy(title, line[2], sizeof(title));
    bridge_loading = line[3][0] == '1';

    if (!str_eq(old_path, path))
        bookmarked = path[0] ? is_bookmarked(path) : 0;
    if (!bridge_loading && path[0] && !str_eq(path, last_recorded))
    {
        str_copy(last_recorded, path, sizeof(last_recorded));
        record_history(path, title);
    }

    if (starts_with(line[4], "open "))
        run_app(line[4] + 5);

    /* The picture. */
    int jpeg_len = (int)(frame_buf + n - p);
    if (jpeg_len > 0)
    {
        mem_release(page_memory);
        frame_ok = pic_decode(p, (u32)jpeg_len, &frame_pic, 2000, 1400) > 0;
    }
}

/* ---------- the browser around the page (tabs, toolbar, sidebar) ---------- */

/* The MatrixOS "M", s pixels wide. */
static void draw_m(int x, int y, int s, u32 color)
{
    int h = s * 6 / 10, w = s / 6 + 1;
    line(x + w / 2, y + h, x + w / 2, y, w, color, 255);
    line(x + w / 2, y, x + s / 2, y + h * 6 / 10, w, color, 255);
    line(x + s / 2, y + h * 6 / 10, x + s - w / 2, y, w, color, 255);
    line(x + s - w / 2, y, x + s - w / 2, y + h, w, color, 255);
}

static const char *tab_title(int i)
{
    if (i == tab_current)
        return (loading || (cur_bridge && bridge_loading && !title[0])) ? "Loading..." :
               title[0] ? title : (path[0] ? path : "New Tab");
    return tabs[i].title[0] ? tabs[i].title : tabs[i].path[0] ? tabs[i].path : "New Tab";
}

static void fit(char *out, const char *s, int max_w, int font)
{
    str_copy(out, s, 96);
    while (str_len(out) > 3 && text_width(out, font) > max_w)
    {
        int n = str_len(out);
        out[n - 4] = '.'; out[n - 3] = '.'; out[n - 2] = '.'; out[n - 1] = 0;
    }
}

/* Which sidebar item the page shown is (1 Home .. 4 Downloads, 0 none). */
static int side_item(void)
{
    if (str_eq(path, HOME) || (cur_bridge && !path[0])) return 1;
    if (str_eq(path, "matrix:bookmarks")) return 2;
    if (str_eq(path, "matrix:history")) return 3;
    if (str_eq(path, "matrix:downloads")) return 4;
    return 0;
}

static void draw_sidebar(void)
{
    int sw = side_w();
    if (!sw)
        return;

    u32 bg = theme.light ? 0xE8EDF5 : 0x081128;
    fill(0, BAR_H, sw, HEIGHT - BAR_H, bg, 255);
    fill(sw - 1, BAR_H, 1, HEIGHT - BAR_H, theme.divider, 255);

    static const char *const names[4] = { "Home", "Bookmarks", "History", "Downloads" };
    static const int kinds[4] = { 2, 8, 5, 6 };
    int on = side_item();

    for (int i = 0; i < 4; i++)
    {
        int y = BAR_H + 14 + i * 46;
        if (on == i + 1)
        {
            round_rect(10, y, sw - 20, 40, 12, theme.accent, 255);
            round_rect(10, y, sw - 20, 20, 12, 0xFFFFFF, 25);
        }
        else if (hover(10, y, sw - 20, 40))
            round_rect(10, y, sw - 20, 40, 12, theme.hover, 45);
        u32 ink = on == i + 1 ? 0xFFFFFF : theme.text;
        icon(kinds[i], 36, y + 20, ink, on == i + 1 ? theme.accent : bg);
        text(62, y + 20 - font_height(FONT_UI) / 2, names[i], ink, FONT_UI);
    }

    int ty = BAR_H + 14 + 4 * 46 + 14;
    fill(16, ty, sw - 32, 1, theme.divider, 255);
    ty += 14;
    text(22, ty, "Tabs", theme.text_dim, FONT_UI);
    if (hover(sw - 40, ty - 4, 26, 26))
        circle(sw - 27, ty + 9, 13, theme.hover, 60);
    fill(sw - 33, ty + 8, 12, 2, theme.text_dim, 255);
    fill(sw - 28, ty + 3, 2, 12, theme.text_dim, 255);
    ty += 30;

    for (int i = 0; i < tab_count && ty + 34 < HEIGHT; i++, ty += 38)
    {
        if (i == tab_current)
            round_rect(10, ty, sw - 20, 34, 10, theme.accent, theme.light ? 40 : 55);
        else if (hover(10, ty, sw - 20, 34))
            round_rect(10, ty, sw - 20, 34, 10, theme.hover, 40);
        draw_m(22, ty + 12, 18, i == tab_current ? theme.text : theme.text_dim);
        char label[96];
        fit(label, tab_title(i), sw - 96, FONT_SMALL);
        text(50, ty + 17 - font_height(FONT_SMALL) / 2, label, theme.text, FONT_SMALL);
        int xx = sw - 30, xy = ty + 17;
        line(xx - 4, xy - 4, xx + 4, xy + 4, 2, theme.text_dim, 255);
        line(xx + 4, xy - 4, xx - 4, xy + 4, 2, theme.text_dim, 255);
    }
}

/* 0 no lock (start page, files), 1 secure, 2 https but not confirmed, 3 plain http, 4 secure but parts weren't */
static int lock_state(void)
{
    if (starts_with(path, "https://"))
    {
        if (cur_bridge || page_secure == -1)
            return 1;
        if (page_secure == 0 || page_secure == -2)
            return 2;
        return page_mixed ? 4 : 1;
    }
    if (starts_with(path, "http://"))
        return 3;
    return 0;
}

/* Field i of page_security ("1|authority|site|issuer|expires|TLS|cipher"). */
static void security_field(int i, char *out, int max)
{
    const char *p = page_security;
    while (i > 0 && *p)
        if (*p++ == '|')
            i--;
    int k = 0;
    while (p[k] && p[k] != '|' && k < max - 1)
    {
        out[k] = p[k];
        k++;
    }
    out[k] = 0;
}

static void draw_lock_panel(void)
{
    int kind = lock_state();
    if (!lock_open || !kind || editing)
        return;

    char lines[8][140];
    int n = 0;
    const char *title;
    u32 tc;
    char f[7][100];
    for (int i = 0; i < 7; i++)
        security_field(i, f[i], sizeof(f[i]));

    if (kind == 3)
    {
        title = "This page isn't secure";
        tc = 0xF5A524;
        str_copy(lines[n++], "It came over plain http: nothing is encrypted.", 140);
        str_copy(lines[n++], "Others on the network could see or change it.", 140);
        str_copy(lines[n++], "Don't type passwords or card numbers here.", 140);
    }
    else if (cur_bridge)
    {
        title = "Shown by Chrome";
        tc = theme.text;
        str_copy(lines[n++], "Chrome checked this site's certificate.", 140);
    }
    else if (kind == 2)
    {
        title = "Not secure";
        tc = 0xE5484D;
        str_copy(lines[n], "Problem: ", 140);
        str_append(lines[n++], page_secure == -2 ? "see the page" : f[1], 140);
        str_copy(lines[n++], "You chose to open it anyway (until MatrixOS restarts).", 140);
        if (f[2][0]) { str_copy(lines[n], "Certificate for: ", 140); str_append(lines[n++], f[2], 140); }
        if (f[3][0]) { str_copy(lines[n], "Issued by: ", 140); str_append(lines[n++], f[3], 140); }
    }
    else
    {
        title = kind == 4 ? "Mostly secure" : "Connection is secure";
        tc = kind == 4 ? 0xF5A524 : 0x2FB463;
        if (f[2][0]) { str_copy(lines[n], "Certificate for: ", 140); str_append(lines[n++], f[2], 140); }
        if (f[3][0]) { str_copy(lines[n], "Issued by: ", 140); str_append(lines[n++], f[3], 140); }
        if (f[1][0]) { str_copy(lines[n], "Trusted through: ", 140); str_append(lines[n++], f[1], 140); }
        if (str_len(f[4]) == 8)
        {
            static const char *const mon[12] = { "January", "February", "March", "April", "May", "June", "July",
                                                 "August", "September", "October", "November", "December" };
            int m = (f[4][4] - '0') * 10 + (f[4][5] - '0');
            char d[3] = { f[4][6] == '0' ? f[4][7] : f[4][6], f[4][6] == '0' ? 0 : f[4][7], 0 };
            char y[5] = { f[4][0], f[4][1], f[4][2], f[4][3], 0 };
            str_copy(lines[n], "Valid until: ", 140);
            if (m >= 1 && m <= 12) str_append(lines[n], mon[m - 1], 140);
            str_append(lines[n], " ", 140);
            str_append(lines[n], d, 140);
            str_append(lines[n], ", ", 140);
            str_append(lines[n++], y, 140);
        }
        if (f[5][0])
        {
            str_copy(lines[n], "Encryption: ", 140);
            str_append(lines[n], f[5], 140);
            str_append(lines[n], ", ", 140);
            str_append(lines[n++], f[6], 140);
        }
        if (kind == 4)
            str_copy(lines[n++], "Some pictures or files on it came over plain http.", 140);
    }

    int pw = 420, lh = font_height(FONT_UI) + 8;
    int px = 146, py = BAR_H + 4, ph = 56 + n * lh + 10;
    if (px + pw > WIDTH - 10) pw = WIDTH - 10 - px;
    round_rect(px + 2, py + 4, pw, ph, 14, 0x000000, 70);
    round_rect(px, py, pw, ph, 14, theme.divider, 255);
    round_rect(px + 1, py + 1, pw - 2, ph - 2, 13, theme.light ? 0xFFFFFF : 0x111A30, 255);
    circle(px + 26, py + 28, 10, tc, 255);
    text(px + 46, py + 28 - font_height(FONT_UI_BOLD) / 2, title, theme.text, FONT_UI_BOLD);
    for (int i = 0; i < n; i++)
    {
        char shown[140];
        fit(shown, lines[i], pw - 36, FONT_UI);
        text(px + 18, py + 56 + i * lh, shown, theme.text_dim, FONT_UI);
    }
}

static void draw_chrome(void)
{
    u32 bar = chrome_bg(), strip = strip_bg();

    draw_sidebar();

    /* Tab strip, with "M Web" at the start. */
    fill(0, 0, WIDTH, TAB_H, strip, 255);
    draw_m(16, 15, 26, theme.text);
    text(50, (TAB_H - font_height(FONT_TITLE)) / 2, "Web", theme.text, FONT_TITLE);
    fill(TABS_X - 12, 12, 1, TAB_H - 24, theme.divider, 255);

    int tw = tab_width();
    for (int i = 0; i < tab_count; i++)
    {
        int tx = TABS_X + i * tw, on = i == tab_current;

        if (on)
        {
            round_rect(tx, 6, tw - 6, TAB_H, 12, bar, 255);
            round_rect(tx, 6, tw - 6, 2, 1, theme.accent, 200);
        }
        else if (hover(tx, 6, tw - 6, TAB_H - 10))
            round_rect(tx, 6, tw - 6, TAB_H - 10, 12, theme.hover, 40);

        draw_m(tx + 12, 20, 18, on ? theme.accent : theme.text_dim);
        char label[96];
        fit(label, tab_title(i), tw - 70, FONT_UI);
        text(tx + 38, 6 + (TAB_H - 10 - font_height(FONT_UI)) / 2 + 2, label, on ? theme.text : theme.text_dim, FONT_UI);

        int xx = tx + tw - 24, xy = 6 + (TAB_H - 10) / 2 + 2;
        if (hover(xx - 9, xy - 9, 18, 18))
            circle(xx, xy, 9, theme.hover, 90);
        line(xx - 4, xy - 4, xx + 4, xy + 4, 2, theme.text_dim, 255);
        line(xx + 4, xy - 4, xx - 4, xy + 4, 2, theme.text_dim, 255);
    }

    if (tab_count < MAX_TABS)
    {
        int px = TABS_X + tab_count * tw + 8, py = 6 + (TAB_H - 10) / 2 + 2;
        if (hover(px, py - 13, 26, 26))
            circle(px + 13, py, 13, theme.hover, 60);
        fill(px + 6, py - 1, 14, 2, theme.text_dim, 255);
        fill(px + 12, py - 7, 2, 14, theme.text_dim, 255);
    }

    /* Toolbar. */
    fill(0, TAB_H, WIDTH, TOOL_H, bar, 255);
    fill(0, BAR_H - 1, WIDTH, 1, theme.divider, 255);

    int can_back = cur_bridge ? 1 : history_pos > 0;
    int can_fwd = cur_bridge ? 1 : history_pos < history_len - 1;

    round_rect(12, TOOL_CY - 19, 80, 38, 19, theme.light ? 0xFFFFFF : 0x101C3A, 255);
    toolbar_button(16, 0, can_back);
    toolbar_button(54, 1, can_fwd);
    toolbar_button(100, 3, 1);

    int right = WIDTH - 3 * 40 - 12;
    toolbar_button(right + 6, 8, 1);
    toolbar_button(right + 46, 6, 1);
    toolbar_button(right + 86, 7, 1);

    int ax = 146, aw = right - ax - 8, ay = TOOL_CY - 20, ah = 40;
    round_rect(ax, ay, aw, ah, ah / 2, theme.light ? 0xFFFFFF : 0x0E1A38, 255);
    round_rect(ax, ay, aw, ah, ah / 2, theme.accent, editing ? 110 : 35);
    round_rect(ax + 1, ay + 1, aw - 2, ah - 2, ah / 2 - 1, theme.light ? 0xFFFFFF : 0x0E1A38, 255);

    int ty = ay + (ah - font_height(FONT_UI)) / 2;
    int tx = ax + 18;

    /* The lock: https (red: its certificate didn't check out), or "not secure" for plain http.
       Click it for the details. */
    int lock_kind = lock_state();
    if (!editing && lock_kind)
    {
        int lx = ax + 22, ly = TOOL_CY;
        u32 bg = theme.light ? 0xFFFFFF : 0x0E1A38;
        if (lock_open || hover(lx - 14, ly - 14, 28, 28))
            circle(lx, ly, 14, theme.hover, lock_open ? 140 : 70);
        if (lock_kind == 3)
        {
            /* plain http: an open lock, and the words */
            u32 lc = theme.text_dim;
            circle(lx + 3, ly - 5, 5, lc, 255);
            circle(lx + 3, ly - 5, 3, bg, 255);
            fill(lx - 2, ly - 5, 5, 4, bg, 255);
            round_rect(lx - 7, ly - 2, 14, 10, 2, lc, 255);
            tx = ax + 38;
            if (aw > 420)
            {
                text(tx, ty, "Not secure", theme.text_dim, FONT_UI);
                tx += text_width("Not secure", FONT_UI) + 8;
                fill(tx, ty + 2, 1, font_height(FONT_UI) - 4, theme.divider, 255);
                tx += 9;
            }
        }
        else
        {
            u32 lc = lock_kind == 2 ? 0xE5484D : theme.text_dim;
            circle(lx, ly - 3, 5, lc, 255);
            circle(lx, ly - 3, 3, bg, 255);
            round_rect(lx - 7, ly - 2, 14, 10, 2, lc, 255);
            if (lock_kind == 2)
                for (int k = -9; k <= 9; k++)
                    fill(lx + k, ly + k / 2 - 1, 2, 2, 0xE5484D, 255);
            if (lock_kind == 4)
                circle(lx + 7, ly + 6, 3, 0xF5A524, 255);   /* some parts weren't secure */
            tx = ax + 38;
        }
    }

    /* Star, and which engine shows the page. */
    int end = ax + aw - 12;
    if (!editing && !starts_with(path, "matrix:") && path[0])
    {
        int sx = end - 12, sy = TOOL_CY;
        if (hover(sx - 13, sy - 13, 26, 26))
            circle(sx, sy, 13, theme.hover, 60);
        star(sx, sy + 1, 8, bookmarked ? 0xFFC23D : theme.text_dim, bookmarked);
        end -= 34;
    }
    if (!editing && cur_bridge && bridge_ok == 1)
    {
        int bw = text_width("Chrome", FONT_SMALL) + 18;
        round_rect(end - bw, ay + 9, bw, ah - 18, (ah - 18) / 2, 0x2FB463, 50);
        text(end - bw + 9, ay + (ah - font_height(FONT_SMALL)) / 2, "Chrome", 0x4FD688, FONT_SMALL);
        end -= bw + 8;
    }

    if (editing)
    {
        int e2 = text(tx, ty, address, theme.text, FONT_UI);
        if (!address[0])
            text(tx + 4, ty, "Search or enter a website...", theme.text_faint, FONT_UI);
        fill(e2 + 1, ty, 2, font_height(FONT_UI), theme.accent, 255);
    }
    else if (loading)
    {
        char line2[URL_MAX + 40], num[12];
        struct app_fetch_info info;

        net_result(loading_id, &info, 0, 0);
        str_copy(line2, "Loading ", sizeof(line2));
        str_append(line2, loading_url, sizeof(line2));
        if (info.length > 0)
        {
            str_append(line2, "   ", sizeof(line2));
            str_number(num, (info.length + 1023) / 1024);
            str_append(line2, num, sizeof(line2));
            str_append(line2, " KB", sizeof(line2));
        }
        char shown[96];
        fit(shown, line2, end - tx, FONT_UI);
        text(tx, ty, shown, theme.text_dim, FONT_UI);
    }
    else if (!path[0] || str_eq(path, HOME))
        text(tx + 4, ty, "Search or enter a website...", theme.text_faint, FONT_UI);
    else
    {
        char shown[96];
        const char *p2 = path;
        if (starts_with(p2, "https://")) p2 += 8;
        else if (starts_with(p2, "http://")) p2 += 7;
        fit(shown, p2, end - tx, FONT_UI);
        text(tx, ty, shown, theme.text, FONT_UI);
    }

    /* A moving bar while a page loads. */
    if (loading || (cur_bridge && bridge_loading))
    {
        int t = (int)(ticks() / 2 % 100);
        fill(t * WIDTH / 100 - 120, BAR_H - 3, 240, 3, theme.accent, 255);
    }

    draw_lock_panel();
}

/* ---------- events ---------- */

static void go_back(int delta)
{
    if (cur_bridge)
    {
        bridge_cmd(delta < 0 ? "back" : "forward");
        bridge_loading = 1;
        bridge_send();
        return;
    }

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
    int cy = TOOL_CY, sw = side_w();

    /* The lock: its details open and close; any other click closes them. */
    if (!editing && lock_state() && inside(x, y, 146 + 22 - 14, cy - 14, 28, 28))
    {
        lock_open = !lock_open;
        return;
    }
    if (lock_open)
    {
        lock_open = 0;
        if (y >= BAR_H && x >= 146 && x < 146 + 420 && y < BAR_H + 260)
            return;
    }

    if (y < TAB_H)
    {
        int tw = tab_width();
        int i = (x - TABS_X) / tw;

        editing = 0;
        if (x >= TABS_X && i < tab_count)
        {
            int xx = TABS_X + i * tw + tw - 24, xy = 6 + (TAB_H - 10) / 2 + 2;
            if (inside(x, y, xx - 11, xy - 11, 22, 22))
                close_tab(i);
            else if (i != tab_current)
            {
                save_tab();
                show_tab(i);
            }
        }
        else if (tab_count < MAX_TABS && x >= TABS_X + tab_count * tw + 4 &&
                 x < TABS_X + tab_count * tw + 40)
            new_tab(HOME);
        return;
    }

    if (y < BAR_H)
    {
        int right = WIDTH - 3 * 40 - 12;
        int ax = 146, aw = right - ax - 8;

        if (inside(x, y, 16, cy - 17, 34, 34))
            go_back(-1);
        else if (inside(x, y, 54, cy - 17, 34, 34))
            go_back(1);
        else if (inside(x, y, 100, cy - 17, 34, 34))
        {
            if (cur_bridge)
            {
                bridge_cmd("reload");
                bridge_loading = 1;
            }
            else
                load(path, 0);
        }
        else if (inside(x, y, right + 6, cy - 17, 34, 34))
            load("matrix:bookmarks", 1);
        else if (inside(x, y, right + 46, cy - 17, 34, 34))
            load("matrix:downloads", 1);
        else if (inside(x, y, right + 86, cy - 17, 34, 34))
        {
            sidebar_open = !sidebar_open;
            if (!cur_bridge)
                relayout();
        }
        else if (!editing && !starts_with(path, "matrix:") && path[0] &&
                 inside(x, y, ax + aw - 24 - 14, cy - 14, 28, 28))
            toggle_bookmark();
        else if (x >= ax && x < ax + aw)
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

    /* The sidebar. */
    if (x < sw)
    {
        for (int i = 0; i < 4; i++)
        {
            int iy = BAR_H + 14 + i * 46;
            if (inside(x, y, 10, iy, sw - 20, 40))
            {
                static const char *const where[4] = { HOME, "matrix:bookmarks", "matrix:history", "matrix:downloads" };
                load(where[i], 1);
                return;
            }
        }

        int ty = BAR_H + 14 + 4 * 46 + 14 + 14;
        if (inside(x, y, sw - 40, ty - 4, 26, 26))
        {
            new_tab(HOME);
            return;
        }
        ty += 30;
        for (int i = 0; i < tab_count && ty + 34 < HEIGHT; i++, ty += 38)
        {
            if (!inside(x, y, 10, ty, sw - 20, 34))
                continue;
            if (inside(x, y, sw - 42, ty + 5, 24, 24))
                close_tab(i);
            else if (i != tab_current)
            {
                save_tab();
                show_tab(i);
            }
            return;
        }
        return;
    }

    /* A page shown by Chrome: the click goes there. */
    if (cur_bridge)
    {
        bridge_cmd2("click", x - sw, y - BAR_H);
        bridge_send();
        return;
    }

    /* Pages with scripts: the element clicked hears about it first. */
    if (dom_active() && !scripts_waiting)
    {
        int node = -1;
        for (int pass = 0; pass < 2 && node < 0; pass++)
            for (int i = box_count - 1; i >= 0; i--)
            {
                struct box *b = &boxes[i];
                if (b->node >= 0 && (pass == 1 || b->type != BOX_BACK) &&
                    inside(x, y, b->x - 2, box_y(b) - 2, b->w + 4, b->h + 4))
                {
                    node = b->node;
                    break;
                }
            }
        if (node >= 0)
        {
            int gen = page_generation;
            int stopped = dom_click(node);
            dom_sync();
            next_picture();
            if (stopped || gen != page_generation)
                return;
        }
    }

    editing = 0;
    focus = -1;

    /* Form fields. */
    for (int i = 0; i < box_count; i++)
    {
        struct box *b = &boxes[i];

        if (b->type < BOX_INPUT || b->text < 0 || b->text >= field_count ||
            !inside(x, y, b->x - 2, box_y(b) - 2, b->w + 4, b->h + 4))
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

        if (b->link >= 0 && inside(x, y, b->x - 4, box_y(b), b->w + 8, b->h + 2))
        {
            char href[URL_MAX];

            if (pool[links[b->link]] == '#')
                return;                     /* a jump within the page */

            if (starts_with(pool + links[b->link], "matrix:play:"))
            {
                const char *url = pool + links[b->link] + 12;
                if (is_web(url))
                {
                    play_after_download = 1;
                    load(url, 1);                   /* downloaded, then opened in Videos */
                }
                else if (open_file(url) != 0)
                    system_sound("error");
                return;
            }

            if (str_eq(pool + links[b->link], "matrix:continue") && warned_url[0])
            {
                /* The system lets this site through (until restart). */
                char host[96], bare[96];
                site_of(warned_url, host, sizeof(host));
                const char *h = host + (starts_with(host, "https://") ? 8 : 0);
                int k = 0;
                while (h[k] && h[k] != ':' && h[k] != '/' && k < 95) { bare[k] = h[k]; k++; }
                bare[k] = 0;
                net_allow(bare);
                if (exception_count < 16)
                    str_copy(exceptions[exception_count++], host, sizeof(exceptions[0]));
                load(warned_url, 0);
                return;
            }

            if (str_eq(pool + links[b->link], "matrix:save") && download)
            {
                int saved = save_download();
                system_sound(saved ? "notification" : "error");
                build_file_page(saved ? 1 : -1);
                relayout();
                return;
            }

            resolve_link(pool + links[b->link], path, href, sizeof(href));
            unwrap_redirect(href, sizeof(href));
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
    {
        if (f->form >= 0)
            submit(f->form, -1);       /* a box outside any form: Enter does nothing */
    }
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
    /* Tabs and the address bar, whatever has the focus. */
    if (k == KEY_NEW_TAB)
    {
        new_tab(HOME);
        editing = 1;
        address[0] = 0;
        return;
    }
    if (k == KEY_CLOSE_TAB)
    {
        close_tab(tab_current);
        return;
    }
    if (k == KEY_NEXT_TAB)
    {
        if (tab_count > 1)
        {
            save_tab();
            show_tab((tab_current + 1) % tab_count);
        }
        return;
    }
    if (k == KEY_FOCUS_BAR)
    {
        editing = 1;
        str_copy(address, starts_with(path, "matrix:") ? "" : path, sizeof(address));
        focus = -1;
        return;
    }

    if (cur_bridge && !editing)
    {
        static const struct { int k; const char *name; } keys[] = {
            { '\n', "enter" }, { '\b', "backspace" }, { '\t', "tab" }, { 27, "escape" },
            { KEY_UP, "up" }, { KEY_DOWN, "down" }, { KEY_LEFT, "left" }, { KEY_RIGHT, "right" },
            { KEY_DELETE, "delete" }, { KEY_HOME, "home" }, { KEY_END, "end" },
            { KEY_PAGE_UP, "pageup" }, { KEY_PAGE_DOWN, "pagedown" }, { KEY_SELECT_ALL, "selectall" },
            { KEY_COPY, "copy" }, { KEY_CUT, "cut" }, { ' ', "space" },
        };
        for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
            if (keys[i].k == k)
            {
                char line[24] = "key ";
                str_append(line, keys[i].name, sizeof(line));
                bridge_cmd(line);
                bridge_send();
                return;
            }
        if (k == KEY_PASTE)
        {
            char clip[256];
            int len = clipboard_get(clip, sizeof(clip));
            for (int i = 0; i < len; i++)
                bridge_text((unsigned char)clip[i]);
        }
        else if (k > ' ' && k <= '~')
            bridge_text(k);
        bridge_send();
        return;
    }

    if (focus >= 0 && focus < field_count && !editing)
    {
        int node = fields[focus].node, gen = page_generation;

        if (dom_active() && node >= 0)
        {
            int stopped = dom_key(node, k);
            dom_sync();
            if (stopped || gen != page_generation || focus < 0 || focus >= field_count)
                return;
        }
        char before[VALUE_MAX];
        str_copy(before, fields[focus].value, sizeof(before));
        field_key(k);
        if (dom_active() && gen == page_generation && focus >= 0 && focus < field_count &&
            fields[focus].node == node && node >= 0 && !str_eq(before, fields[focus].value))
        {
            dom_input(node);
            dom_sync();
            next_picture();
        }
        return;
    }

    if (dom_active() && !editing)
    {
        int gen = page_generation;
        int stopped = dom_key(-1, k);
        dom_sync();
        if (stopped || gen != page_generation)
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
    window_resizable(560, 360);
    get_theme(&theme);

    /* Room to keep each tab's page. */
    for (int i = 0; i < MAX_TABS; i++)
        tabs[i].html = mem_alloc(MAX_PAGE + 1);
    script_buf = mem_alloc(SCRIPT_MAX + 1);
    tabs[0].uid = cur_uid;

    /* JavaScript's memory. */
    u32 heap = 11u << 20;
    if (mem_free() < heap + (6u << 20))
        heap = mem_free() > (8u << 20) ? mem_free() - (6u << 20) : mem_free() / 2;
    heap_init(mem_alloc(heap), heap);
    page_memory = mem_mark();
    faces_init();

    /* Opened with a page (double-clicked in Files)? Show that. */
    static char start[URL_MAX];
    if (get_arg(start, sizeof(start)) <= 0)
        str_copy(start, HOME, sizeof(start));

    bridge_ok = 0;
    load(start, 1);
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

        case EVENT_APP_RESIZE:
            WIDTH = e.x;
            HEIGHT = e.y;
            window(WIDTH, HEIGHT, "Web");
            relayout();
            draw();
            break;

        case EVENT_APP_MOUSE_MOVE:
            mouse_x = e.x;
            mouse_y = e.y;
            if (cur_bridge && e.x >= side_w() && e.y >= BAR_H)
            {
                move_x = e.x - side_w();
                move_y = e.y - BAR_H;
                move_pending = 1;
            }
            draw();
            break;

        case EVENT_APP_MOUSE_DOWN:
            click(e.x, e.y);
            draw();
            break;

        case EVENT_APP_WHEEL:
            if (cur_bridge)
            {
                wheel_pending += e.wheel * 100;
                bridge_send();
            }
            else
                scroll_by(e.wheel * 48);
            draw();
            break;

        case EVENT_APP_KEY:
            key(e.key);
            draw();
            break;

        case EVENT_APP_NET:
            if (bridge_hello >= 0 && e.key == bridge_hello)
            {
                struct app_fetch_info info;
                char reply[32];
                int n = net_result(bridge_hello, &info, reply, sizeof(reply) - 1);
                if (info.state == FETCH_LOADING)
                    break;
                bridge_hello = -1;
                reply[n > 0 ? n : 0] = 0;
                bridge_ok = info.state == FETCH_DONE && starts_with(reply, "MATRIXBRIDGE") ? 1 : 0;
                cur_bridge = 0;
                load(start, 1);
                if (bridge_ok != 1)
                    set_timer(0);
            }
            else if (script_fetch_id >= 0 && e.key == script_fetch_id)
                script_arrived();
            else if (js_request_id >= 0 && e.key == js_request_id)
                js_request_arrived();
            else if (loading && e.key == loading_id)
                finish_load();
            else if (sheet_fetch_id >= 0 && e.key == sheet_fetch_id)
                sheet_arrived();
            else if (face_fetch_id >= 0 && e.key == face_fetch_id)
                face_arrived();
            else
                for (int k = 0; k < IMG_PARALLEL; k++)
                    if (img_fetch_ids[k] >= 0 && e.key == img_fetch_ids[k])
                    {
                        picture_arrived(k);
                        break;
                    }
            draw();
            break;

        case EVENT_APP_TIMER:
            if (dom_wants_timer())
            {
                dom_tick();
                dom_sync();
                next_picture();
                start_js_request();
            }
            draw();
            break;
        }
    }
}
