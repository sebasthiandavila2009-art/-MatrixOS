/*
 * Web's document (the DOM) and JavaScript.
 *
 *   parse    HTML -> a tree of nodes (elements, text, comments)
 *   run      the page's scripts, with QuickJS, against that tree
 *   write    the tree back out as HTML for Web's layout, each element
 *            tagged data-mx="N" so clicks can find their element
 *
 * The browser objects scripts see (document, window, Element, events,
 * timers, fetch, localStorage...) are written in JavaScript in
 * webdom_prelude.js, on top of the small native functions here (__mx).
 */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include "quickjs.h"
#include "webdom.h"
#include "webdom_prelude.h"

typedef unsigned int u32;

/* ========================================
 * Nodes
 * ======================================== */

enum { N_ELEMENT = 1, N_TEXT = 3, N_COMMENT = 8, N_DOCUMENT = 9, N_FREE = 0 };

struct attr
{
    char *name, *value;
};

struct node
{
    unsigned char type;
    unsigned char raw;          /* <script> <style>: text kept as it is */
    short attr_count, attr_room;
    char *name;                 /* tag (lower case) */
    char *text;                 /* text / comment */
    struct attr *attrs;
    int parent, first, last, next, prev;
};

static struct node *nodes;
static int node_count, node_room;
static int active = 0, dirty = 0;
static char page_url[512];

static char *dup_n(const char *s, int n)
{
    char *d = malloc((size_t)n + 1);
    if (!d)
        return 0;
    memcpy(d, s, (size_t)n);
    d[n] = 0;
    return d;
}

static char *dup_s(const char *s) { return dup_n(s, (int)strlen(s)); }

static int new_node(int type)
{
    if (node_count == node_room)
    {
        int room = node_room ? node_room * 2 : 1024;
        struct node *n = realloc(nodes, (size_t)room * sizeof(struct node));
        if (!n)
            return -1;
        nodes = n;
        node_room = room;
    }
    struct node *n = &nodes[node_count];
    memset(n, 0, sizeof(*n));
    n->type = (unsigned char)type;
    n->parent = n->first = n->last = n->next = n->prev = -1;
    return node_count++;
}

static int valid(int id) { return id >= 0 && id < node_count && nodes[id].type != N_FREE; }

static void detach(int id)
{
    struct node *n = &nodes[id];

    if (n->parent < 0)
        return;
    struct node *p = &nodes[n->parent];
    if (n->prev >= 0) nodes[n->prev].next = n->next; else p->first = n->next;
    if (n->next >= 0) nodes[n->next].prev = n->prev; else p->last = n->prev;
    n->parent = n->prev = n->next = -1;
    dirty = 1;
}

static int is_ancestor(int a, int of)
{
    for (int p = of; p >= 0; p = nodes[p].parent)
        if (p == a)
            return 1;
    return 0;
}

/* Put child into parent, before `before` (-1: at the end). */
static int insert(int parent, int child, int before)
{
    if (!valid(parent) || !valid(child) || is_ancestor(child, parent))
        return 0;
    if (before >= 0 && (!valid(before) || nodes[before].parent != parent))
        before = -1;
    if (before == child)
        return 1;
    detach(child);

    struct node *p = &nodes[parent], *c = &nodes[child];
    c->parent = parent;
    if (before < 0)
    {
        c->prev = p->last;
        if (p->last >= 0) nodes[p->last].next = child; else p->first = child;
        p->last = child;
    }
    else
    {
        c->next = before;
        c->prev = nodes[before].prev;
        if (c->prev >= 0) nodes[c->prev].next = child; else p->first = child;
        nodes[before].prev = child;
    }
    dirty = 1;
    return 1;
}

static const char *get_attr(int id, const char *name)
{
    struct node *n = &nodes[id];
    for (int i = 0; i < n->attr_count; i++)
        if (!strcmp(n->attrs[i].name, name))
            return n->attrs[i].value;
    return 0;
}

static void set_attr(int id, const char *name, const char *value)
{
    struct node *n = &nodes[id];

    for (int i = 0; i < n->attr_count; i++)
        if (!strcmp(n->attrs[i].name, name))
        {
            char *v = dup_s(value);
            if (v)
            {
                free(n->attrs[i].value);
                n->attrs[i].value = v;
            }
            dirty = 1;
            return;
        }
    if (n->attr_count == n->attr_room)
    {
        int room = n->attr_room ? n->attr_room * 2 : 4;
        struct attr *a = realloc(n->attrs, (size_t)room * sizeof(struct attr));
        if (!a)
            return;
        n->attrs = a;
        n->attr_room = (short)room;
    }
    n->attrs[n->attr_count].name = dup_s(name);
    n->attrs[n->attr_count].value = dup_s(value);
    if (n->attrs[n->attr_count].name && n->attrs[n->attr_count].value)
        n->attr_count++;
    dirty = 1;
}

static void remove_attr(int id, const char *name)
{
    struct node *n = &nodes[id];
    for (int i = 0; i < n->attr_count; i++)
        if (!strcmp(n->attrs[i].name, name))
        {
            free(n->attrs[i].name);
            free(n->attrs[i].value);
            n->attrs[i] = n->attrs[--n->attr_count];
            dirty = 1;
            return;
        }
}

static void free_all(void)
{
    for (int i = 0; i < node_count; i++)
    {
        struct node *n = &nodes[i];
        for (int k = 0; k < n->attr_count; k++)
        {
            free(n->attrs[k].name);
            free(n->attrs[k].value);
        }
        free(n->attrs);
        free(n->name);
        free(n->text);
    }
    free(nodes);
    nodes = 0;
    node_count = node_room = 0;
}


/* ========================================
 * Text: entities in, escapes out
 * ======================================== */

static const struct { const char *name; unsigned code; } entities[] = {
    { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' },
    { "nbsp", 0xA0 }, { "copy", 0xA9 }, { "reg", 0xAE }, { "trade", 0x2122 }, { "hellip", 0x2026 },
    { "mdash", 0x2014 }, { "ndash", 0x2013 }, { "lsquo", 0x2018 }, { "rsquo", 0x2019 },
    { "ldquo", 0x201C }, { "rdquo", 0x201D }, { "bull", 0x2022 }, { "middot", 0xB7 },
    { "laquo", 0xAB }, { "raquo", 0xBB }, { "times", 0xD7 }, { "euro", 0x20AC }, { "pound", 0xA3 },
    { "deg", 0xB0 }, { "rarr", 0x2192 }, { "larr", 0x2190 }, { "uarr", 0x2191 }, { "darr", 0x2193 },
    { "eacute", 0xE9 }, { "aacute", 0xE1 }, { "iacute", 0xED }, { "oacute", 0xF3 }, { "uacute", 0xFA },
    { "ntilde", 0xF1 }, { "Ntilde", 0xD1 }, { "uuml", 0xFC }, { "ouml", 0xF6 }, { "auml", 0xE4 },
    { "iexcl", 0xA1 }, { "iquest", 0xBF }, { "check", 0x2713 }, { "hearts", 0x2665 }, { "star", 0x2606 },
};

static int put_utf8(char *out, unsigned c)
{
    if (c < 0x80) { out[0] = (char)c; return 1; }
    if (c < 0x800) { out[0] = (char)(0xC0 | c >> 6); out[1] = (char)(0x80 | (c & 63)); return 2; }
    if (c < 0x10000)
    {
        out[0] = (char)(0xE0 | c >> 12); out[1] = (char)(0x80 | (c >> 6 & 63)); out[2] = (char)(0x80 | (c & 63));
        return 3;
    }
    out[0] = (char)(0xF0 | c >> 18); out[1] = (char)(0x80 | (c >> 12 & 63));
    out[2] = (char)(0x80 | (c >> 6 & 63)); out[3] = (char)(0x80 | (c & 63));
    return 4;
}

/* Decode &...; into UTF-8 (a new string). */
static char *decode_text(const char *s, int n)
{
    char *out = malloc((size_t)n + 1);
    int o = 0;

    if (!out)
        return 0;
    for (int i = 0; i < n;)
    {
        if (s[i] == '&')
        {
            int j = i + 1;
            unsigned code = 0;
            int ok = 0;

            if (j < n && s[j] == '#')
            {
                int hex = j + 1 < n && (s[j + 1] == 'x' || s[j + 1] == 'X');
                j += hex ? 2 : 1;
                int start = j;
                while (j < n && j - start < 8 && ((s[j] >= '0' && s[j] <= '9') ||
                       (hex && ((s[j] >= 'a' && s[j] <= 'f') || (s[j] >= 'A' && s[j] <= 'F')))))
                {
                    int d = s[j] <= '9' ? s[j] - '0' : (s[j] | 32) - 'a' + 10;
                    code = code * (hex ? 16 : 10) + (unsigned)d;
                    j++;
                }
                ok = j > start && code > 0 && code < 0x110000;
            }
            else
            {
                int start = j;
                while (j < n && j - start < 10 && ((s[j] | 32) >= 'a' && (s[j] | 32) <= 'z'))
                    j++;
                for (unsigned k = 0; k < sizeof(entities) / sizeof(entities[0]); k++)
                    if ((int)strlen(entities[k].name) == j - start && !strncmp(entities[k].name, s + start, (size_t)(j - start)))
                    {
                        code = entities[k].code;
                        ok = 1;
                    }
            }
            if (ok && (j - i + 1) >= 3)
            {
                /* UTF-8 is never longer than the entity it came from (&#NN; >= 4 bytes). */
                char tmp[4];
                int len = put_utf8(tmp, code);
                if (len <= j - i + (j < n && s[j] == ';'))
                {
                    memcpy(out + o, tmp, (size_t)len);
                    o += len;
                    i = j < n && s[j] == ';' ? j + 1 : j;
                    continue;
                }
            }
        }
        out[o++] = s[i++];
    }
    out[o] = 0;
    return out;
}


/* ========================================
 * Parsing HTML
 * ======================================== */

static int lower_c(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int space_c(int c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r' || c == '\f'; }

static int name_in(const char *name, const char *const *list)
{
    for (int i = 0; list[i]; i++)
        if (!strcmp(name, list[i]))
            return 1;
    return 0;
}

static const char *const void_tags[] = { "area", "base", "br", "col", "embed", "hr", "img", "input",
    "link", "meta", "param", "source", "track", "wbr", "keygen", 0 };
static const char *const raw_tags[] = { "script", "style", "textarea", "title", "xmp", "noscript", 0 };
static const char *const closes_p[] = { "address", "article", "aside", "blockquote", "div", "dl", "fieldset",
    "footer", "form", "h1", "h2", "h3", "h4", "h5", "h6", "header", "hr", "main", "nav", "ol", "p", "pre",
    "section", "table", "ul", "figure", "details", 0 };

static int is_void_tag(const char *name) { return name_in(name, void_tags); }

static int doc_node, html_node, head_node, body_node;

/* The innermost open element with this name, stopping at "scope" elements. */
static int open_with(int cur, const char *name, int stop_at_table)
{
    for (int p = cur; p >= 0 && nodes[p].type == N_ELEMENT; p = nodes[p].parent)
    {
        if (!strcmp(nodes[p].name, name))
            return p;
        if (stop_at_table && (!strcmp(nodes[p].name, "table") || !strcmp(nodes[p].name, "ul") ||
                              !strcmp(nodes[p].name, "ol") || !strcmp(nodes[p].name, "select")))
            return -1;
    }
    return -1;
}

/* Opening `name` may close what's open (a <p> before a <div>...). */
static int implied_close(int cur, const char *name)
{
    int p;

    if (name_in(name, closes_p) && (p = open_with(cur, "p", 1)) >= 0 && p == cur)
        return nodes[p].parent;
    if (!strcmp(name, "li") && (p = open_with(cur, "li", 1)) >= 0)
        return nodes[p].parent;
    if ((!strcmp(name, "dt") || !strcmp(name, "dd")) &&
        ((p = open_with(cur, "dd", 1)) >= 0 || (p = open_with(cur, "dt", 1)) >= 0))
        return nodes[p].parent;
    if (!strcmp(name, "option") && cur >= 0 && nodes[cur].type == N_ELEMENT && !strcmp(nodes[cur].name, "option"))
        return nodes[cur].parent;
    if (!strcmp(name, "tr"))
    {
        if ((p = open_with(cur, "tr", 1)) >= 0)
            return nodes[p].parent;
    }
    if (!strcmp(name, "td") || !strcmp(name, "th"))
    {
        if ((p = open_with(cur, "td", 1)) >= 0 || (p = open_with(cur, "th", 1)) >= 0)
            return nodes[p].parent;
    }
    if (!strcmp(name, "tbody") || !strcmp(name, "thead") || !strcmp(name, "tfoot"))
    {
        int t = open_with(cur, "table", 0);
        if (t >= 0)
            return t;
    }
    return cur;
}

static void add_text_node(int parent, const char *s, int n, int raw)
{
    if (n <= 0 || parent < 0)
        return;
    /* Join with a text node just before it. */
    int last = nodes[parent].last;
    char *t = raw ? dup_n(s, n) : decode_text(s, n);
    if (!t)
        return;
    if (last >= 0 && nodes[last].type == N_TEXT)
    {
        int a = (int)strlen(nodes[last].text), b = (int)strlen(t);
        char *j = realloc(nodes[last].text, (size_t)(a + b + 1));
        if (j)
        {
            memcpy(j + a, t, (size_t)b + 1);
            nodes[last].text = j;
        }
        free(t);
        return;
    }
    int id = new_node(N_TEXT);
    if (id < 0)
    {
        free(t);
        return;
    }
    nodes[id].text = t;
    insert(parent, id, -1);
}

/* Parse HTML into `parent` (the whole page, or innerHTML). */
static void parse_into(int parent, const char *p, int whole_page)
{
    int cur = parent;

    while (*p)
    {
        if (*p != '<')
        {
            const char *s = p;
            while (*p && *p != '<')
                p++;
            /* Text before <body> that's only spaces: skip. */
            int blank = 1;
            for (const char *q = s; q < p; q++)
                if (!space_c(*q))
                    blank = 0;
            if (!(whole_page && blank && (cur == html_node || cur == head_node || cur == doc_node)))
                add_text_node(cur == doc_node || cur == html_node ? (body_node >= 0 ? body_node : cur) : cur, s, (int)(p - s), 0);
            continue;
        }

        if (p[1] == '!')
        {
            if (p[2] == '-' && p[3] == '-')
            {
                const char *end = strstr(p + 4, "-->");
                int id = new_node(N_COMMENT);
                if (id >= 0)
                {
                    nodes[id].text = dup_n(p + 4, end ? (int)(end - p - 4) : (int)strlen(p + 4));
                    insert(cur, id, -1);
                }
                p = end ? end + 3 : p + strlen(p);
            }
            else
            {
                const char *end = strchr(p, '>');      /* <!DOCTYPE html> */
                p = end ? end + 1 : p + strlen(p);
            }
            continue;
        }
        if (p[1] == '?')
        {
            const char *end = strchr(p, '>');
            p = end ? end + 1 : p + strlen(p);
            continue;
        }

        int closing = p[1] == '/';
        const char *q = p + 1 + closing;
        if (!((*q | 32) >= 'a' && (*q | 32) <= 'z'))
        {
            add_text_node(cur, p, 1, 0);           /* a lone "<" */
            p++;
            continue;
        }

        char name[32];
        int nl = 0;
        while (*q && !space_c(*q) && *q != '>' && *q != '/' && nl < 31)
            name[nl++] = (char)lower_c(*q++);
        name[nl] = 0;
        while (*q && !space_c(*q) && *q != '>' && *q != '/')
            q++;

        if (closing)
        {
            const char *end = strchr(q, '>');
            p = end ? end + 1 : q + strlen(q);

            if (!strcmp(name, "html") || !strcmp(name, "body") || !strcmp(name, "head"))
            {
                if (!strcmp(name, "head") && whole_page && body_node >= 0)
                    cur = body_node;
                continue;
            }
            int open = open_with(cur, name, 0);
            if (open >= 0 && is_ancestor(parent, open) && open != parent)
                cur = nodes[open].parent;
            continue;
        }

        /* Attributes. */
        struct attr attrs[32];
        int attr_count = 0, self_close = 0;
        while (*q && *q != '>')
        {
            while (space_c(*q))
                q++;
            if (*q == '/')
            {
                self_close = 1;
                q++;
                continue;
            }
            if (*q == '>' || !*q)
                break;
            const char *an = q;
            while (*q && !space_c(*q) && *q != '=' && *q != '>' && !(*q == '/' && q[1] == '>'))
                q++;
            int anl = (int)(q - an);
            while (space_c(*q))
                q++;
            const char *av = "";
            int avl = 0;
            if (*q == '=')
            {
                q++;
                while (space_c(*q))
                    q++;
                if (*q == '"' || *q == '\'')
                {
                    char quote = *q++;
                    av = q;
                    while (*q && *q != quote)
                        q++;
                    avl = (int)(q - av);
                    if (*q)
                        q++;
                }
                else
                {
                    av = q;
                    while (*q && !space_c(*q) && *q != '>')
                        q++;
                    avl = (int)(q - av);
                }
            }
            if (anl > 0 && attr_count < 32)
            {
                char *n2 = dup_n(an, anl);
                if (n2)
                    for (char *c = n2; *c; c++)
                        *c = (char)lower_c(*c);
                attrs[attr_count].name = n2;
                attrs[attr_count].value = decode_text(av, avl);
                if (n2 && attrs[attr_count].value)
                    attr_count++;
            }
        }
        p = *q ? q + 1 : q;

        /* <html>, <head>, <body>: the ones we made already. */
        if (whole_page && (!strcmp(name, "html") || !strcmp(name, "head") || !strcmp(name, "body")))
        {
            int target = !strcmp(name, "html") ? html_node : !strcmp(name, "head") ? head_node : body_node;
            for (int i = 0; i < attr_count; i++)
            {
                set_attr(target, attrs[i].name, attrs[i].value);
                free(attrs[i].name);
                free(attrs[i].value);
            }
            cur = !strcmp(name, "body") ? body_node : !strcmp(name, "head") ? head_node : cur;
            continue;
        }

        /* Things that belong in <head>, seen before any body content. */
        if (whole_page && cur == html_node)
            cur = (!strcmp(name, "title") || !strcmp(name, "meta") || !strcmp(name, "link") ||
                   !strcmp(name, "style") || !strcmp(name, "script") || !strcmp(name, "base"))
                      ? head_node : body_node;
        else if (whole_page && cur == head_node && !(!strcmp(name, "title") || !strcmp(name, "meta") ||
                 !strcmp(name, "link") || !strcmp(name, "style") || !strcmp(name, "script") ||
                 !strcmp(name, "base") || !strcmp(name, "noscript")))
            cur = body_node;

        cur = implied_close(cur, name);

        int id = new_node(N_ELEMENT);
        if (id < 0)
            break;
        nodes[id].name = dup_s(name);
        for (int i = 0; i < attr_count; i++)
        {
            set_attr(id, attrs[i].name, attrs[i].value);
            free(attrs[i].name);
            free(attrs[i].value);
        }
        insert(cur, id, -1);

        if (is_void_tag(name) || (self_close && strcmp(name, "script")))
            continue;

        if (name_in(name, raw_tags))
        {
            /* Everything up to </name> is its text. */
            const char *s = p;
            while (*p)
            {
                if (p[0] == '<' && p[1] == '/' && !strncasecmp(p + 2, name, (size_t)nl) &&
                    (p[2 + nl] == '>' || space_c(p[2 + nl])))
                    break;
                p++;
            }
            nodes[id].raw = strcmp(name, "textarea") && strcmp(name, "title");
            add_text_node(id, s, (int)(p - s), nodes[id].raw);
            if (*p)
            {
                const char *end = strchr(p, '>');
                p = end ? end + 1 : p + strlen(p);
            }
            continue;
        }
        cur = id;
    }
}

static int make_element(const char *name)
{
    int id = new_node(N_ELEMENT);
    if (id >= 0)
        nodes[id].name = dup_s(name);
    return id;
}

static void parse_page(const char *html)
{
    doc_node = new_node(N_DOCUMENT);
    html_node = make_element("html");
    head_node = make_element("head");
    body_node = make_element("body");
    insert(doc_node, html_node, -1);
    insert(html_node, head_node, -1);
    insert(html_node, body_node, -1);
    parse_into(html_node, html, 1);
}


/* ========================================
 * Writing HTML
 * ======================================== */

static void text_of(int id, char **buf, int *len, int *room);
static void remove_children(int id);

struct sink
{
    char *out;
    int len, max, tag;          /* tag: add data-mx="N" (for Web's layout: no script code either) */
};

static void out_s(struct sink *s, const char *t, int n)
{
    if (s->len + n >= s->max)
        n = s->max - 1 - s->len;
    if (n > 0)
    {
        memcpy(s->out + s->len, t, (size_t)n);
        s->len += n;
    }
}

static void out_c(struct sink *s, const char *t) { out_s(s, t, (int)strlen(t)); }

static void out_escaped(struct sink *s, const char *t, int in_attr)
{
    const char *start = t;
    for (; *t; t++)
    {
        const char *e = *t == '&' ? "&amp;" : *t == '<' ? "&lt;" : *t == '>' ? "&gt;" :
                        (in_attr && *t == '"') ? "&quot;" : 0;
        if (e)
        {
            out_s(s, start, (int)(t - start));
            out_c(s, e);
            start = t + 1;
        }
    }
    out_s(s, start, (int)(t - start));
}

static void write_node(struct sink *s, int id)
{
    struct node *n = &nodes[id];
    char num[16];

    if (s->len >= s->max - 1)
        return;
    switch (n->type)
    {
    case N_TEXT:
        if (n->parent >= 0 && nodes[n->parent].raw)
            out_c(s, n->text);
        else
            out_escaped(s, n->text, 0);
        return;
    case N_COMMENT:
        out_c(s, "<!--");
        out_c(s, n->text);
        out_c(s, "-->");
        return;
    case N_DOCUMENT:
        for (int c = n->first; c >= 0; c = nodes[c].next)
            write_node(s, c);
        return;
    }

    out_c(s, "<");
    out_c(s, n->name);
    for (int i = 0; i < n->attr_count; i++)
    {
        out_c(s, " ");
        out_c(s, n->attrs[i].name);
        out_c(s, "=\"");
        out_escaped(s, n->attrs[i].value, 1);
        out_c(s, "\"");
    }
    if (s->tag)
    {
        snprintf(num, sizeof(num), " data-mx=\"%d\"", id);
        out_c(s, num);
    }
    out_c(s, ">");
    if (is_void_tag(n->name))
        return;
    if (!(s->tag && !strcmp(n->name, "script")))
        for (int c = n->first; c >= 0; c = nodes[c].next)
            write_node(s, c);
    out_c(s, "</");
    out_c(s, n->name);
    out_c(s, ">");
}

int dom_serialize(char *out, int max)
{
    struct sink s = { out, 0, max, 1 };

    if (!active)
        return 0;
    write_node(&s, doc_node);
    out[s.len] = 0;
    dirty = 0;
    return s.len;
}

int dom_dirty(void) { return active && dirty; }

void dom_field_sync(int node, const char *value, int checked)
{
    int was = dirty;

    if (!active || !valid(node) || nodes[node].type != N_ELEMENT)
        return;
    const char *type = get_attr(node, "type");
    if (!strcmp(nodes[node].name, "textarea"))
    {
        char *now = 0;
        int len = 0, room = 64;
        now = malloc(64);
        if (now)
        {
            now[0] = 0;
            text_of(node, &now, &len, &room);
            if (strcmp(now, value))
            {
                remove_children(node);
                add_text_node(node, value, (int)strlen(value), 1);
            }
            free(now);
        }
    }
    else if (type && (!strcasecmp(type, "checkbox") || !strcasecmp(type, "radio")))
    {
        if (checked && !get_attr(node, "checked"))
            set_attr(node, "checked", "");
        else if (!checked && get_attr(node, "checked"))
            remove_attr(node, "checked");
    }
    else if (strcmp(nodes[node].name, "select"))
    {
        const char *v = get_attr(node, "value");
        if (!v || strcmp(v, value))
            set_attr(node, "value", value);
    }
    dirty = was;            /* only what was typed: not a change by a script */
}

static char *node_html(int id, int outer)
{
    struct sink s;
    int room = 4096;

    for (;;)
    {
        s.out = malloc((size_t)room);
        if (!s.out)
            return 0;
        s.len = 0;
        s.max = room;
        s.tag = 0;
        if (outer || nodes[id].type != N_ELEMENT)
            write_node(&s, id);
        else
            for (int c = nodes[id].first; c >= 0; c = nodes[c].next)
                write_node(&s, c);
        if (s.len < room - 1 || room > (8 << 20))
            break;
        free(s.out);
        room *= 4;
    }
    s.out[s.len] = 0;
    return s.out;
}

static void text_of(int id, char **buf, int *len, int *room)
{
    struct node *n = &nodes[id];

    if (n->type == N_TEXT)
    {
        int k = (int)strlen(n->text);
        if (*len + k + 1 > *room)
        {
            int r = (*len + k + 1) * 2;
            char *b = realloc(*buf, (size_t)r);
            if (!b)
                return;
            *buf = b;
            *room = r;
        }
        memcpy(*buf + *len, n->text, (size_t)k);
        *len += k;
        (*buf)[*len] = 0;
        return;
    }
    if (n->type == N_COMMENT)
        return;
    for (int c = n->first; c >= 0; c = nodes[c].next)
        text_of(c, buf, len, room);
}

static void remove_children(int id)
{
    while (nodes[id].first >= 0)
        detach(nodes[id].first);
}


/* ========================================
 * CSS selectors (for querySelector / matches)
 * ======================================== */

/* One compound selector (div.a#b[c]) checked against an element. */
static int class_has(const char *list, const char *word, int wl)
{
    const char *p = list;
    while (p && *p)
    {
        while (space_c(*p))
            p++;
        const char *s = p;
        while (*p && !space_c(*p))
            p++;
        if (p - s == wl && !strncmp(s, word, (size_t)wl))
            return 1;
    }
    return 0;
}

static int index_in_parent(int id, int of_type, int from_end)
{
    int k = 0;
    if (nodes[id].parent < 0)
        return 1;
    for (int c = from_end ? nodes[nodes[id].parent].last : nodes[nodes[id].parent].first; c >= 0;
         c = from_end ? nodes[c].prev : nodes[c].next)
    {
        if (nodes[c].type != N_ELEMENT)
            continue;
        if (of_type && strcmp(nodes[c].name, nodes[id].name))
            continue;
        k++;
        if (c == id)
            return k;
    }
    return k;
}

static int nth_matches(const char *arg, int len, int index)
{
    char a[24];
    int n = len < 23 ? len : 23;
    memcpy(a, arg, (size_t)n);
    a[n] = 0;
    if (!strcmp(a, "odd")) return index % 2 == 1;
    if (!strcmp(a, "even")) return index % 2 == 0;
    char *nn = strchr(a, 'n');
    if (!nn)
        return index == atoi(a);
    int step = nn == a ? 1 : (nn == a + 1 && a[0] == '-') ? -1 : (nn == a + 1 && a[0] == '+') ? 1 : atoi(a);
    int off = atoi(nn + 1);
    if (step == 0)
        return index == off;
    return (index - off) % step == 0 && (index - off) / step >= 0;
}

static int match_complex(int id, const char *sel, int len);

static int match_compound(int id, const char *s, int n)
{
    struct node *e = &nodes[id];
    int i = 0;

    if (e->type != N_ELEMENT)
        return 0;
    if (i < n && s[i] != '.' && s[i] != '#' && s[i] != '[' && s[i] != ':')
    {
        int st = i;
        while (i < n && s[i] != '.' && s[i] != '#' && s[i] != '[' && s[i] != ':')
            i++;
        if (!(i - st == 1 && s[st] == '*'))
        {
            if ((int)strlen(e->name) != i - st || strncasecmp(e->name, s + st, (size_t)(i - st)))
                return 0;
        }
    }
    while (i < n)
    {
        char k = s[i++];
        int st = i;
        if (k == '.' || k == '#')
        {
            while (i < n && s[i] != '.' && s[i] != '#' && s[i] != '[' && s[i] != ':')
                i++;
            if (k == '.')
            {
                if (!class_has(get_attr(id, "class"), s + st, i - st))
                    return 0;
            }
            else
            {
                const char *v = get_attr(id, "id");
                if (!v || (int)strlen(v) != i - st || strncmp(v, s + st, (size_t)(i - st)))
                    return 0;
            }
        }
        else if (k == '[')
        {
            int depth = 1;
            while (i < n && depth)
            {
                if (s[i] == '[') depth++;
                if (s[i] == ']') depth--;
                i++;
            }
            /* name op "value" */
            char name[64], value[256], op = 0;
            int a = st, nl = 0, vl = 0;
            while (a < i - 1 && space_c(s[a])) a++;
            while (a < i - 1 && !strchr("=~|^$*] ", s[a]) && nl < 63)
                name[nl++] = (char)lower_c(s[a++]);
            name[nl] = 0;
            while (a < i - 1 && space_c(s[a])) a++;
            if (a < i - 1 && s[a] != '=')
                op = s[a++];
            if (a < i - 1 && s[a] == '=')
            {
                if (!op) op = '=';
                a++;
                while (a < i - 1 && space_c(s[a])) a++;
                char q = (s[a] == '"' || s[a] == '\'') ? s[a++] : 0;
                while (a < i - 1 && (q ? s[a] != q : !space_c(s[a])) && vl < 255)
                    value[vl++] = s[a++];
            }
            value[vl] = 0;
            const char *v = get_attr(id, name);
            if (!v)
                return 0;
            int L = (int)strlen(v);
            if (op == '=' && strcmp(v, value)) return 0;
            if (op == '~' && !class_has(v, value, vl)) return 0;
            if (op == '^' && strncmp(v, value, (size_t)vl)) return 0;
            if (op == '$' && (L < vl || strcmp(v + L - vl, value))) return 0;
            if (op == '*' && !strstr(v, value)) return 0;
            if (op == '|' && strncmp(v, value, (size_t)vl) && !(L > vl && v[vl] == '-')) return 0;
        }
        else if (k == ':')
        {
            if (i < n && s[i] == ':')
                return 0;               /* ::before etc.: never an element */
            while (i < n && s[i] != '.' && s[i] != '#' && s[i] != '[' && s[i] != ':' && s[i] != '(')
                i++;
            int pl = i - st;
            const char *arg = 0;
            int argl = 0;
            if (i < n && s[i] == '(')
            {
                int depth = 1;
                arg = s + i + 1;
                i++;
                while (i < n && depth)
                {
                    if (s[i] == '(') depth++;
                    if (s[i] == ')') depth--;
                    i++;
                }
                argl = (int)(s + i - 1 - arg);
            }
            #define PS(x) (pl == (int)sizeof(x) - 1 && !strncmp(s + st, x, sizeof(x) - 1))
            if (PS("first-child")) { if (index_in_parent(id, 0, 0) != 1) return 0; }
            else if (PS("last-child")) { if (index_in_parent(id, 0, 1) != 1) return 0; }
            else if (PS("only-child")) { if (index_in_parent(id, 0, 0) != 1 || index_in_parent(id, 0, 1) != 1) return 0; }
            else if (PS("first-of-type")) { if (index_in_parent(id, 1, 0) != 1) return 0; }
            else if (PS("last-of-type")) { if (index_in_parent(id, 1, 1) != 1) return 0; }
            else if (PS("nth-child")) { if (!arg || !nth_matches(arg, argl, index_in_parent(id, 0, 0))) return 0; }
            else if (PS("nth-last-child")) { if (!arg || !nth_matches(arg, argl, index_in_parent(id, 0, 1))) return 0; }
            else if (PS("nth-of-type")) { if (!arg || !nth_matches(arg, argl, index_in_parent(id, 1, 0))) return 0; }
            else if (PS("not")) { if (arg && match_complex(id, arg, argl)) return 0; }
            else if (PS("is") || PS("where") || PS("matches")) { if (!arg || !match_complex(id, arg, argl)) return 0; }
            else if (PS("checked")) { if (!get_attr(id, "checked") && !get_attr(id, "selected")) return 0; }
            else if (PS("disabled")) { if (!get_attr(id, "disabled")) return 0; }
            else if (PS("enabled")) { if (get_attr(id, "disabled")) return 0; }
            else if (PS("empty")) { if (e->first >= 0) return 0; }
            else if (PS("root")) { if (id != html_node) return 0; }
            else if (PS("has"))
            {
                if (!arg) return 0;
                int found = 0;
                /* any element inside it that matches */
                for (int k = id + 1; k < node_count && !found; k++)
                    if (nodes[k].type == N_ELEMENT && is_ancestor(id, k) && k != id && match_complex(k, arg, argl))
                        found = 1;
                if (!found) return 0;
            }
            else if (PS("link") || PS("any-link")) { if (strcmp(e->name, "a") || !get_attr(id, "href")) return 0; }
            else if (PS("nth-last-of-type")) { if (!arg || !nth_matches(arg, argl, index_in_parent(id, 1, 1))) return 0; }
            else if (PS("only-of-type")) { if (index_in_parent(id, 1, 0) != 1 || index_in_parent(id, 1, 1) != 1) return 0; }
            else if (PS("required")) { if (!get_attr(id, "required")) return 0; }
            else if (PS("optional")) { if (get_attr(id, "required")) return 0; }
            else if (PS("read-only")) { if (!get_attr(id, "readonly")) return 0; }
            else if (PS("placeholder-shown")) { if (!get_attr(id, "placeholder")) return 0; }
            else if (PS("defined") || PS("scope")) { }
            /* :hover :focus :visited...: never (nothing is hovered for scripts) */
            else if (PS("hover") || PS("focus") || PS("active") || PS("visited") || PS("focus-within") ||
                     PS("focus-visible") || PS("target")) return 0;
            #undef PS
        }
        else
            return 0;
    }
    return 1;
}

/* "a > b c" read right to left. */
static int match_from(int id, const char *s, int end)
{
    /* The last compound. */
    int e = end;
    while (e > 0 && space_c(s[e - 1]))
        e--;
    int st = e, depth = 0;
    while (st > 0)
    {
        char c = s[st - 1];
        if (c == ')' || c == ']') depth++;
        if (c == '(' || c == '[') depth--;
        if (!depth && (space_c(c) || c == '>' || c == '+' || c == '~'))
            break;
        st--;
    }
    if (!match_compound(id, s + st, e - st))
        return 0;

    int k = st;
    while (k > 0 && space_c(s[k - 1]))
        k--;
    if (k == 0)
        return 1;

    char comb = ' ';
    if (s[k - 1] == '>' || s[k - 1] == '+' || s[k - 1] == '~')
    {
        comb = s[k - 1];
        k--;
    }

    if (comb == '>')
        return nodes[id].parent >= 0 && match_from(nodes[id].parent, s, k);
    if (comb == ' ')
    {
        for (int p = nodes[id].parent; p >= 0; p = nodes[p].parent)
            if (match_from(p, s, k))
                return 1;
        return 0;
    }
    for (int p = nodes[id].prev; p >= 0; p = nodes[p].prev)
    {
        if (nodes[p].type != N_ELEMENT)
            continue;
        if (match_from(p, s, k))
            return 1;
        if (comb == '+')
            return 0;
    }
    return 0;
}

/* A list of selectors: "a, b > c". */
static int match_complex(int id, const char *sel, int len)
{
    int start = 0, depth = 0;

    for (int i = 0; i <= len; i++)
    {
        if (i < len && (sel[i] == '(' || sel[i] == '[')) depth++;
        if (i < len && (sel[i] == ')' || sel[i] == ']')) depth--;
        if (i == len || (sel[i] == ',' && !depth))
        {
            int a = start, b = i;
            while (a < b && space_c(sel[a])) a++;
            while (b > a && space_c(sel[b - 1])) b--;
            if (b > a)
            {
                /* match_from needs its own string to end at b. */
                char buf[512];
                int n = b - a < 511 ? b - a : 511;
                memcpy(buf, sel + a, (size_t)n);
                buf[n] = 0;
                if (match_from(id, buf, n))
                    return 1;
            }
            start = i + 1;
        }
    }
    return 0;
}


/* ========================================
 * JavaScript
 * ======================================== */

static JSRuntime *rt;
static JSContext *ctx;

struct script
{
    int node;
    char *url;                  /* external: its address */
    char *text;                 /* the code, once here */
    int failed;
};
#define MAX_SCRIPTS 96
static struct script scripts[MAX_SCRIPTS];
static int script_count, script_fetching;
static char navigation[512];
static int navigation_pending;
static char doc_title[256];
static int title_set;
static int timers_wanted;

/* Requests from fetch() / XMLHttpRequest, waiting for the network. */
struct request
{
    int id;
    char *method, *url, *body;
};
#define MAX_REQUESTS 16
static struct request requests[MAX_REQUESTS];
static int request_count;

static void report_exception(void)
{
    JSValue e = JS_GetException(ctx);
    const char *m = JS_ToCString(ctx, e);
    JSValue stack = JS_IsObject(e) ? JS_GetPropertyStr(ctx, e, "stack") : JS_UNDEFINED;
    const char *st = JS_IsString(stack) ? JS_ToCString(ctx, stack) : 0;
    printf("Uncaught %s\n%s", m ? m : "error", st ? st : "");
    if (st) JS_FreeCString(ctx, st);
    if (m) JS_FreeCString(ctx, m);
    JS_FreeValue(ctx, stack);
    JS_FreeValue(ctx, e);
}

static void run_jobs(void)
{
    JSContext *c;
    for (int i = 0; i < 10000; i++)
    {
        int r = JS_ExecutePendingJob(rt, &c);
        if (r <= 0)
        {
            if (r < 0)
                report_exception();
            break;
        }
    }
}

/* Call a function of the prelude by name. */
static JSValue call_global(const char *name, int argc, JSValue *argv)
{
    JSValue g = JS_GetGlobalObject(ctx);
    JSValue f = JS_GetPropertyStr(ctx, g, name);
    JSValue r = JS_UNDEFINED;

    if (JS_IsFunction(ctx, f))
    {
        r = JS_Call(ctx, f, g, argc, argv);
        if (JS_IsException(r))
        {
            report_exception();
            r = JS_UNDEFINED;
        }
    }
    JS_FreeValue(ctx, f);
    JS_FreeValue(ctx, g);
    for (int i = 0; i < argc; i++)
        JS_FreeValue(ctx, argv[i]);
    run_jobs();
    return r;
}

static int arg_int(JSValueConst v)
{
    int32_t n = -1;
    JS_ToInt32(ctx, &n, v);
    return n;
}

static JSValue int_or_null(int id) { return id >= 0 ? JS_NewInt32(ctx, id) : JS_NULL; }

#define NATIVE(name) static JSValue name(JSContext *c, JSValueConst this_val, int argc, JSValueConst *argv)
#define UNUSED (void)c; (void)this_val; (void)argc
#define ID0 int id = arg_int(argv[0]); if (!valid(id)) return JS_NULL

NATIVE(n_doc) { UNUSED; (void)argv; return JS_NewInt32(c, doc_node); }
NATIVE(n_type) { UNUSED; ID0; return JS_NewInt32(c, nodes[id].type); }

NATIVE(n_name)
{
    UNUSED; ID0;
    struct node *n = &nodes[id];
    if (n->type == N_TEXT) return JS_NewString(c, "#text");
    if (n->type == N_COMMENT) return JS_NewString(c, "#comment");
    if (n->type == N_DOCUMENT) return JS_NewString(c, "#document");
    return JS_NewString(c, n->name);
}

NATIVE(n_parent) { UNUSED; ID0; return int_or_null(nodes[id].parent); }
NATIVE(n_first) { UNUSED; ID0; return int_or_null(nodes[id].first); }
NATIVE(n_last) { UNUSED; ID0; return int_or_null(nodes[id].last); }
NATIVE(n_next) { UNUSED; ID0; return int_or_null(nodes[id].next); }
NATIVE(n_prev) { UNUSED; ID0; return int_or_null(nodes[id].prev); }

NATIVE(n_children)
{
    UNUSED; ID0;
    int elements_only = argc > 1 && JS_ToBool(c, argv[1]);
    JSValue a = JS_NewArray(c);
    int k = 0;
    for (int ch = nodes[id].first; ch >= 0; ch = nodes[ch].next)
        if (!elements_only || nodes[ch].type == N_ELEMENT)
            JS_SetPropertyUint32(c, a, (u32)k++, JS_NewInt32(c, ch));
    return a;
}

NATIVE(n_get_attr)
{
    UNUSED; ID0;
    if (nodes[id].type != N_ELEMENT) return JS_NULL;
    const char *name = JS_ToCString(c, argv[1]);
    if (!name) return JS_NULL;
    char low[64];
    int i = 0;
    for (; name[i] && i < 63; i++) low[i] = (char)lower_c(name[i]);
    low[i] = 0;
    JS_FreeCString(c, name);

    /* Form fields: what's typed in them now. */
    if (!strcmp(low, "value") || !strcmp(low, "checked"))
    {
        (void)0;
    }
    const char *v = get_attr(id, low);
    return v ? JS_NewString(c, v) : JS_NULL;
}

NATIVE(n_set_attr)
{
    UNUSED; ID0;
    if (nodes[id].type != N_ELEMENT) return JS_UNDEFINED;
    const char *name = JS_ToCString(c, argv[1]);
    const char *value = JS_ToCString(c, argv[2]);
    if (name && value)
    {
        char low[64];
        int i = 0;
        for (; name[i] && i < 63; i++) low[i] = (char)lower_c(name[i]);
        low[i] = 0;
        set_attr(id, low, value);
        if (!strcmp(low, "value"))
            web_field_set_value(id, value);
    }
    JS_FreeCString(c, name);
    JS_FreeCString(c, value);
    return JS_UNDEFINED;
}

NATIVE(n_remove_attr)
{
    UNUSED; ID0;
    const char *name = JS_ToCString(c, argv[1]);
    if (name && nodes[id].type == N_ELEMENT)
    {
        char low[64];
        int i = 0;
        for (; name[i] && i < 63; i++) low[i] = (char)lower_c(name[i]);
        low[i] = 0;
        remove_attr(id, low);
    }
    JS_FreeCString(c, name);
    return JS_UNDEFINED;
}

NATIVE(n_attr_names)
{
    UNUSED; ID0;
    JSValue a = JS_NewArray(c);
    for (int i = 0; i < nodes[id].attr_count; i++)
        JS_SetPropertyUint32(c, a, (u32)i, JS_NewString(c, nodes[id].attrs[i].name));
    return a;
}

NATIVE(n_text)
{
    UNUSED; ID0;
    if (nodes[id].type == N_TEXT || nodes[id].type == N_COMMENT)
        return JS_NewString(c, nodes[id].text);
    char *buf = malloc(256);
    int len = 0, room = 256;
    if (!buf) return JS_NewString(c, "");
    buf[0] = 0;
    text_of(id, &buf, &len, &room);
    JSValue r = JS_NewStringLen(c, buf, (size_t)len);
    free(buf);
    return r;
}

NATIVE(n_set_text)
{
    UNUSED; ID0;
    const char *t = JS_ToCString(c, argv[1]);
    if (!t) return JS_UNDEFINED;
    if (nodes[id].type == N_TEXT || nodes[id].type == N_COMMENT)
    {
        char *d = dup_s(t);
        if (d)
        {
            free(nodes[id].text);
            nodes[id].text = d;
            dirty = 1;
        }
    }
    else
    {
        remove_children(id);
        if (*t)
        {
            int tn = new_node(N_TEXT);
            if (tn >= 0)
            {
                nodes[tn].text = dup_s(t);
                insert(id, tn, -1);
            }
        }
        dirty = 1;
    }
    JS_FreeCString(c, t);
    return JS_UNDEFINED;
}

NATIVE(n_html)
{
    UNUSED; ID0;
    int outer = argc > 1 && JS_ToBool(c, argv[1]);
    char *h = node_html(id, outer);
    JSValue r = JS_NewString(c, h ? h : "");
    free(h);
    return r;
}

NATIVE(n_set_html)
{
    UNUSED; ID0;
    const char *h = JS_ToCString(c, argv[1]);
    if (h && nodes[id].type == N_ELEMENT)
    {
        remove_children(id);
        if (nodes[id].raw || !strcmp(nodes[id].name, "textarea"))
            add_text_node(id, h, (int)strlen(h), nodes[id].raw);
        else
            parse_into(id, h, 0);
        dirty = 1;
    }
    JS_FreeCString(c, h);
    return JS_UNDEFINED;
}

/* Parse HTML into new nodes, in a holder element: returns the holder. */
NATIVE(n_fragment)
{
    UNUSED;
    const char *h = JS_ToCString(c, argv[0]);
    int holder = make_element("template");
    if (h && holder >= 0)
        parse_into(holder, h, 0);
    JS_FreeCString(c, h);
    return int_or_null(holder);
}

NATIVE(n_create)
{
    UNUSED;
    const char *name = JS_ToCString(c, argv[0]);
    int id = -1;
    if (name)
    {
        char low[32];
        int i = 0;
        for (; name[i] && i < 31; i++) low[i] = (char)lower_c(name[i]);
        low[i] = 0;
        id = make_element(low);
    }
    JS_FreeCString(c, name);
    return int_or_null(id);
}

NATIVE(n_create_text)
{
    UNUSED;
    int comment = argc > 1 && JS_ToBool(c, argv[1]);
    const char *t = JS_ToCString(c, argv[0]);
    int id = new_node(comment ? N_COMMENT : N_TEXT);
    if (id >= 0)
        nodes[id].text = dup_s(t ? t : "");
    JS_FreeCString(c, t);
    return int_or_null(id);
}

NATIVE(n_insert)
{
    UNUSED;
    int parent = arg_int(argv[0]), child = arg_int(argv[1]);
    int before = argc > 2 && !JS_IsNull(argv[2]) && !JS_IsUndefined(argv[2]) ? arg_int(argv[2]) : -1;
    return JS_NewBool(c, insert(parent, child, before));
}

NATIVE(n_remove)
{
    UNUSED; ID0;
    detach(id);
    return JS_UNDEFINED;
}

static int clone_node(int id, int deep)
{
    int n = new_node(nodes[id].type);
    if (n < 0)
        return -1;
    if (nodes[id].name) nodes[n].name = dup_s(nodes[id].name);
    if (nodes[id].text) nodes[n].text = dup_s(nodes[id].text);
    nodes[n].raw = nodes[id].raw;
    for (int i = 0; i < nodes[id].attr_count; i++)
        set_attr(n, nodes[id].attrs[i].name, nodes[id].attrs[i].value);
    if (deep)
        for (int ch = nodes[id].first; ch >= 0; ch = nodes[ch].next)
        {
            int cc = clone_node(ch, 1);
            if (cc >= 0)
                insert(n, cc, -1);
        }
    return n;
}

NATIVE(n_clone)
{
    UNUSED; ID0;
    return int_or_null(clone_node(id, argc > 1 && JS_ToBool(c, argv[1])));
}

/* Pseudo-classes this knows; anything else is a syntax error (jQuery then uses its own). */
static int selector_ok(const char *sel)
{
    static const char *const known[] = { "first-child", "last-child", "only-child", "first-of-type", "last-of-type",
        "only-of-type", "nth-child", "nth-last-child", "nth-of-type", "nth-last-of-type", "not", "is", "where",
        "matches", "checked", "disabled", "enabled", "empty", "root", "has", "hover", "focus", "active", "visited",
        "focus-within", "focus-visible", "target", "link", "any-link", "required", "optional", "read-only",
        "placeholder-shown", "defined", "scope", 0 };
    int depth = 0, quote = 0;

    if (!*sel)
        return 0;
    for (const char *p = sel; *p; p++)
    {
        if (quote) { if (*p == quote) quote = 0; continue; }
        if (*p == '"' || *p == '\'') { quote = *p; continue; }
        if (*p == '[') depth++;
        if (*p == ']') depth--;
        if (*p == '\\' && p[1]) { p++; continue; }
        if (*p != ':' || depth)
            continue;
        if (p[1] == ':')
        {
            p++;
            while (p[1] && ((p[1] | 32) >= 'a' && (p[1] | 32) <= 'z' || p[1] == '-')) p++;
            continue;
        }
        const char *n = p + 1;
        int len = 0;
        while (n[len] && (((n[len] | 32) >= 'a' && (n[len] | 32) <= 'z') || n[len] == '-'))
            len++;
        int ok = 0;
        for (int i = 0; known[i]; i++)
            if ((int)strlen(known[i]) == len && !strncasecmp(known[i], n, (size_t)len))
                ok = 1;
        if (!ok)
            return 0;
    }
    return depth == 0;
}

static void collect(int root, const char *sel, int len, int all, JSValue arr, int *k, int *found)
{
    for (int ch = nodes[root].first; ch >= 0; ch = nodes[ch].next)
    {
        if (*found >= 0 && !all)
            return;
        if (nodes[ch].type != N_ELEMENT)
            continue;
        if (match_complex(ch, sel, len))
        {
            if (all)
                JS_SetPropertyUint32(ctx, arr, (u32)(*k)++, JS_NewInt32(ctx, ch));
            else
            {
                *found = ch;
                return;
            }
        }
        collect(ch, sel, len, all, arr, k, found);
    }
}

NATIVE(n_query)
{
    UNUSED; ID0;
    const char *sel = JS_ToCString(c, argv[1]);
    int all = argc > 2 && JS_ToBool(c, argv[2]);
    if (!sel || !selector_ok(sel))
    {
        JSValue err = JS_ThrowSyntaxError(c, "'%s' is not a valid selector", sel ? sel : "");
        JS_FreeCString(c, sel);
        return err;
    }
    JSValue arr = all ? JS_NewArray(c) : JS_NULL;
    int k = 0, found = -1;
    if (sel)
        collect(id, sel, (int)strlen(sel), all, arr, &k, &found);
    JS_FreeCString(c, sel);
    return all ? arr : int_or_null(found);
}

NATIVE(n_matches)
{
    UNUSED; ID0;
    const char *sel = JS_ToCString(c, argv[1]);
    if (!sel || !selector_ok(sel))
    {
        JSValue err = JS_ThrowSyntaxError(c, "'%s' is not a valid selector", sel ? sel : "");
        JS_FreeCString(c, sel);
        return err;
    }
    int r = nodes[id].type == N_ELEMENT && match_complex(id, sel, (int)strlen(sel));
    JS_FreeCString(c, sel);
    return JS_NewBool(c, r);
}

static int find_id(int root, const char *want)
{
    for (int ch = nodes[root].first; ch >= 0; ch = nodes[ch].next)
    {
        if (nodes[ch].type != N_ELEMENT)
            continue;
        const char *v = get_attr(ch, "id");
        if (v && !strcmp(v, want))
            return ch;
        int r = find_id(ch, want);
        if (r >= 0)
            return r;
    }
    return -1;
}

NATIVE(n_by_id)
{
    UNUSED; (void)argv;
    const char *want = JS_ToCString(c, argv[0]);
    int r = want ? find_id(doc_node, want) : -1;
    JS_FreeCString(c, want);
    return int_or_null(r);
}

/* Form fields: what's in them now (Web keeps the typing). */
NATIVE(n_value)
{
    UNUSED; ID0;
    char buf[1024];
    if (web_field_value(id, buf, sizeof(buf)) >= 0)
        return JS_NewString(c, buf);
    if (nodes[id].type == N_ELEMENT && !strcmp(nodes[id].name, "textarea"))
    {
        char *b = malloc(256);
        int len = 0, room = 256;
        if (!b) return JS_NewString(c, "");
        b[0] = 0;
        text_of(id, &b, &len, &room);
        JSValue r = JS_NewString(c, b);
        free(b);
        return r;
    }
    const char *v = get_attr(id, "value");
    return JS_NewString(c, v ? v : "");
}

NATIVE(n_set_value)
{
    UNUSED; ID0;
    const char *v = JS_ToCString(c, argv[1]);
    if (v)
    {
        if (!web_field_set_value(id, v))
            set_attr(id, "value", v);
        else
            dirty = 1;
        if (!strcmp(nodes[id].name, "textarea"))
        {
            remove_children(id);
            add_text_node(id, v, (int)strlen(v), 0);
        }
        else
            set_attr(id, "value", v);
    }
    JS_FreeCString(c, v);
    return JS_UNDEFINED;
}

NATIVE(n_checked)
{
    UNUSED; ID0;
    int r = web_field_checked(id);
    if (r < 0)
        r = get_attr(id, "checked") != 0;
    return JS_NewBool(c, r);
}

NATIVE(n_set_checked)
{
    UNUSED; ID0;
    int on = JS_ToBool(c, argv[1]);
    web_field_set_checked(id, on);
    if (on)
        set_attr(id, "checked", "");
    else
        remove_attr(id, "checked");
    return JS_UNDEFINED;
}

NATIVE(n_focus) { UNUSED; ID0; web_focus_node(id); return JS_UNDEFINED; }
NATIVE(n_scroll_to) { UNUSED; ID0; web_scroll_to(id); return JS_UNDEFINED; }

NATIVE(n_log)
{
    UNUSED;
    const char *s = JS_ToCString(c, argv[0]);
    if (s)
        printf("%s\n", s);
    JS_FreeCString(c, s);
    return JS_UNDEFINED;
}

NATIVE(n_navigate)
{
    UNUSED;
    const char *s = JS_ToCString(c, argv[0]);
    if (s)
    {
        strlcpy(navigation, s, sizeof(navigation));
        navigation_pending = 1;
    }
    JS_FreeCString(c, s);
    return JS_UNDEFINED;
}

NATIVE(n_url) { UNUSED; (void)argv; return JS_NewString(c, page_url); }

int web_cookie_get(const char *url, char *out, int size);    /* in web.c */
void web_cookie_set(const char *url, const char *line);

/* document.cookie: the same cookies the site gets (except HttpOnly ones). */
NATIVE(n_cookie_get)
{
    UNUSED; (void)argv;
    static char out[4096];
    web_cookie_get(page_url, out, sizeof(out));
    return JS_NewString(c, out);
}

NATIVE(n_cookie_set)
{
    UNUSED;
    const char *s = JS_ToCString(c, argv[0]);
    if (s)
        web_cookie_set(page_url, s);
    JS_FreeCString(c, s);
    return JS_UNDEFINED;
}

NATIVE(n_set_title)
{
    UNUSED;
    const char *s = JS_ToCString(c, argv[0]);
    if (s)
    {
        strlcpy(doc_title, s, sizeof(doc_title));
        title_set = 1;
    }
    JS_FreeCString(c, s);
    return JS_UNDEFINED;
}

NATIVE(n_timers) { UNUSED; timers_wanted = JS_ToBool(c, argv[0]); return JS_UNDEFINED; }

NATIVE(n_now)
{
    UNUSED; (void)argv;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return JS_NewFloat64(c, (double)ts.tv_sec * 1000.0 + (double)(ts.tv_nsec / 1000000));
}

NATIVE(n_request)
{
    UNUSED;
    if (request_count >= MAX_REQUESTS)
        return JS_FALSE;
    struct request *r = &requests[request_count];
    const char *m = JS_ToCString(c, argv[1]);
    const char *u = JS_ToCString(c, argv[2]);
    const char *b = argc > 3 && JS_IsString(argv[3]) ? JS_ToCString(c, argv[3]) : 0;
    r->id = arg_int(argv[0]);
    r->method = dup_s(m ? m : "GET");
    r->url = dup_s(u ? u : "");
    r->body = b ? dup_s(b) : 0;
    JS_FreeCString(c, m);
    JS_FreeCString(c, u);
    if (b) JS_FreeCString(c, b);
    request_count++;
    return JS_TRUE;
}

/* localStorage: one file per site, /System/Web/Storage/<site>.json */
static void storage_path(char *out, int max)
{
    const char *p = strstr(page_url, "://");
    char host[96];
    int n = 0;

    p = p ? p + 3 : page_url;
    while (*p && *p != '/' && *p != ':' && n < 90)
    {
        char ch = *p++;
        host[n++] = (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '-' ? ch : '_';
    }
    host[n] = 0;
    snprintf(out, (size_t)max, "/System/Web/Storage/%s.json", n ? host : "local");
}

extern int web_file_read(const char *path, void *buf, int size);
extern int web_file_write(const char *path, const void *data, int size);

NATIVE(n_storage_load)
{
    UNUSED; (void)argv;
    char path[160];
    static char buf[64 * 1024];
    storage_path(path, sizeof(path));
    int n = web_file_read(path, buf, sizeof(buf) - 1);
    if (n <= 0)
        return JS_NewString(c, "{}");
    buf[n] = 0;
    return JS_NewString(c, buf);
}

NATIVE(n_storage_save)
{
    UNUSED;
    char path[160];
    const char *s = JS_ToCString(c, argv[0]);
    storage_path(path, sizeof(path));
    if (s)
        web_file_write(path, s, (int)strlen(s));
    JS_FreeCString(c, s);
    return JS_UNDEFINED;
}

static const JSCFunctionListEntry natives[] = {
    JS_CFUNC_DEF("doc", 0, n_doc),
    JS_CFUNC_DEF("cookieGet", 0, n_cookie_get),
    JS_CFUNC_DEF("cookieSet", 1, n_cookie_set),
    JS_CFUNC_DEF("type", 1, n_type),
    JS_CFUNC_DEF("name", 1, n_name),
    JS_CFUNC_DEF("parent", 1, n_parent),
    JS_CFUNC_DEF("first", 1, n_first),
    JS_CFUNC_DEF("last", 1, n_last),
    JS_CFUNC_DEF("next", 1, n_next),
    JS_CFUNC_DEF("prev", 1, n_prev),
    JS_CFUNC_DEF("children", 2, n_children),
    JS_CFUNC_DEF("getAttr", 2, n_get_attr),
    JS_CFUNC_DEF("setAttr", 3, n_set_attr),
    JS_CFUNC_DEF("removeAttr", 2, n_remove_attr),
    JS_CFUNC_DEF("attrNames", 1, n_attr_names),
    JS_CFUNC_DEF("text", 1, n_text),
    JS_CFUNC_DEF("setText", 2, n_set_text),
    JS_CFUNC_DEF("html", 2, n_html),
    JS_CFUNC_DEF("setHtml", 2, n_set_html),
    JS_CFUNC_DEF("fragment", 1, n_fragment),
    JS_CFUNC_DEF("create", 1, n_create),
    JS_CFUNC_DEF("createText", 2, n_create_text),
    JS_CFUNC_DEF("insert", 3, n_insert),
    JS_CFUNC_DEF("remove", 1, n_remove),
    JS_CFUNC_DEF("clone", 2, n_clone),
    JS_CFUNC_DEF("query", 3, n_query),
    JS_CFUNC_DEF("matches", 2, n_matches),
    JS_CFUNC_DEF("byId", 1, n_by_id),
    JS_CFUNC_DEF("value", 1, n_value),
    JS_CFUNC_DEF("setValue", 2, n_set_value),
    JS_CFUNC_DEF("checked", 1, n_checked),
    JS_CFUNC_DEF("setChecked", 2, n_set_checked),
    JS_CFUNC_DEF("focus", 1, n_focus),
    JS_CFUNC_DEF("scrollTo", 1, n_scroll_to),
    JS_CFUNC_DEF("log", 1, n_log),
    JS_CFUNC_DEF("navigate", 1, n_navigate),
    JS_CFUNC_DEF("url", 0, n_url),
    JS_CFUNC_DEF("setTitle", 1, n_set_title),
    JS_CFUNC_DEF("timers", 1, n_timers),
    JS_CFUNC_DEF("now", 0, n_now),
    JS_CFUNC_DEF("request", 4, n_request),
    JS_CFUNC_DEF("storageLoad", 0, n_storage_load),
    JS_CFUNC_DEF("storageSave", 1, n_storage_save),
};


/* ========================================
 * Pages
 * ======================================== */

static int is_js_type(const char *type)
{
    if (!type || !*type)
        return 1;
    return !strcasecmp(type, "text/javascript") || !strcasecmp(type, "application/javascript") ||
           !strcasecmp(type, "module") || !strcasecmp(type, "text/ecmascript") ||
           !strcasecmp(type, "application/x-javascript");
}

static void find_scripts(int id)
{
    for (int ch = nodes[id].first; ch >= 0; ch = nodes[ch].next)
    {
        if (nodes[ch].type != N_ELEMENT)
            continue;
        if (!strcmp(nodes[ch].name, "script") && is_js_type(get_attr(ch, "type")) &&
            script_count < MAX_SCRIPTS && !get_attr(ch, "nomodule"))
        {
            struct script *s = &scripts[script_count++];
            const char *src = get_attr(ch, "src");
            memset(s, 0, sizeof(*s));
            s->node = ch;
            if (src && *src)
                s->url = dup_s(src);
            else
            {
                int len = 0, room = 256;
                char *b = malloc(256);
                if (b)
                {
                    b[0] = 0;
                    text_of(ch, &b, &len, &room);
                }
                s->text = b;
            }
        }
        find_scripts(ch);
    }
}

static void free_scripts(void)
{
    for (int i = 0; i < script_count; i++)
    {
        free(scripts[i].url);
        free(scripts[i].text);
    }
    script_count = 0;
    script_fetching = 0;
    for (int i = 0; i < request_count; i++)
    {
        free(requests[i].method);
        free(requests[i].url);
        free(requests[i].body);
    }
    request_count = 0;
}

void dom_stop(void)
{
    if (ctx)
    {
        JS_FreeContext(ctx);
        ctx = 0;
    }
    if (rt)
    {
        JS_FreeRuntime(rt);
        rt = 0;
    }
    free_scripts();
    free_all();
    active = 0;
    dirty = 0;
    navigation_pending = 0;
    title_set = 0;
    timers_wanted = 0;
}

int dom_active(void) { return active; }

int dom_start(const char *html, const char *url)
{
    dom_stop();

    /* Only pages with scripts need all this. */
    const char *p = html;
    int has = 0;
    while ((p = strstr(p, "<script")) || (p && 0))
    {
        has = 1;
        break;
    }
    if (!has)
        for (p = html; (p = strchr(p, '<')); p++)
            if (!strncasecmp(p, "<script", 7))
            {
                has = 1;
                break;
            }
    if (!has)
        return 0;

    strlcpy(page_url, url, sizeof(page_url));
    parse_page(html);
    find_scripts(doc_node);
    if (!script_count)
    {
        free_all();
        return 0;
    }

    rt = JS_NewRuntime();
    if (!rt)
        return 0;
    JS_SetMemoryLimit(rt, 24u << 20);
    JS_SetMaxStackSize(rt, 512 * 1024);
    ctx = JS_NewContext(rt);
    if (!ctx)
    {
        JS_FreeRuntime(rt);
        rt = 0;
        return 0;
    }

    JSValue g = JS_GetGlobalObject(ctx);
    JSValue mx = JS_NewObject(ctx);
    JS_SetPropertyFunctionList(ctx, mx, natives, sizeof(natives) / sizeof(natives[0]));
    JS_SetPropertyStr(ctx, g, "__mx", mx);
    JS_FreeValue(ctx, g);

    JSValue r = JS_Eval(ctx, webdom_prelude, sizeof(webdom_prelude) - 1, "<matrixos>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(r))
        report_exception();
    JS_FreeValue(ctx, r);

    active = 1;
    dirty = 0;
    return 1;
}

const char *dom_next_script_url(void)
{
    if (!active)
        return 0;
    for (int i = 0; i < script_count; i++)
        if (scripts[i].url && !scripts[i].text && !scripts[i].failed)
        {
            script_fetching = i;
            return scripts[i].url;
        }
    return 0;
}

void dom_script_arrived(const char *text, int length)
{
    struct script *s = &scripts[script_fetching];

    if (!active || script_fetching >= script_count)
        return;
    if (length < 0)
        s->failed = 1;
    else
        s->text = dup_n(text, length);
    if (!s->text)
        s->failed = 1;
}

void dom_run_scripts(void)
{
    if (!active)
        return;
    for (int i = 0; i < script_count; i++)
    {
        struct script *s = &scripts[i];
        if (!s->text)
            continue;
        JSValue cur = JS_NewInt32(ctx, s->node);
        call_global("__mx_current", 1, &cur);
        const char *name = s->url ? s->url : "<script>";
        JSValue r = JS_Eval(ctx, s->text, strlen(s->text), name, JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(r))
            report_exception();
        JS_FreeValue(ctx, r);
        run_jobs();
        free(s->text);
        s->text = 0;
        s->failed = 1;              /* done */
    }
    JSValue none = JS_NULL;
    call_global("__mx_current", 1, &none);
    call_global("__mx_ready", 0, 0);
}

static int dispatch(const char *type, int node, int extra)
{
    if (!active)
        return 0;
    JSValue args[3] = { JS_NewString(ctx, type), JS_NewInt32(ctx, node), JS_NewInt32(ctx, extra) };
    JSValue r = call_global("__mx_dispatch", 3, args);
    int prevented = JS_ToBool(ctx, r);
    JS_FreeValue(ctx, r);
    return prevented;
}

int dom_click(int node) { return dispatch("click", node, 0); }
int dom_submit(int form_node) { return dispatch("submit", form_node, 0); }
void dom_input(int node) { dispatch("input", node, 0); }
int dom_key(int node, int key) { return dispatch("keydown", node, key); }

int dom_wants_timer(void) { return active && (timers_wanted || request_count); }

void dom_tick(void)
{
    if (active && timers_wanted)
        call_global("__mx_tick", 0, 0);
}

const char *dom_next_request(int *id, const char **method, const char **body)
{
    if (!active || !request_count)
        return 0;
    *id = requests[0].id;
    *method = requests[0].method;
    *body = requests[0].body;
    return requests[0].url;
}

void dom_request_done(int id, int status, const char *url, const char *type, const char *body, int length)
{
    if (!active)
        return;
    if (request_count && requests[0].id == id)
    {
        free(requests[0].method);
        free(requests[0].url);
        free(requests[0].body);
        memmove(&requests[0], &requests[1], (size_t)(request_count - 1) * sizeof(struct request));
        request_count--;
    }
    JSValue args[5] = { JS_NewInt32(ctx, id), JS_NewInt32(ctx, status), JS_NewString(ctx, url ? url : ""),
                        JS_NewString(ctx, type ? type : ""), JS_NewStringLen(ctx, body ? body : "", (size_t)(length > 0 ? length : 0)) };
    JSValue r = call_global("__mx_response", 5, args);
    JS_FreeValue(ctx, r);
}

const char *dom_take_navigation(void)
{
    if (!navigation_pending)
        return 0;
    navigation_pending = 0;
    return navigation;
}

const char *dom_title(void) { return active && title_set ? doc_title : 0; }
