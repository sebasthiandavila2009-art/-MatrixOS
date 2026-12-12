/*
 * MatrixOS app library: SVG pictures.
 *
 * Draws the common part of SVG: paths (all commands, arcs included), rect,
 * circle, ellipse, line, polyline, polygon, groups, <use>, transforms, fills
 * and strokes (solid colours and linear / radial gradients), opacity, simple
 * <style> sheets (tag, .class and #id rules) and currentColor. Edges are
 * smoothed (4 sub-rows per pixel, exact coverage along each row).
 * Not drawn: text, filters, masks, clip paths, patterns, dashes.
 *
 * Built with the floating point unit on (see the Makefile).
 */
#ifdef HOST_TEST
#include "host_matrix.h"
#else
#include "../matrix.h"
#endif

typedef unsigned char u8;

void *mem_alloc(u32 bytes);
u32 mem_mark(void);
void mem_release(u32 mark);

u32 svg_current_color = 0xFF000000u;   /* what currentColor means (the text colour, on a web page) */

/* ---------- maths (x87) ---------- */

static float fsqrt(float x) { double r; __asm__("fsqrt" : "=t"(r) : "0"((double)x)); return (float)r; }
static float fsin(float x) { double r; __asm__("fsin" : "=t"(r) : "0"((double)x)); return (float)r; }
static float fcos(float x) { double r; __asm__("fcos" : "=t"(r) : "0"((double)x)); return (float)r; }
static float fatan2(float y, float x)
{
    double r;
    __asm__("fpatan" : "=t"(r) : "0"((double)x), "u"((double)y) : "st(1)");
    return (float)r;
}
static float fabsf_(float x) { return x < 0 ? -x : x; }
static int ifloor(float x) { int i = (int)x; return (float)i > x ? i - 1 : i; }
#define PI_F 3.14159265f

/* ---------- small text helpers ---------- */

static int sp(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == ','; }
static char low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

static int same(const char *a, int n, const char *b)
{
    int i = 0;
    for (; i < n && b[i]; i++)
        if (low(a[i]) != low(b[i]))
            return 0;
    return i == n && !b[i];
}

static int begins(const char *a, int n, const char *b)
{
    for (int i = 0; b[i]; i++)
        if (i >= n || low(a[i]) != low(b[i]))
            return 0;
    return 1;
}

/* A number at *p (moves past it). 0 if there isn't one. */
static int num(const char **p, const char *end, float *out)
{
    const char *s = *p;
    while (s < end && sp(*s))
        s++;
    float sign = 1, v = 0;
    int any = 0;
    if (s < end && (*s == '-' || *s == '+'))
    {
        if (*s == '-') sign = -1;
        s++;
    }
    while (s < end && *s >= '0' && *s <= '9')
    {
        v = v * 10 + (float)(*s++ - '0');
        any = 1;
    }
    if (s < end && *s == '.')
    {
        float f = 0.1f;
        s++;
        while (s < end && *s >= '0' && *s <= '9')
        {
            v += (float)(*s++ - '0') * f;
            f *= 0.1f;
            any = 1;
        }
    }
    if (!any)
        return 0;
    if (s < end && (*s == 'e' || *s == 'E') && s + 1 < end &&
        ((s[1] >= '0' && s[1] <= '9') || ((s[1] == '-' || s[1] == '+') && s + 2 < end && s[2] >= '0' && s[2] <= '9')))
    {
        s++;
        int es = 1, e = 0;
        if (*s == '-' || *s == '+') { if (*s == '-') es = -1; s++; }
        while (s < end && *s >= '0' && *s <= '9')
            e = e * 10 + (*s++ - '0');
        if (e > 30) e = 30;
        while (e--)
            v = es > 0 ? v * 10 : v / 10;
    }
    *out = v * sign;
    *p = s;
    return 1;
}

/* A length ("12", "12px", "1.5em", "50%" of `whole`). */
static float length(const char *v, int n, float whole, float fallback)
{
    const char *p = v, *end = v + n;
    float f;
    if (!num(&p, end, &f))
        return fallback;
    if (p < end)
    {
        if (*p == '%') return f * whole / 100;
        if (p + 1 < end)
        {
            if (low(p[0]) == 'e' && low(p[1]) == 'm') return f * 16;
            if (low(p[0]) == 'r' && low(p[1]) == 'e') return f * 16;
            if (low(p[0]) == 'p' && low(p[1]) == 't') return f * 4 / 3;
            if (low(p[0]) == 'm' && low(p[1]) == 'm') return f * 3.7795f;
            if (low(p[0]) == 'c' && low(p[1]) == 'm') return f * 37.795f;
            if (low(p[0]) == 'i' && low(p[1]) == 'n') return f * 96;
        }
    }
    return f;
}

/* ---------- colours ---------- */

static const struct { const char *name; u32 rgb; } named[] = {
    { "black", 0x000000 }, { "white", 0xFFFFFF }, { "red", 0xFF0000 }, { "green", 0x008000 },
    { "blue", 0x0000FF }, { "yellow", 0xFFFF00 }, { "cyan", 0x00FFFF }, { "aqua", 0x00FFFF },
    { "magenta", 0xFF00FF }, { "fuchsia", 0xFF00FF }, { "gray", 0x808080 }, { "grey", 0x808080 },
    { "silver", 0xC0C0C0 }, { "maroon", 0x800000 }, { "olive", 0x808000 }, { "lime", 0x00FF00 },
    { "teal", 0x008080 }, { "navy", 0x000080 }, { "purple", 0x800080 }, { "orange", 0xFFA500 },
    { "pink", 0xFFC0CB }, { "brown", 0xA52A2A }, { "gold", 0xFFD700 }, { "lightgray", 0xD3D3D3 },
    { "lightgrey", 0xD3D3D3 }, { "darkgray", 0xA9A9A9 }, { "darkgrey", 0xA9A9A9 }, { "dimgray", 0x696969 },
    { "whitesmoke", 0xF5F5F5 }, { "gainsboro", 0xDCDCDC }, { "crimson", 0xDC143C }, { "tomato", 0xFF6347 },
    { "coral", 0xFF7F50 }, { "salmon", 0xFA8072 }, { "indigo", 0x4B0082 }, { "violet", 0xEE82EE },
    { "skyblue", 0x87CEEB }, { "steelblue", 0x4682B4 }, { "royalblue", 0x4169E1 }, { "dodgerblue", 0x1E90FF },
    { "darkblue", 0x00008B }, { "darkred", 0x8B0000 }, { "darkgreen", 0x006400 }, { "forestgreen", 0x228B22 },
    { "seagreen", 0x2E8B57 }, { "limegreen", 0x32CD32 }, { "orangered", 0xFF4500 }, { "firebrick", 0xB22222 },
    { "chocolate", 0xD2691E }, { "tan", 0xD2B48C }, { "beige", 0xF5F5DC }, { "ivory", 0xFFFFF0 },
    { "khaki", 0xF0E68C }, { "lavender", 0xE6E6FA }, { "slategray", 0x708090 }, { "slategrey", 0x708090 },
    { "lightblue", 0xADD8E6 }, { "darkorange", 0xFF8C00 }, { "deepskyblue", 0x00BFFF }, { "hotpink", 0xFF69B4 },
    { "lightgreen", 0x90EE90 }, { "darkslategray", 0x2F4F4F }, { "midnightblue", 0x191970 }, { "goldenrod", 0xDAA520 },
};

static int hexv(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : low(c) >= 'a' && low(c) <= 'f' ? low(c) - 'a' + 10 : -1;
}

/* A colour -> 0xAARRGGBB. 0 = none / not understood. */
static int color(const char *v, int n, u32 *out)
{
    while (n && sp(*v)) { v++; n--; }
    while (n && sp(v[n - 1])) n--;
    if (!n)
        return 0;
    if (v[0] == '#')
    {
        int d[8], k = 0;
        for (int i = 1; i < n && k < 8; i++)
        {
            int h = hexv(v[i]);
            if (h < 0) break;
            d[k++] = h;
        }
        if (k == 3 || k == 4)
        {
            *out = (u32)(k == 4 ? d[3] * 17 : 255) << 24 | (u32)(d[0] * 17) << 16 | (u32)(d[1] * 17) << 8 | (u32)(d[2] * 17);
            return 1;
        }
        if (k == 6 || k == 8)
        {
            *out = (u32)(k == 8 ? d[6] * 16 + d[7] : 255) << 24 | (u32)(d[0] * 16 + d[1]) << 16 |
                   (u32)(d[2] * 16 + d[3]) << 8 | (u32)(d[4] * 16 + d[5]);
            return 1;
        }
        return 0;
    }
    if (begins(v, n, "rgb"))
    {
        const char *p = v, *end = v + n;
        while (p < end && *p != '(') p++;
        p++;
        float c[4] = { 0, 0, 0, 1 };
        for (int i = 0; i < 4; i++)
        {
            while (p < end && (sp(*p) || *p == '/')) p++;
            if (!num(&p, end, &c[i])) break;
            if (p < end && *p == '%') { c[i] = i < 3 ? c[i] * 2.55f : c[i] / 100; p++; }
        }
        u32 r = 0;
        for (int i = 0; i < 3; i++)
        {
            int x = (int)(c[i] + 0.5f);
            r = r << 8 | (u32)(x < 0 ? 0 : x > 255 ? 255 : x);
        }
        int a = (int)(c[3] * 255 + 0.5f);
        *out = (u32)(a < 0 ? 0 : a > 255 ? 255 : a) << 24 | r;
        return 1;
    }
    if (same(v, n, "currentcolor"))
    {
        *out = svg_current_color;
        return 1;
    }
    if (same(v, n, "transparent"))
    {
        *out = 0;
        return 1;
    }
    for (unsigned int i = 0; i < sizeof(named) / sizeof(named[0]); i++)
        if (same(v, n, named[i].name))
        {
            *out = 0xFF000000u | named[i].rgb;
            return 1;
        }
    return 0;
}

/* ---------- the document ---------- */

struct doc
{
    const char *text, *end;
    float vw, vh;                       /* viewBox size (for percentages) */
    /* ids: where each element starts */
    int nid;
    const char *id_at[256];
    const char *id_name[256];
    int id_len[256];
    /* <style> rules */
    int nrule;
    struct { const char *sel; int sel_len; const char *decl; int decl_len; } rule[128];
    u32 *out;
    int w, h;
    float *cov;
    int depth;
};

struct mat { float a, b, c, d, e, f; };   /* x' = a x + c y + e, y' = b x + d y + f */

static struct mat mul(struct mat m, struct mat n)    /* m then n applied after: m * n (n inner) */
{
    struct mat r;
    r.a = m.a * n.a + m.c * n.b;
    r.b = m.b * n.a + m.d * n.b;
    r.c = m.a * n.c + m.c * n.d;
    r.d = m.b * n.c + m.d * n.d;
    r.e = m.a * n.e + m.c * n.f + m.e;
    r.f = m.b * n.e + m.d * n.f + m.f;
    return r;
}

static struct mat ident(void) { struct mat m = { 1, 0, 0, 1, 0, 0 }; return m; }

static struct mat parse_transform(const char *v, int n)
{
    struct mat m = ident();
    const char *p = v, *end = v + n;
    while (p < end)
    {
        while (p < end && (sp(*p))) p++;
        const char *name = p;
        while (p < end && *p != '(') p++;
        int nl = (int)(p - name);
        while (nl && sp(name[nl - 1])) nl--;
        if (p >= end) break;
        p++;
        float a[6];
        int k = 0;
        while (k < 6 && num(&p, end, &a[k])) k++;
        while (p < end && *p != ')') p++;
        p++;
        struct mat t = ident();
        if (same(name, nl, "matrix") && k == 6) { t.a = a[0]; t.b = a[1]; t.c = a[2]; t.d = a[3]; t.e = a[4]; t.f = a[5]; }
        else if (same(name, nl, "translate") && k >= 1) { t.e = a[0]; t.f = k > 1 ? a[1] : 0; }
        else if (same(name, nl, "scale") && k >= 1) { t.a = a[0]; t.d = k > 1 ? a[1] : a[0]; }
        else if (same(name, nl, "rotate") && k >= 1)
        {
            float r = a[0] * PI_F / 180, cs = fcos(r), sn = fsin(r);
            t.a = cs; t.b = sn; t.c = -sn; t.d = cs;
            if (k >= 3)
            {
                struct mat t1 = ident(), t2 = ident();
                t1.e = a[1]; t1.f = a[2];
                t2.e = -a[1]; t2.f = -a[2];
                t = mul(mul(t1, t), t2);
            }
        }
        else if (same(name, nl, "skewx") && k >= 1) { float r = a[0] * PI_F / 180; t.c = fsin(r) / fcos(r); }
        else if (same(name, nl, "skewy") && k >= 1) { float r = a[0] * PI_F / 180; t.b = fsin(r) / fcos(r); }
        m = mul(m, t);
    }
    return m;
}

/* An attribute of the tag [t, te): its value. */
static int attr(const char *t, const char *te, const char *name, const char **v, int *vl)
{
    int nl = 0;
    while (name[nl]) nl++;
    const char *p = t;
    while (p < te && !sp(*p) && *p != '>' && *p != '/') p++;     /* past the tag name */
    while (p < te)
    {
        while (p < te && (sp(*p) || *p == '/')) p++;
        const char *an = p;
        while (p < te && !sp(*p) && *p != '=' && *p != '>' && *p != '/') p++;
        int al = (int)(p - an);
        while (p < te && sp(*p)) p++;
        if (p >= te || *p != '=')
        {
            if (al == 0) p++;
            continue;
        }
        p++;
        while (p < te && sp(*p)) p++;
        const char *vs;
        int len;
        if (p < te && (*p == '"' || *p == '\''))
        {
            char q = *p++;
            vs = p;
            while (p < te && *p != q) p++;
            len = (int)(p - vs);
            p++;
        }
        else
        {
            vs = p;
            while (p < te && !sp(*p) && *p != '>') p++;
            len = (int)(p - vs);
        }
        /* "xlink:href" matches "href" too */
        int match = al == nl && same(an, al, name);
        if (!match && al > nl && an[al - nl - 1] == ':' && same(an + al - nl, nl, name))
            match = 1;
        if (match)
        {
            *v = vs;
            *vl = len;
            return 1;
        }
    }
    return 0;
}

/* A property in "a: b; c: d". */
static int decl(const char *s, int n, const char *name, const char **v, int *vl)
{
    const char *p = s, *end = s + n;
    while (p < end)
    {
        while (p < end && (sp(*p) || *p == ';')) p++;
        const char *pn = p;
        while (p < end && *p != ':' && *p != ';') p++;
        int pl = (int)(p - pn);
        while (pl && sp(pn[pl - 1])) pl--;
        if (p >= end || *p != ':') continue;
        p++;
        while (p < end && sp(*p) && *p != ',') p++;
        const char *vs = p;
        while (p < end && *p != ';') p++;
        int len = (int)(p - vs);
        while (len && sp(vs[len - 1])) len--;
        for (int k = 0; k + 9 < len; k++)
            if (vs[k] == '!' && begins(vs + k, len - k, "!important")) { len = k; while (len && sp(vs[len - 1])) len--; break; }
        if (same(pn, pl, name))
        {
            *v = vs;
            *vl = len;
            return 1;
        }
    }
    return 0;
}

/* Does a simple selector ("path", ".a", "#b", "path.a") match the element? */
static int sel_match(const char *s, int n, const char *tag, int tl, const char *cls, int cl, const char *id, int il)
{
    while (n && sp(*s)) { s++; n--; }
    while (n && sp(s[n - 1])) n--;
    if (!n) return 0;
    for (int i = 0; i < n; i++)
        if (s[i] == ' ' || s[i] == '>' || s[i] == ':' || s[i] == '[')
            return 0;                   /* only simple ones */
    int i = 0;
    int k = 0;
    while (k < n && s[k] != '.' && s[k] != '#') k++;
    if (k > 0 && !(k == 1 && s[0] == '*'))
    {
        /* a tag name */
        int ok = k == tl;
        for (int j = 0; ok && j < k; j++)
            if (low(s[j]) != low(tag[j])) ok = 0;
        if (!ok) return 0;
    }
    i = k;
    while (i < n)
    {
        char kind = s[i++];
        int st = i;
        while (i < n && s[i] != '.' && s[i] != '#') i++;
        int len = i - st;
        if (kind == '#')
        {
            if (len != il) return 0;
            for (int j = 0; j < len; j++) if (s[st + j] != id[j]) return 0;
        }
        else
        {
            /* one of the classes */
            int found = 0;
            for (int c = 0; c < cl && !found;)
            {
                while (c < cl && sp(cls[c])) c++;
                int cs = c;
                while (c < cl && !sp(cls[c])) c++;
                if (c - cs == len)
                {
                    int ok = 1;
                    for (int j = 0; j < len; j++) if (cls[cs + j] != s[st + j]) ok = 0;
                    found = ok;
                }
            }
            if (!found) return 0;
        }
    }
    return 1;
}

/* A property of the element: style="" first, then <style> rules, then the attribute. */
static int prop(struct doc *d, const char *t, const char *te, const char *name, const char **v, int *vl)
{
    const char *st;
    int sl;
    if (attr(t, te, "style", &st, &sl) && decl(st, sl, name, v, vl))
        return 1;
    if (d->nrule)
    {
        const char *cls = 0, *id = 0;
        int cl = 0, il = 0, tl = 0;
        attr(t, te, "class", &cls, &cl);
        attr(t, te, "id", &id, &il);
        while (t + tl < te && !sp(t[tl]) && t[tl] != '>' && t[tl] != '/') tl++;
        int found = 0;
        for (int r = 0; r < d->nrule; r++)
        {
            /* "a, b" */
            const char *s = d->rule[r].sel;
            int n = d->rule[r].sel_len, k0 = 0;
            for (int k = 0; k <= n; k++)
                if (k == n || s[k] == ',')
                {
                    if (sel_match(s + k0, k - k0, t, tl, cls, cl, id, il) &&
                        decl(d->rule[r].decl, d->rule[r].decl_len, name, v, vl))
                        found = 1;      /* later rules win */
                    k0 = k + 1;
                }
        }
        if (found)
            return 1;
    }
    return attr(t, te, name, v, vl);
}

/* ---------- drawing ---------- */

struct paint
{
    int kind;               /* 0 none, 1 colour, 2 linear, 3 radial */
    u32 color;
    u32 lut[256];
    struct mat inv;         /* screen -> gradient space */
    float x1, y1, x2, y2, r;
};

struct edge { float x0, y0, x1, y1; int dir; };

/* Points of the current shape (in screen pixels), in contours. */
#define MAX_PTS 60000
#define MAX_CONT 4000
static float *px, *py;
static int npts, ncont, cont_start[MAX_CONT], cont_closed[MAX_CONT];
static float bb_x0, bb_y0, bb_x1, bb_y1;      /* bounding box in user units (for gradients) */

static void bbox_add(float x, float y)
{
    if (x < bb_x0) bb_x0 = x;
    if (y < bb_y0) bb_y0 = y;
    if (x > bb_x1) bb_x1 = x;
    if (y > bb_y1) bb_y1 = y;
}

static struct mat cur_m;

static void move_to(float x, float y)
{
    if (ncont > 0 && cont_start[ncont - 1] == npts)
        ncont--;                        /* an empty contour */
    if (ncont >= MAX_CONT || npts >= MAX_PTS)
        return;
    cont_start[ncont] = npts;
    cont_closed[ncont] = 0;
    ncont++;
    bbox_add(x, y);
    px[npts] = cur_m.a * x + cur_m.c * y + cur_m.e;
    py[npts] = cur_m.b * x + cur_m.d * y + cur_m.f;
    npts++;
}

static void line_to(float x, float y)
{
    if (!ncont)
        move_to(x, y);
    if (npts >= MAX_PTS)
        return;
    bbox_add(x, y);
    px[npts] = cur_m.a * x + cur_m.c * y + cur_m.e;
    py[npts] = cur_m.b * x + cur_m.d * y + cur_m.f;
    npts++;
}

static void close_path(void)
{
    if (ncont)
        cont_closed[ncont - 1] = 1;
}

static float scale_of(struct mat m)
{
    float det = fabsf_(m.a * m.d - m.b * m.c);
    return fsqrt(det);
}

static int segs_for(float len_user)
{
    int n = (int)(len_user * scale_of(cur_m) / 3);
    return n < 4 ? 4 : n > 80 ? 80 : n;
}

static void cubic(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3)
{
    float len = fsqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0)) + fsqrt((x2 - x1) * (x2 - x1) + (y2 - y1) * (y2 - y1)) +
                fsqrt((x3 - x2) * (x3 - x2) + (y3 - y2) * (y3 - y2));
    int n = segs_for(len);
    for (int i = 1; i <= n; i++)
    {
        float t = (float)i / (float)n, u = 1 - t;
        float a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, e = t * t * t;
        line_to(a * x0 + b * x1 + c * x2 + e * x3, a * y0 + b * y1 + c * y2 + e * y3);
    }
}

static void quad(float x0, float y0, float x1, float y1, float x2, float y2)
{
    float len = fsqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0)) + fsqrt((x2 - x1) * (x2 - x1) + (y2 - y1) * (y2 - y1));
    int n = segs_for(len);
    for (int i = 1; i <= n; i++)
    {
        float t = (float)i / (float)n, u = 1 - t;
        line_to(u * u * x0 + 2 * u * t * x1 + t * t * x2, u * u * y0 + 2 * u * t * y1 + t * t * y2);
    }
}

static void ellipse_arc(float cx, float cy, float rx, float ry, float rot, float a0, float da)
{
    float cs = fcos(rot), sn = fsin(rot);
    float r = rx > ry ? rx : ry;
    int n = segs_for(r * fabsf_(da));
    for (int i = 1; i <= n; i++)
    {
        float a = a0 + da * (float)i / (float)n;
        float ex = rx * fcos(a), ey = ry * fsin(a);
        line_to(cx + cs * ex - sn * ey, cy + sn * ex + cs * ey);
    }
}

/* SVG arc (endpoint form) from (x1, y1). */
static void arc_to(float x1, float y1, float rx, float ry, float angle, int large, int sweep, float x2, float y2)
{
    if (rx == 0 || ry == 0 || (x1 == x2 && y1 == y2))
    {
        line_to(x2, y2);
        return;
    }
    rx = fabsf_(rx);
    ry = fabsf_(ry);
    float phi = angle * PI_F / 180, cs = fcos(phi), sn = fsin(phi);
    float dx = (x1 - x2) / 2, dy = (y1 - y2) / 2;
    float x1p = cs * dx + sn * dy, y1p = -sn * dx + cs * dy;
    float lam = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
    if (lam > 1)
    {
        float s = fsqrt(lam);
        rx *= s;
        ry *= s;
    }
    float num_ = rx * rx * ry * ry - rx * rx * y1p * y1p - ry * ry * x1p * x1p;
    float den = rx * rx * y1p * y1p + ry * ry * x1p * x1p;
    float co = den > 0 && num_ > 0 ? fsqrt(num_ / den) : 0;
    if (large == sweep)
        co = -co;
    float cxp = co * rx * y1p / ry, cyp = -co * ry * x1p / rx;
    float cx = cs * cxp - sn * cyp + (x1 + x2) / 2, cy = sn * cxp + cs * cyp + (y1 + y2) / 2;
    float a0 = fatan2((y1p - cyp) / ry, (x1p - cxp) / rx);
    float a1 = fatan2((-y1p - cyp) / ry, (-x1p - cxp) / rx);
    float da = a1 - a0;
    if (sweep && da < 0) da += 2 * PI_F;
    if (!sweep && da > 0) da -= 2 * PI_F;
    ellipse_arc(cx, cy, rx, ry, phi, a0, da);
}

static void path_data(const char *s, int n)
{
    const char *p = s, *end = s + n;
    float cx = 0, cy = 0, sx = 0, sy = 0, lcx = 0, lcy = 0;   /* current, subpath start, last control */
    char cmd = 0, prev = 0;
    while (p < end)
    {
        while (p < end && sp(*p)) p++;
        if (p >= end) break;
        char c = *p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))
        {
            cmd = c;
            p++;
            if (cmd == 'Z' || cmd == 'z')
            {
                close_path();
                cx = sx;
                cy = sy;
                prev = 'Z';
                /* a following command (not M) starts at the subpath start */
                continue;
            }
        }
        else if (!cmd)
            return;
        int rel = cmd >= 'a';
        char up = (char)(rel ? cmd - 32 : cmd);
        float a[7];
        int need = up == 'M' || up == 'L' || up == 'T' ? 2 : up == 'H' || up == 'V' ? 1 : up == 'S' || up == 'Q' ? 4 :
                   up == 'C' ? 6 : up == 'A' ? 7 : 0;
        if (!need)
            return;
        int k = 0;
        for (; k < need; k++)
        {
            if (up == 'A' && (k == 3 || k == 4))
            {
                /* flags: single characters, maybe without separators */
                while (p < end && sp(*p)) p++;
                if (p < end && (*p == '0' || *p == '1')) { a[k] = (float)(*p - '0'); p++; continue; }
                break;
            }
            if (!num(&p, end, &a[k]))
                break;
        }
        if (k < need)
            return;
        if (prev == 'Z' && up != 'M' && ncont && cont_closed[ncont - 1])
            move_to(cx, cy);
        float ox = rel ? cx : 0, oy = rel ? cy : 0;
        switch (up)
        {
        case 'M':
            cx = a[0] + ox; cy = a[1] + oy;
            move_to(cx, cy);
            sx = cx; sy = cy;
            cmd = rel ? 'l' : 'L';      /* more pairs: lines */
            break;
        case 'L': cx = a[0] + ox; cy = a[1] + oy; line_to(cx, cy); break;
        case 'H': cx = a[0] + ox; line_to(cx, cy); break;
        case 'V': cy = a[0] + (rel ? cy : 0); line_to(cx, cy); break;
        case 'C':
            cubic(cx, cy, a[0] + ox, a[1] + oy, a[2] + ox, a[3] + oy, a[4] + ox, a[5] + oy);
            lcx = a[2] + ox; lcy = a[3] + oy;
            cx = a[4] + ox; cy = a[5] + oy;
            break;
        case 'S':
        {
            float c1x = cx, c1y = cy;
            if (prev == 'C' || prev == 'S') { c1x = 2 * cx - lcx; c1y = 2 * cy - lcy; }
            cubic(cx, cy, c1x, c1y, a[0] + ox, a[1] + oy, a[2] + ox, a[3] + oy);
            lcx = a[0] + ox; lcy = a[1] + oy;
            cx = a[2] + ox; cy = a[3] + oy;
            break;
        }
        case 'Q':
            quad(cx, cy, a[0] + ox, a[1] + oy, a[2] + ox, a[3] + oy);
            lcx = a[0] + ox; lcy = a[1] + oy;
            cx = a[2] + ox; cy = a[3] + oy;
            break;
        case 'T':
        {
            float c1x = cx, c1y = cy;
            if (prev == 'Q' || prev == 'T') { c1x = 2 * cx - lcx; c1y = 2 * cy - lcy; }
            quad(cx, cy, c1x, c1y, a[0] + ox, a[1] + oy);
            lcx = c1x; lcy = c1y;
            cx = a[0] + ox; cy = a[1] + oy;
            break;
        }
        case 'A':
            arc_to(cx, cy, a[0], a[1], a[2], a[3] != 0, a[4] != 0, a[5] + ox, a[6] + oy);
            cx = a[5] + ox; cy = a[6] + oy;
            break;
        }
        prev = up;
    }
}

/* ---- filling ---- */

static struct edge *edges;
static int nedge, max_edge;

static void add_edge(float x0, float y0, float x1, float y1)
{
    if (y0 == y1 || nedge >= max_edge)
        return;
    struct edge *e = &edges[nedge++];
    if (y0 < y1) { e->x0 = x0; e->y0 = y0; e->x1 = x1; e->y1 = y1; e->dir = 1; }
    else { e->x0 = x1; e->y0 = y1; e->x1 = x0; e->y1 = y0; e->dir = -1; }
}

static void edges_from_points(void)
{
    nedge = 0;
    for (int c = 0; c < ncont; c++)
    {
        int s = cont_start[c], e = c + 1 < ncont ? cont_start[c + 1] : npts;
        if (e - s < 2) continue;
        for (int i = s; i < e - 1; i++)
            add_edge(px[i], py[i], px[i + 1], py[i + 1]);
        add_edge(px[e - 1], py[e - 1], px[s], py[s]);      /* fills always close */
    }
}

static u32 blend(u32 dst, u32 src, int a)   /* src colour (its own alpha ignored), a 0..255 */
{
    if (a <= 0) return dst;
    int da = (int)(dst >> 24);
    if (a >= 255 || !da) return ((u32)a << 24) | (src & 0xFFFFFF);
    int oa = a + da * (255 - a) / 255;
    u32 r = 0;
    for (int sh = 0; sh < 24; sh += 8)
    {
        int s = (int)(src >> sh) & 255, d = (int)(dst >> sh) & 255;
        int v = (s * a + d * da * (255 - a) / 255) / (oa ? oa : 1);
        r |= (u32)(v > 255 ? 255 : v) << sh;
    }
    return ((u32)oa << 24) | r;
}

static u32 paint_at(const struct paint *pt, float x, float y)
{
    if (pt->kind == 1)
        return pt->color;
    float gx = pt->inv.a * x + pt->inv.c * y + pt->inv.e, gy = pt->inv.b * x + pt->inv.d * y + pt->inv.f;
    float t;
    if (pt->kind == 2)
    {
        float dx = pt->x2 - pt->x1, dy = pt->y2 - pt->y1, l2 = dx * dx + dy * dy;
        t = l2 > 0 ? ((gx - pt->x1) * dx + (gy - pt->y1) * dy) / l2 : 0;
    }
    else
    {
        float dx = gx - pt->x1, dy = gy - pt->y1;
        t = pt->r > 0 ? fsqrt(dx * dx + dy * dy) / pt->r : 0;
    }
    int i = (int)(t * 255 + 0.5f);
    return pt->lut[i < 0 ? 0 : i > 255 ? 255 : i];
}

static void fill_shape(struct doc *d, int evenodd, const struct paint *pt, float opacity)
{
    if (!pt->kind || opacity <= 0)
        return;
    edges_from_points();
    if (!nedge)
        return;

    float ymin = 1e9f, ymax = -1e9f;
    for (int i = 0; i < nedge; i++)
    {
        if (edges[i].y0 < ymin) ymin = edges[i].y0;
        if (edges[i].y1 > ymax) ymax = edges[i].y1;
    }
    if (!(ymin > -1e7f)) ymin = -1e7f;
    if (!(ymax < 1e7f)) ymax = 1e7f;
    int r0 = ifloor(ymin), r1 = ifloor(ymax);
    if (r0 < 0) r0 = 0;
    if (r1 >= d->h) r1 = d->h - 1;

    /* Edges sorted by top (insertion sort of indexes would be slow for big paths: shell sort). */
    for (int gap = nedge / 2; gap > 0; gap /= 2)
        for (int i = gap; i < nedge; i++)
        {
            struct edge t = edges[i];
            int j = i;
            while (j >= gap && edges[j - gap].y0 > t.y0) { edges[j] = edges[j - gap]; j -= gap; }
            edges[j] = t;
        }

    u32 mark = mem_mark();
    int *active = mem_alloc((u32)nedge * 4);
    float *xs = mem_alloc((u32)nedge * 4);
    int *ds = mem_alloc((u32)nedge * 4);
    if (!active || !xs || !ds)
    {
        mem_release(mark);
        return;
    }
    int nact = 0, next = 0;
    float *cov = d->cov;
    int w = d->w;

    for (int row = r0; row <= r1; row++)
    {
        int minx = w, maxx = -1;
        for (int sub = 0; sub < 4; sub++)
        {
            float y = (float)row + 0.125f + 0.25f * (float)sub;
            while (next < nedge && edges[next].y0 <= y)
                active[nact++] = next++;
            int n = 0;
            for (int i = 0; i < nact;)
            {
                struct edge *e = &edges[active[i]];
                if (e->y1 <= y)
                {
                    active[i] = active[--nact];
                    continue;
                }
                if (e->y0 <= y)
                {
                    xs[n] = e->x0 + (y - e->y0) * (e->x1 - e->x0) / (e->y1 - e->y0);
                    ds[n] = e->dir;
                    n++;
                }
                i++;
            }
            /* sort crossings */
            for (int i = 1; i < n; i++)
            {
                float x = xs[i];
                int dd = ds[i], j = i;
                while (j > 0 && xs[j - 1] > x) { xs[j] = xs[j - 1]; ds[j] = ds[j - 1]; j--; }
                xs[j] = x;
                ds[j] = dd;
            }
            int wind = 0;
            for (int i = 0; i + 1 < n; i++)
            {
                wind += ds[i];
                int inside = evenodd ? (wind & 1) : wind != 0;
                if (!inside) continue;
                float xa = xs[i], xb = xs[i + 1];
                if (!(xa >= 0)) xa = 0;                 /* (NaN too) */
                if (!(xb <= (float)w)) xb = (float)w;
                if (xb <= xa) continue;
                int ia = ifloor(xa), ib = ifloor(xb);
                if (ia < minx) minx = ia;
                if (ib > maxx) maxx = ib;
                if (ia == ib)
                    cov[ia] += (xb - xa) * 0.25f;
                else
                {
                    cov[ia] += ((float)(ia + 1) - xa) * 0.25f;
                    for (int x = ia + 1; x < ib; x++) cov[x] += 0.25f;
                    if (ib < w) cov[ib] += (xb - (float)ib) * 0.25f;
                }
            }
        }
        if (maxx >= w) maxx = w - 1;
        u32 *o = d->out + row * w;
        for (int x = minx; x <= maxx; x++)
        {
            float c = cov[x];
            cov[x] = 0;
            if (c <= 0.002f) continue;
            if (c > 1) c = 1;
            u32 col = paint_at(pt, (float)x + 0.5f, (float)row + 0.5f);
            int a = (int)((float)(col >> 24) * c * opacity + 0.5f);
            o[x] = blend(o[x], col, a);
        }
    }
    mem_release(mark);
}

/* ---- strokes: turned into filled shapes ---- */

static float *spx, *spy;
static int snpts, sncont, scont[MAX_CONT];

static void s_poly(const float *xs, const float *ys, int n)
{
    if (sncont >= MAX_CONT || snpts + n > MAX_PTS) return;
    /* all clockwise (for the nonzero rule to join them) */
    float area = 0;
    for (int i = 0; i < n; i++)
    {
        int j = (i + 1) % n;
        area += xs[i] * ys[j] - xs[j] * ys[i];
    }
    scont[sncont++] = snpts;
    for (int i = 0; i < n; i++)
    {
        int k = area < 0 ? n - 1 - i : i;
        spx[snpts] = xs[k];
        spy[snpts] = ys[k];
        snpts++;
    }
}

static void s_circle(float cx, float cy, float r)
{
    float xs[48], ys[48];
    int n = (int)(r * 2);
    if (n < 8) n = 8;
    if (n > 48) n = 48;
    for (int i = 0; i < n; i++)
    {
        float a = 2 * PI_F * (float)i / (float)n;
        xs[i] = cx + r * fcos(a);
        ys[i] = cy + r * fsin(a);
    }
    s_poly(xs, ys, n);
}

static void stroke(struct doc *d, const struct paint *pt, float width, float opacity, int cap, int join)
{
    if (!pt->kind || width <= 0)
        return;
    float hw = width / 2;
    if (width < 1)
    {
        opacity *= width;               /* hairline: thinner looks fainter */
        hw = 0.5f;
    }
    snpts = sncont = 0;
    for (int c = 0; c < ncont; c++)
    {
        int s = cont_start[c], e = c + 1 < ncont ? cont_start[c + 1] : npts;
        int closed = cont_closed[c];
        /* drop repeated points */
        int n = e - s;
        if (n < 2)
        {
            if (n == 1 && cap == 1) s_circle(px[s], py[s], hw);
            continue;
        }
        int segs = closed ? n : n - 1;
        for (int i = 0; i < segs; i++)
        {
            int a = s + i, b = s + (i + 1) % n;
            float dx = px[b] - px[a], dy = py[b] - py[a], l = fsqrt(dx * dx + dy * dy);
            if (l < 1e-4f) continue;
            float nx = -dy / l * hw, ny = dx / l * hw;
            float x0 = px[a], y0 = py[a], x1 = px[b], y1 = py[b];
            if (cap == 2 && !closed)
            {
                if (i == 0) { x0 -= dx / l * hw; y0 -= dy / l * hw; }
                if (i == segs - 1) { x1 += dx / l * hw; y1 += dy / l * hw; }
            }
            float qx[4] = { x0 + nx, x1 + nx, x1 - nx, x0 - nx }, qy[4] = { y0 + ny, y1 + ny, y1 - ny, y0 - ny };
            s_poly(qx, qy, 4);

            /* the join at b */
            if (i < segs - 1 || closed)
            {
                int cidx = s + (i + 2) % n;
                float ex = px[cidx] - px[b], ey = py[cidx] - py[b], el = fsqrt(ex * ex + ey * ey);
                if (el < 1e-4f || hw < 0.75f) continue;
                if (join == 1)
                    s_circle(px[b], py[b], hw);
                else
                {
                    float mx2 = -ey / el * hw, my2 = ex / el * hw;
                    float cross = dx * ey - dy * ex;
                    float sgn = cross > 0 ? -1.0f : 1.0f;       /* the outer side */
                    float ax = px[b] + nx * sgn, ay = py[b] + ny * sgn, bx = px[b] + mx2 * sgn, by = py[b] + my2 * sgn;
                    float cosang = (dx * ex + dy * ey) / (l * el);
                    float half = fsqrt((1 + cosang) / 2);       /* cos of half the turn */
                    if (join == 0 && half > 0.25f)
                    {
                        /* miter tip */
                        float tx = (nx + mx2) * sgn, ty = (ny + my2) * sgn, tl = fsqrt(tx * tx + ty * ty);
                        if (tl > 1e-4f)
                        {
                            float m = hw / half;
                            float mxp = px[b] + tx / tl * m, myp = py[b] + ty / tl * m;
                            float jx[4] = { px[b], ax, mxp, bx }, jy[4] = { py[b], ay, myp, by };
                            s_poly(jx, jy, 4);
                            continue;
                        }
                    }
                    float jx[3] = { px[b], ax, bx }, jy[3] = { py[b], ay, by };
                    s_poly(jx, jy, 3);
                }
            }
        }
        if (!closed && cap == 1)
        {
            s_circle(px[s], py[s], hw);
            s_circle(px[e - 1], py[e - 1], hw);
        }
    }

    /* Fill the stroke shapes (nonzero), using the point arrays for them. */
    float *opx = px, *opy = py;
    int onpts = npts, oncont = ncont;
    int ocs[1];
    (void)ocs;
    px = spx; py = spy; npts = snpts; ncont = sncont;
    static int saved_start[MAX_CONT], saved_closed[MAX_CONT];
    for (int i = 0; i < oncont; i++) { saved_start[i] = cont_start[i]; saved_closed[i] = cont_closed[i]; }
    for (int i = 0; i < sncont; i++) { cont_start[i] = scont[i]; cont_closed[i] = 1; }
    fill_shape(d, 0, pt, opacity);
    px = opx; py = opy; npts = onpts; ncont = oncont;
    for (int i = 0; i < oncont; i++) { cont_start[i] = saved_start[i]; cont_closed[i] = saved_closed[i]; }
}

/* ---------- elements ---------- */

struct style
{
    u32 fill, stroke;           /* 0 = none */
    const char *fill_url, *stroke_url;
    int fill_url_len, stroke_url_len;
    float stroke_w, opacity, fill_op, stroke_op;
    int evenodd, cap, join;
};

/* The element with this id: where its tag starts. */
static const char *find_id(struct doc *d, const char *id, int n)
{
    if (n && id[0] == '#') { id++; n--; }
    for (int i = 0; i < d->nid; i++)
        if (d->id_len[i] == n)
        {
            int ok = 1;
            for (int k = 0; k < n; k++) if (d->id_name[i][k] != id[k]) ok = 0;
            if (ok) return d->id_at[i];
        }
    return 0;
}

static const char *tag_end(const char *p, const char *end)
{
    char q = 0;
    while (p < end)
    {
        if (q) { if (*p == q) q = 0; }
        else if (*p == '"' || *p == '\'') q = *p;
        else if (*p == '>') return p;
        p++;
    }
    return end;
}

/* Gradient stops from a gradient element (following href for the stops if it has none). */
static int gradient_stops(struct doc *d, const char *g, float *off, u32 *col, int max, int depth)
{
    const char *ge = tag_end(g, d->end);
    int n = 0;
    if (ge[-1] != '/')
    {
        const char *p = ge + 1;
        while (p < d->end && n < max)
        {
            while (p < d->end && *p != '<') p++;
            if (p + 1 >= d->end || p[1] == '/') break;
            const char *t = p + 1, *te = tag_end(t, d->end);
            if (begins(t, (int)(te - t), "stop"))
            {
                const char *v; int vl;
                float o = 0;
                if (prop(d, t, te, "offset", &v, &vl))
                {
                    o = length(v, vl, 1, 0);
                    int pc = 0;
                    for (int k = 0; k < vl; k++) if (v[k] == '%') pc = 1;
                    if (!pc) { const char *q = v; float f; if (num(&q, v + vl, &f)) o = f; }
                }
                if (o < 0) o = 0;
                if (o > 1) o = 1;
                if (n && o < off[n - 1]) o = off[n - 1];
                u32 c = 0xFF000000u;
                if (prop(d, t, te, "stop-color", &v, &vl)) color(v, vl, &c);
                if (prop(d, t, te, "stop-opacity", &v, &vl))
                {
                    const char *q = v; float f;
                    if (num(&q, v + vl, &f)) c = ((u32)((float)(c >> 24) * (f < 0 ? 0 : f > 1 ? 1 : f)) << 24) | (c & 0xFFFFFF);
                }
                off[n] = o;
                col[n] = c;
                n++;
            }
            p = te + 1;
        }
    }
    if (!n && depth < 4)
    {
        const char *v; int vl;
        if (attr(g, ge, "href", &v, &vl))
        {
            const char *o = find_id(d, v, vl);
            if (o) return gradient_stops(d, o, off, col, max, depth + 1);
        }
    }
    return n;
}

static float gattr(struct doc *d, const char *g, const char *ge, const char *name, float fallback, int obb, float whole)
{
    const char *v; int vl;
    if (!attr(g, ge, name, &v, &vl))
    {
        /* inherited from the gradient it points at */
        if (attr(g, ge, "href", &v, &vl))
        {
            const char *o = find_id(d, v, vl);
            if (o && o != g)
            {
                const char *oe = tag_end(o, d->end);
                if (attr(o, oe, name, &v, &vl))
                    goto have;
            }
        }
        return fallback;
    }
have:
    if (obb)
    {
        for (int k = 0; k < vl; k++)
            if (v[k] == '%')
                return length(v, vl, 1, fallback);
        const char *q = v; float f;
        return num(&q, v + vl, &f) ? f : fallback;
    }
    return length(v, vl, whole, fallback);
}

static int invert(struct mat m, struct mat *out)
{
    float det = m.a * m.d - m.b * m.c;
    if (fabsf_(det) < 1e-12f) return 0;
    out->a = m.d / det;
    out->b = -m.b / det;
    out->c = -m.c / det;
    out->d = m.a / det;
    out->e = -(out->a * m.e + out->c * m.f);
    out->f = -(out->b * m.e + out->d * m.f);
    return 1;
}

static void make_paint(struct doc *d, struct paint *pt, u32 c, const char *url, int url_len, float op)
{
    pt->kind = 0;
    if (url)
    {
        const char *g = find_id(d, url, url_len);
        if (g)
        {
            const char *ge = tag_end(g, d->end);
            int radial = begins(g, (int)(ge - g), "radialgradient");
            float off[16];
            u32 col[16];
            int n = gradient_stops(d, g, off, col, 16, 0);
            if (n == 1) { c = col[0]; goto solid; }
            if (n >= 2)
            {
                const char *v; int vl;
                int obb = !(attr(g, ge, "gradientUnits", &v, &vl) && begins(v, vl, "userSpaceOnUse"));
                struct mat gm = cur_m;
                if (obb)
                {
                    float bw = bb_x1 - bb_x0, bh = bb_y1 - bb_y0;
                    if (bw <= 0 || bh <= 0) { c = col[n - 1]; goto solid; }
                    struct mat bm = { bw, 0, 0, bh, bb_x0, bb_y0 };
                    gm = mul(gm, bm);
                }
                if (attr(g, ge, "gradientTransform", &v, &vl))
                    gm = mul(gm, parse_transform(v, vl));
                if (!invert(gm, &pt->inv)) { c = col[n - 1]; goto solid; }
                if (radial)
                {
                    pt->kind = 3;
                    pt->x1 = gattr(d, g, ge, "cx", obb ? 0.5f : d->vw / 2, obb, d->vw);
                    pt->y1 = gattr(d, g, ge, "cy", obb ? 0.5f : d->vh / 2, obb, d->vh);
                    pt->r = gattr(d, g, ge, "r", obb ? 0.5f : d->vw / 2, obb, d->vw);
                }
                else
                {
                    pt->kind = 2;
                    pt->x1 = gattr(d, g, ge, "x1", 0, obb, d->vw);
                    pt->y1 = gattr(d, g, ge, "y1", 0, obb, d->vh);
                    pt->x2 = gattr(d, g, ge, "x2", obb ? 1 : d->vw, obb, d->vw);
                    pt->y2 = gattr(d, g, ge, "y2", 0, obb, d->vh);
                }
                for (int i = 0; i < 256; i++)
                {
                    float t = (float)i / 255;
                    int k = 0;
                    while (k < n - 1 && off[k + 1] < t) k++;
                    u32 a = col[k], b = col[k + 1 < n ? k + 1 : k];
                    float span = (k + 1 < n ? off[k + 1] : 1) - off[k];
                    float f = t <= off[0] ? 0 : t >= off[n - 1] ? 1 : span > 0 ? (t - off[k]) / span : 0;
                    if (t <= off[0]) { b = a = col[0]; }
                    if (t >= off[n - 1]) { a = b = col[n - 1]; }
                    u32 r = 0;
                    for (int sh = 0; sh < 32; sh += 8)
                    {
                        float x = (float)((a >> sh) & 255) * (1 - f) + (float)((b >> sh) & 255) * f;
                        if (sh == 24) x *= op;
                        int xi = (int)(x + 0.5f);
                        r |= (u32)(xi > 255 ? 255 : xi) << sh;
                    }
                    pt->lut[i] = r;
                }
                return;
            }
        }
        if (!c)
            return;
    }
    if (!c)
        return;
solid:
    pt->kind = 1;
    pt->color = ((u32)((float)(c >> 24) * op + 0.5f) << 24) | (c & 0xFFFFFF);
    if (!(pt->color >> 24))
        pt->kind = 0;
}

static float fattr(struct doc *d, const char *t, const char *te, const char *name, float whole, float fallback)
{
    const char *v; int vl;
    if (!prop(d, t, te, name, &v, &vl))
        return fallback;
    return length(v, vl, whole, fallback);
}

static void read_style(struct doc *d, const char *t, const char *te, struct style *st)
{
    const char *v; int vl;
    if (prop(d, t, te, "color", &v, &vl))
        color(v, vl, &svg_current_color);
    if (prop(d, t, te, "fill", &v, &vl))
    {
        st->fill_url = 0;
        if (begins(v, vl, "url("))
        {
            int k = 4;
            while (k < vl && v[k] != ')') k++;
            st->fill_url = v + 4;
            st->fill_url_len = k - 4;
            while (st->fill_url_len && (st->fill_url[0] == '\'' || st->fill_url[0] == '"' || st->fill_url[0] == ' '))
            { st->fill_url++; st->fill_url_len--; }
            while (st->fill_url_len && (st->fill_url[st->fill_url_len - 1] == '\'' || st->fill_url[st->fill_url_len - 1] == '"'))
                st->fill_url_len--;
            st->fill = 0;
            if (k + 1 < vl) color(v + k + 1, vl - k - 1, &st->fill);   /* the fallback colour */
        }
        else if (!color(v, vl, &st->fill))
            st->fill = 0;
    }
    if (prop(d, t, te, "stroke", &v, &vl))
    {
        st->stroke_url = 0;
        if (begins(v, vl, "url("))
        {
            int k = 4;
            while (k < vl && v[k] != ')') k++;
            st->stroke_url = v + 4;
            st->stroke_url_len = k - 4;
            while (st->stroke_url_len && (st->stroke_url[0] == '\'' || st->stroke_url[0] == '"'))
            { st->stroke_url++; st->stroke_url_len--; }
            while (st->stroke_url_len && (st->stroke_url[st->stroke_url_len - 1] == '\'' || st->stroke_url[st->stroke_url_len - 1] == '"'))
                st->stroke_url_len--;
            st->stroke = 0;
        }
        else if (!color(v, vl, &st->stroke))
            st->stroke = 0;
    }
    st->stroke_w = fattr(d, t, te, "stroke-width", d->vw, st->stroke_w);
    const char *q;
    float f;
    if (prop(d, t, te, "opacity", &v, &vl) && (q = v, num(&q, v + vl, &f))) st->opacity *= f < 0 ? 0 : f > 1 ? 1 : f;
    if (prop(d, t, te, "fill-opacity", &v, &vl) && (q = v, num(&q, v + vl, &f))) st->fill_op = f < 0 ? 0 : f > 1 ? 1 : f;
    if (prop(d, t, te, "stroke-opacity", &v, &vl) && (q = v, num(&q, v + vl, &f))) st->stroke_op = f < 0 ? 0 : f > 1 ? 1 : f;
    if (prop(d, t, te, "fill-rule", &v, &vl)) st->evenodd = begins(v, vl, "evenodd");
    if (prop(d, t, te, "stroke-linecap", &v, &vl)) st->cap = begins(v, vl, "round") ? 1 : begins(v, vl, "square") ? 2 : 0;
    if (prop(d, t, te, "stroke-linejoin", &v, &vl)) st->join = begins(v, vl, "round") ? 1 : begins(v, vl, "bevel") ? 2 : 0;
}

static void draw_shape(struct doc *d, struct style *st)
{
    struct paint *pt = mem_alloc(sizeof(struct paint));
    if (!pt) return;
    make_paint(d, pt, st->fill, st->fill_url, st->fill_url_len, 1);
    fill_shape(d, st->evenodd, pt, st->fill_op * st->opacity);
    if (st->stroke || st->stroke_url)
    {
        make_paint(d, pt, st->stroke, st->stroke_url, st->stroke_url_len, 1);
        stroke(d, pt, st->stroke_w * scale_of(cur_m), st->stroke_op * st->opacity, st->cap, st->join);
    }
}

static const char *skip_element(const char *p, const char *end);

/* Past the children of an element whose tag ended at te (returns past its end tag). */
static const char *skip_children(const char *te, const char *end)
{
    if (te > end - 1 || te[-1] == '/')
        return te + 1;
    const char *p = te + 1;
    while (p < end)
    {
        while (p < end && *p != '<') p++;
        if (p >= end) return end;
        if (p + 1 < end && p[1] == '/')
        {
            const char *e = tag_end(p, end);
            return e + 1;
        }
        p = skip_element(p, end);
    }
    return end;
}

/* p at '<': past the whole element (or comment, CDATA...). */
static const char *skip_element(const char *p, const char *end)
{
    if (begins(p, (int)(end - p), "<!--"))
    {
        for (p += 4; p + 2 < end; p++)
            if (p[0] == '-' && p[1] == '-' && p[2] == '>') return p + 3;
        return end;
    }
    if (begins(p, (int)(end - p), "<![CDATA["))
    {
        for (p += 9; p + 2 < end; p++)
            if (p[0] == ']' && p[1] == ']' && p[2] == '>') return p + 3;
        return end;
    }
    if (p + 1 < end && (p[1] == '?' || p[1] == '!'))
        return tag_end(p, end) + 1;
    const char *te = tag_end(p, end);
    return skip_children(te, end);
}

static const char *draw_element(struct doc *d, const char *p, struct style st, struct mat m, int as_use);

static void draw_children(struct doc *d, const char *te, struct style *st, struct mat m)
{
    if (te[-1] == '/')
        return;
    const char *p = te + 1;
    while (p < d->end)
    {
        while (p < d->end && *p != '<') p++;
        if (p + 1 >= d->end || p[1] == '/') return;
        if (p[1] == '!' || p[1] == '?')
            p = skip_element(p, d->end);
        else
            p = draw_element(d, p, *st, m, 0);
    }
}

/* Draws the element at p ('<'); returns where it ends. */
static const char *draw_element(struct doc *d, const char *p, struct style st, struct mat m, int as_use)
{
    const char *t = p + 1, *te = tag_end(t, d->end);
    int tl = 0;
    while (t + tl < te && !sp(t[tl]) && t[tl] != '>' && t[tl] != '/') tl++;
    const char *after = skip_children(te, d->end);
    if (te >= d->end || d->depth > 40)
        return after;

    #define IS(s) same(t, tl, s)
    if (IS("defs") || IS("clippath") || IS("mask") || IS("marker") || IS("pattern") ||
        IS("lineargradient") || IS("radialgradient") || IS("style") || IS("title") || IS("desc") ||
        IS("metadata") || IS("text") || IS("foreignobject") || IS("filter") || IS("script") ||
        (IS("symbol") && !as_use) || IS("image"))
        return after;

    const char *v; int vl;
    if (prop(d, t, te, "display", &v, &vl) && begins(v, vl, "none"))
        return after;
    int hidden = prop(d, t, te, "visibility", &v, &vl) && (begins(v, vl, "hidden") || begins(v, vl, "collapse"));

    u32 saved_color = svg_current_color;
    read_style(d, t, te, &st);
    if (attr(t, te, "transform", &v, &vl))
        m = mul(m, parse_transform(v, vl));

    d->depth++;
    cur_m = m;
    npts = ncont = 0;
    bb_x0 = bb_y0 = 1e9f;
    bb_x1 = bb_y1 = -1e9f;
    u32 mark = mem_mark();
    float vw = d->vw, vh = d->vh;

    if (IS("g") || IS("a") || IS("switch") || IS("symbol") || (IS("svg") && !as_use))
    {
        if (IS("svg") || IS("symbol"))
        {
            /* nested viewport: x, y and viewBox */
            float x = fattr(d, t, te, "x", vw, 0), y = fattr(d, t, te, "y", vh, 0);
            struct mat tr = { 1, 0, 0, 1, x, y };
            m = mul(m, tr);
            if (attr(t, te, "viewBox", &v, &vl))
            {
                const char *q = v; float b[4]; int k = 0;
                while (k < 4 && num(&q, v + vl, &b[k])) k++;
                float w = fattr(d, t, te, "width", vw, k == 4 ? b[2] : vw), h = fattr(d, t, te, "height", vh, k == 4 ? b[3] : vh);
                if (k == 4 && b[2] > 0 && b[3] > 0)
                {
                    float s = w / b[2] < h / b[3] ? w / b[2] : h / b[3];
                    struct mat vb = { s, 0, 0, s, -b[0] * s + (w - b[2] * s) / 2, -b[1] * s + (h - b[3] * s) / 2 };
                    m = mul(m, vb);
                }
            }
        }
        if (!hidden || 1)
            draw_children(d, te, &st, m);
    }
    else if (IS("use"))
    {
        if (attr(t, te, "href", &v, &vl) && d->depth < 8)
        {
            const char *target = find_id(d, v, vl);
            if (target)
            {
                struct mat tr = { 1, 0, 0, 1, fattr(d, t, te, "x", vw, 0), fattr(d, t, te, "y", vh, 0) };
                draw_element(d, target - 1, st, mul(m, tr), 1);
            }
        }
    }
    else if (!hidden)
    {
        if (IS("path"))
        {
            if (attr(t, te, "d", &v, &vl))
                path_data(v, vl);
        }
        else if (IS("rect"))
        {
            float x = fattr(d, t, te, "x", vw, 0), y = fattr(d, t, te, "y", vh, 0);
            float w = fattr(d, t, te, "width", vw, 0), h = fattr(d, t, te, "height", vh, 0);
            float rx = fattr(d, t, te, "rx", vw, -1), ry = fattr(d, t, te, "ry", vh, -1);
            if (rx < 0) rx = ry;
            if (ry < 0) ry = rx;
            if (rx < 0) rx = ry = 0;
            if (rx > w / 2) rx = w / 2;
            if (ry > h / 2) ry = h / 2;
            if (w > 0 && h > 0)
            {
                if (rx <= 0 || ry <= 0)
                {
                    move_to(x, y); line_to(x + w, y); line_to(x + w, y + h); line_to(x, y + h); close_path();
                }
                else
                {
                    move_to(x + rx, y);
                    line_to(x + w - rx, y);
                    ellipse_arc(x + w - rx, y + ry, rx, ry, 0, -PI_F / 2, PI_F / 2);
                    line_to(x + w, y + h - ry);
                    ellipse_arc(x + w - rx, y + h - ry, rx, ry, 0, 0, PI_F / 2);
                    line_to(x + rx, y + h);
                    ellipse_arc(x + rx, y + h - ry, rx, ry, 0, PI_F / 2, PI_F / 2);
                    line_to(x, y + ry);
                    ellipse_arc(x + rx, y + ry, rx, ry, 0, PI_F, PI_F / 2);
                    close_path();
                }
            }
        }
        else if (IS("circle") || IS("ellipse"))
        {
            float cx = fattr(d, t, te, "cx", vw, 0), cy = fattr(d, t, te, "cy", vh, 0);
            float rx, ry;
            if (IS("circle"))
                rx = ry = fattr(d, t, te, "r", fsqrt((vw * vw + vh * vh) / 2), 0);
            else
            {
                rx = fattr(d, t, te, "rx", vw, 0);
                ry = fattr(d, t, te, "ry", vh, 0);
            }
            if (rx > 0 && ry > 0)
            {
                move_to(cx + rx, cy);
                ellipse_arc(cx, cy, rx, ry, 0, 0, 2 * PI_F);
                close_path();
            }
        }
        else if (IS("line"))
        {
            move_to(fattr(d, t, te, "x1", vw, 0), fattr(d, t, te, "y1", vh, 0));
            line_to(fattr(d, t, te, "x2", vw, 0), fattr(d, t, te, "y2", vh, 0));
            st.fill = 0;
            st.fill_url = 0;
        }
        else if (IS("polyline") || IS("polygon"))
        {
            if (attr(t, te, "points", &v, &vl))
            {
                const char *q = v;
                float x, y;
                int first = 1;
                while (num(&q, v + vl, &x) && num(&q, v + vl, &y))
                {
                    if (first) move_to(x, y); else line_to(x, y);
                    first = 0;
                }
                if (IS("polygon")) close_path();
            }
        }
        if (npts)
            draw_shape(d, &st);
    }
    #undef IS
    mem_release(mark);
    svg_current_color = saved_color;
    d->depth--;
    return after;
}

/* ---------- the public part ---------- */

/* The <svg ...> tag. */
static const char *svg_root(const char *s, u32 n)
{
    const char *end = s + n;
    for (const char *p = s; p + 4 < end; p++)
        if (p[0] == '<' && low(p[1]) == 's' && low(p[2]) == 'v' && low(p[3]) == 'g' && (sp(p[4]) || p[4] == '>'))
            return p + 1;
    return 0;
}

int svg_is(const u8 *d, u32 n)
{
    /* The first element must be <svg> (after <?xml ...?>, comments and a doctype). */
    const char *s = (const char *)d, *end = s + (n < 65536 ? n : 65536);
    const char *p = s;
    while (p < end)
    {
        while (p < end && (sp(*p) || (u8)*p == 0xEF || (u8)*p == 0xBB || (u8)*p == 0xBF)) p++;
        if (p >= end || *p != '<')
            return 0;
        if (p + 4 < end && p[1] == 's' + 0 && low(p[2]) == 'v' && low(p[3]) == 'g' && (sp(p[4]) || p[4] == '>'))
            return 1;
        if (p + 4 < end && low(p[1]) == 's' && low(p[2]) == 'v' && low(p[3]) == 'g' && (sp(p[4]) || p[4] == '>'))
            return 1;
        if (p + 1 < end && p[1] == '?')
        {
            while (p + 1 < end && !(p[0] == '?' && p[1] == '>')) p++;
            p += 2;
        }
        else if (begins(p, (int)(end - p), "<!--"))
            p = skip_element(p, end);
        else if (begins(p, (int)(end - p), "<!doctype"))
        {
            if (!begins(p + 9, (int)(end - p - 9), " svg"))
                return 0;
            p = tag_end(p, end) + 1;
        }
        else
            return 0;
    }
    return 0;
}

int svg_size(const u8 *data, u32 n, int *w, int *h)
{
    const char *s = (const char *)data, *t = svg_root(s, n);
    if (!t)
        return 0;
    const char *te = tag_end(t, s + n), *v;
    int vl;
    float b[4] = { 0, 0, 0, 0 };
    int k = 0;
    if (attr(t, te, "viewBox", &v, &vl))
    {
        const char *q = v;
        while (k < 4 && num(&q, v + vl, &b[k])) k++;
    }
    float fw = -1, fh = -1;
    if (attr(t, te, "width", &v, &vl))
    {
        int pct = 0;
        for (int i = 0; i < vl; i++) if (v[i] == '%') pct = 1;
        if (!pct) fw = length(v, vl, 0, -1);
    }
    if (attr(t, te, "height", &v, &vl))
    {
        int pct = 0;
        for (int i = 0; i < vl; i++) if (v[i] == '%') pct = 1;
        if (!pct) fh = length(v, vl, 0, -1);
    }
    if (k == 4 && b[2] > 0 && b[3] > 0)
    {
        if (fw <= 0 && fh <= 0) { fw = b[2]; fh = b[3]; }
        else if (fw <= 0) fw = fh * b[2] / b[3];
        else if (fh <= 0) fh = fw * b[3] / b[2];
    }
    if (fw <= 0) fw = 300;
    if (fh <= 0) fh = 150;
    *w = (int)(fw + 0.5f);
    *h = (int)(fh + 0.5f);
    if (*w < 1) *w = 1;
    if (*h < 1) *h = 1;
    if (*w > 4000) *w = 4000;
    if (*h > 4000) *h = 4000;
    return 1;
}

/* Draw the picture into out (w x h ARGB, cleared first). */
int svg_render(const u8 *data, u32 n, u32 *out, int w, int h)
{
    const char *s = (const char *)data, *t = svg_root(s, n);
    if (!t)
        return 0;
    u32 mark = mem_mark();
    struct doc *d = mem_alloc(sizeof(struct doc));
    px = mem_alloc(MAX_PTS * 4);
    py = mem_alloc(MAX_PTS * 4);
    spx = mem_alloc(MAX_PTS * 4);
    spy = mem_alloc(MAX_PTS * 4);
    max_edge = MAX_PTS + MAX_CONT;
    edges = mem_alloc((u32)max_edge * sizeof(struct edge));
    if (!d || !px || !py || !spx || !spy || !edges)
    {
        mem_release(mark);
        return 0;
    }
    d->text = s;
    d->end = s + n;
    d->out = out;
    d->w = w;
    d->h = h;
    d->nid = d->nrule = d->depth = 0;
    d->cov = mem_alloc((u32)(w + 2) * 4);
    if (!d->cov)
    {
        mem_release(mark);
        return 0;
    }
    for (int i = 0; i < w + 2; i++) d->cov[i] = 0;
    for (int i = 0; i < w * h; i++) out[i] = 0;

    /* ids and style sheets */
    for (const char *p = t; p < d->end; p++)
    {
        if (*p != '<') continue;
        if (begins(p, (int)(d->end - p), "<!--")) { p = skip_element(p, d->end) - 1; continue; }
        const char *tt = p + 1, *te = tag_end(tt, d->end), *v;
        int vl;
        if (*tt == '/' || *tt == '!' || *tt == '?') { p = te; continue; }
        if (d->nid < 256 && attr(tt, te, "id", &v, &vl))
        {
            d->id_at[d->nid] = tt;
            d->id_name[d->nid] = v;
            d->id_len[d->nid] = vl;
            d->nid++;
        }
        if (begins(tt, (int)(te - tt), "style") && te[-1] != '/')
        {
            const char *q = te + 1;
            while (q < d->end && *q != '<') q++;
            if (begins(q, (int)(d->end - q), "<![CDATA["))
                q = te + 1;
            const char *css = te + 1, *ce = css;
            while (ce < d->end && !begins(ce, (int)(d->end - ce), "</style")) ce++;
            /* rules: "sel { decls }" */
            const char *r = css;
            while (r < ce && d->nrule < 128)
            {
                while (r < ce && (sp(*r) || *r == '<' || *r == '!' || *r == '[' || *r == ']' || *r == '>'))
                {
                    if (begins(r, (int)(ce - r), "<![CDATA[")) { r += 9; continue; }
                    r++;
                }
                if (r + 1 < ce && r[0] == '/' && r[1] == '*')
                {
                    while (r + 1 < ce && !(r[0] == '*' && r[1] == '/')) r++;
                    r += 2;
                    continue;
                }
                const char *ss = r;
                while (r < ce && *r != '{') r++;
                if (r >= ce) break;
                int sl = (int)(r - ss);
                const char *ds = ++r;
                while (r < ce && *r != '}') r++;
                if (*ss == '@') { r++; continue; }
                d->rule[d->nrule].sel = ss;
                d->rule[d->nrule].sel_len = sl;
                d->rule[d->nrule].decl = ds;
                d->rule[d->nrule].decl_len = (int)(r - ds);
                d->nrule++;
                r++;
            }
            p = ce;
            continue;
        }
        p = te;
    }

    /* The root viewport. */
    const char *te = tag_end(t, d->end), *v;
    int vl;
    float b[4] = { 0, 0, (float)w, (float)h };
    int k = 0;
    if (attr(t, te, "viewBox", &v, &vl))
    {
        const char *q = v;
        while (k < 4 && num(&q, v + vl, &b[k])) k++;
    }
    struct mat m = ident();
    if (k == 4 && b[2] > 0 && b[3] > 0)
    {
        d->vw = b[2];
        d->vh = b[3];
        float sx = (float)w / b[2], sy = (float)h / b[3];
        int none = attr(t, te, "preserveAspectRatio", &v, &vl) && begins(v, vl, "none");
        if (none)
        {
            m.a = sx; m.d = sy;
            m.e = -b[0] * sx; m.f = -b[1] * sy;
        }
        else
        {
            float sc = sx < sy ? sx : sy;
            m.a = m.d = sc;
            m.e = -b[0] * sc + ((float)w - b[2] * sc) / 2;
            m.f = -b[1] * sc + ((float)h - b[3] * sc) / 2;
        }
    }
    else
    {
        int nw, nh;
        svg_size(data, n, &nw, &nh);
        d->vw = (float)nw;
        d->vh = (float)nh;
        m.a = (float)w / (float)nw;
        m.d = (float)h / (float)nh;
    }

    struct style st;
    st.fill = 0xFF000000u;
    st.stroke = 0;
    st.fill_url = st.stroke_url = 0;
    st.fill_url_len = st.stroke_url_len = 0;
    st.stroke_w = 1;
    st.opacity = st.fill_op = st.stroke_op = 1;
    st.evenodd = 0;
    st.cap = st.join = 0;

    u32 saved = svg_current_color;
    read_style(d, t, te, &st);
    draw_children(d, te, &st, m);
    svg_current_color = saved;
    mem_release(mark);
    return 1;
}
