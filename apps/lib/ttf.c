/*
 * MatrixOS app library: TrueType fonts (.ttf, and .woff that holds one).
 *
 * Reads the outlines (glyf: quadratic curves, composite glyphs too) and
 * draws each letter as a smooth 8-bit coverage bitmap at any pixel size.
 * No hinting; OpenType fonts with PostScript (CFF) outlines and WOFF2 are
 * not handled (ttf_open says no, and the caller uses a built-in font).
 *
 * Built with the floating point unit on (see the Makefile).
 */
#ifdef HOST_TEST
#include "host_matrix.h"
#else
#include "../matrix.h"
#endif
#include "ttf.h"

typedef unsigned char u8;

void *malloc(unsigned long n);
void free(void *p);
int pic_inflate(const u8 *data, u32 length, u8 *out, u32 max);   /* image.c: zlib */

struct ttf_font
{
    const u8 *head, *hhea, *hmtx, *maxp, *cmap, *loca, *glyf, *os2;
    u32 glyf_len, loca_len, hmtx_len, cmap_len;
    int units, loca_long, glyphs, hmetrics;
    int ascent, descent, gap;            /* font units */
    const u8 *cmap_sub;                  /* the Unicode subtable */
    int cmap_format;
    u8 *owned;                           /* WOFF: the tables, unpacked */
};

static u32 be16(const u8 *p) { return (u32)p[0] << 8 | p[1]; }
static int sbe16(const u8 *p) { return (short)(p[0] << 8 | p[1]); }
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

static int tag_is(const u8 *p, const char *t) { return p[0] == t[0] && p[1] == t[1] && p[2] == t[2] && p[3] == t[3]; }

static void set_table(struct ttf_font *f, const u8 *tag, const u8 *data, u32 len)
{
    if (tag_is(tag, "head") && len >= 54) f->head = data;
    else if (tag_is(tag, "hhea") && len >= 36) f->hhea = data;
    else if (tag_is(tag, "hmtx")) { f->hmtx = data; f->hmtx_len = len; }
    else if (tag_is(tag, "maxp") && len >= 6) f->maxp = data;
    else if (tag_is(tag, "cmap")) { f->cmap = data; f->cmap_len = len; }
    else if (tag_is(tag, "loca")) { f->loca = data; f->loca_len = len; }
    else if (tag_is(tag, "glyf")) { f->glyf = data; f->glyf_len = len; }
    else if (tag_is(tag, "OS/2") && len >= 78) f->os2 = data;
}

struct ttf_font *ttf_open(const unsigned char *data, unsigned int len)
{
    if (len < 12)
        return 0;
    struct ttf_font *f = malloc(sizeof(struct ttf_font));
    if (!f)
        return 0;
    for (u32 i = 0; i < sizeof(*f); i++)
        ((u8 *)f)[i] = 0;

    if (tag_is(data, "wOFF"))
    {
        /* WOFF 1: tables, each maybe zlib-packed. */
        u32 n = be16(data + 12);
        if (44 + n * 20 > len)
            goto bad;
        u32 total = 0;
        for (u32 i = 0; i < n; i++)
            total += (be32(data + 44 + i * 20 + 12) + 3) & ~3u;
        if (total > 16 * 1024 * 1024)
            goto bad;
        f->owned = malloc(total ? total : 1);
        if (!f->owned)
            goto bad;
        u32 at = 0;
        for (u32 i = 0; i < n; i++)
        {
            const u8 *e = data + 44 + i * 20;
            u32 off = be32(e + 4), clen = be32(e + 8), olen = be32(e + 12);
            if (off + clen > len)
                goto bad;
            u8 *to = f->owned + at;
            if (clen < olen)
            {
                if (pic_inflate(data + off, clen, to, olen) != (int)olen)
                    goto bad;
            }
            else
                for (u32 k = 0; k < olen; k++) to[k] = data[off + k];
            set_table(f, e, to, olen);
            at += (olen + 3) & ~3u;
        }
    }
    else
    {
        u32 v = be32(data);
        if (v != 0x00010000u && !tag_is(data, "true"))
            goto bad;               /* 'OTTO' (CFF), collections... */
        u32 n = be16(data + 4);
        if (12 + n * 16 > len)
            goto bad;
        for (u32 i = 0; i < n; i++)
        {
            const u8 *e = data + 12 + i * 16;
            u32 off = be32(e + 8), tl = be32(e + 12);
            if (off > len || tl > len - off)
                continue;
            set_table(f, e, data + off, tl);
        }
    }

    if (!f->head || !f->hhea || !f->hmtx || !f->maxp || !f->cmap || !f->loca || !f->glyf)
        goto bad;
    f->units = (int)be16(f->head + 18);
    f->loca_long = sbe16(f->head + 50);
    f->glyphs = (int)be16(f->maxp + 4);
    f->hmetrics = (int)be16(f->hhea + 34);
    f->ascent = sbe16(f->hhea + 4);
    f->descent = sbe16(f->hhea + 6);
    f->gap = sbe16(f->hhea + 8);
    if (f->os2 && (be16(f->os2 + 62) & 0x80))     /* USE_TYPO_METRICS */
    {
        f->ascent = sbe16(f->os2 + 68);
        f->descent = sbe16(f->os2 + 70);
        f->gap = sbe16(f->os2 + 72);
    }
    if (f->units < 16 || f->units > 16384 || !f->hmetrics || f->hmtx_len < (u32)f->hmetrics * 4)
        goto bad;

    /* The Unicode map: (3,10) format 12, else (3,1) / (0,x) format 4. */
    u32 nsub = be16(f->cmap + 2);
    for (u32 i = 0; i < nsub && 4 + i * 8 + 8 <= f->cmap_len; i++)
    {
        const u8 *e = f->cmap + 4 + i * 8;
        u32 plat = be16(e), enc = be16(e + 2), off = be32(e + 4);
        if (off + 4 > f->cmap_len)
            continue;
        int fmt = (int)be16(f->cmap + off);
        if ((fmt == 12 && (plat == 3 || plat == 0)) || (fmt == 4 && f->cmap_format != 12 && ((plat == 3 && enc == 1) || plat == 0)))
        {
            f->cmap_sub = f->cmap + off;
            f->cmap_format = fmt;
        }
    }
    if (!f->cmap_sub)
        goto bad;
    return f;

bad:
    if (f->owned)
        free(f->owned);
    free(f);
    return 0;
}

void ttf_close(struct ttf_font *f)
{
    if (!f) return;
    if (f->owned) free(f->owned);
    free(f);
}

static int glyph_index(const struct ttf_font *f, int cp)
{
    const u8 *s = f->cmap_sub;
    const u8 *end = f->cmap + f->cmap_len;
    if (f->cmap_format == 4)
    {
        if (cp > 0xFFFF) return 0;
        u32 segs = be16(s + 6) / 2;
        const u8 *ends = s + 14, *starts = ends + segs * 2 + 2, *deltas = starts + segs * 2, *ranges = deltas + segs * 2;
        if (ranges + segs * 2 > end) return 0;
        for (u32 i = 0; i < segs; i++)
        {
            if ((u32)cp > be16(ends + i * 2)) continue;
            u32 st = be16(starts + i * 2);
            if ((u32)cp < st) return 0;
            u32 ro = be16(ranges + i * 2);
            if (!ro)
                return (int)((cp + sbe16(deltas + i * 2)) & 0xFFFF);
            const u8 *g = ranges + i * 2 + ro + (cp - st) * 2;
            if (g + 2 > end) return 0;
            u32 gi = be16(g);
            return gi ? (int)((gi + (u32)sbe16(deltas + i * 2)) & 0xFFFF) : 0;
        }
        return 0;
    }
    u32 groups = be32(s + 12);
    for (u32 i = 0; i < groups && s + 16 + i * 12 + 12 <= end; i++)
    {
        const u8 *g = s + 16 + i * 12;
        u32 a = be32(g), b = be32(g + 4);
        if ((u32)cp >= a && (u32)cp <= b)
            return (int)(be32(g + 8) + (u32)cp - a);
    }
    return 0;
}

static int advance_units(const struct ttf_font *f, int g)
{
    if (g >= f->hmetrics) g = f->hmetrics - 1;
    return (int)be16(f->hmtx + g * 4);
}

void ttf_metrics(const struct ttf_font *f, int px, int *ascent, int *descent, int *gap)
{
    float s = (float)px / (float)f->units;
    *ascent = (int)((float)f->ascent * s + 0.99f);
    *descent = (int)((float)-f->descent * s + 0.99f);
    *gap = (int)((float)f->gap * s + 0.5f);
}

int ttf_advance(const struct ttf_font *f, int cp, int px)
{
    int g = glyph_index(f, cp);
    return (int)((float)advance_units(f, g) * (float)px * 64.0f / (float)f->units + 0.5f);
}

/* ---------- outlines -> edges ---------- */

struct pt { float x, y; };
struct tedge { float x0, y0, x1, y1; int dir; };

static struct tedge *edges;
static int nedge, max_edge;
static float ex_min, ex_max, ey_min, ey_max;

static void add_line(float x0, float y0, float x1, float y1)
{
    if (x0 < ex_min) ex_min = x0;
    if (x0 > ex_max) ex_max = x0;
    if (y0 < ey_min) ey_min = y0;
    if (y0 > ey_max) ey_max = y0;
    if (y0 == y1 || nedge >= max_edge)
        return;
    struct tedge *e = &edges[nedge++];
    if (y0 < y1) { e->x0 = x0; e->y0 = y0; e->x1 = x1; e->y1 = y1; e->dir = 1; }
    else { e->x0 = x1; e->y0 = y1; e->x1 = x0; e->y1 = y0; e->dir = -1; }
}

static void add_quad(float x0, float y0, float cx, float cy, float x1, float y1)
{
    float dx = x0 - 2 * cx + x1, dy = y0 - 2 * cy + y1;
    float dd = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
    int n = (int)(dd * 0.6f) + 2;
    if (n > 16) n = 16;
    float px = x0, py = y0;
    for (int i = 1; i <= n; i++)
    {
        float t = (float)i / (float)n, u = 1 - t;
        float qx = u * u * x0 + 2 * u * t * cx + t * t * x1, qy = u * u * y0 + 2 * u * t * cy + t * t * y1;
        add_line(px, py, qx, qy);
        px = qx;
        py = qy;
    }
}

/* m: font units -> pixels (a, b, c, d, e, f) */
static int outline(const struct ttf_font *f, int g, const float *m, int depth)
{
    if (g < 0 || g >= f->glyphs || depth > 6)
        return 0;
    u32 o0, o1;
    if (f->loca_long)
    {
        if ((u32)(g + 2) * 4 > f->loca_len) return 0;
        o0 = be32(f->loca + g * 4); o1 = be32(f->loca + g * 4 + 4);
    }
    else
    {
        if ((u32)(g + 2) * 2 > f->loca_len) return 0;
        o0 = be16(f->loca + g * 2) * 2; o1 = be16(f->loca + g * 2 + 2) * 2;
    }
    if (o1 <= o0 || o1 > f->glyf_len)
        return 1;                   /* empty (a space) */
    const u8 *p = f->glyf + o0, *end = f->glyf + o1;
    int contours = sbe16(p);

    if (contours < 0)
    {
        /* Composite: other glyphs, moved / scaled. */
        const u8 *q = p + 10;
        for (;;)
        {
            if (q + 4 > end) return 0;
            u32 flags = be16(q), sub = be16(q + 2);
            q += 4;
            float dx, dy, a = 1, b = 0, c = 0, d = 1;
            if (flags & 1) { dx = (float)sbe16(q); dy = (float)sbe16(q + 2); q += 4; }
            else { dx = (float)(signed char)q[0]; dy = (float)(signed char)q[1]; q += 2; }
            if (flags & 8) { a = d = (float)sbe16(q) / 16384.0f; q += 2; }
            else if (flags & 0x40) { a = (float)sbe16(q) / 16384.0f; d = (float)sbe16(q + 2) / 16384.0f; q += 4; }
            else if (flags & 0x80)
            {
                a = (float)sbe16(q) / 16384.0f; b = (float)sbe16(q + 2) / 16384.0f;
                c = (float)sbe16(q + 4) / 16384.0f; d = (float)sbe16(q + 6) / 16384.0f; q += 8;
            }
            if (!(flags & 2)) dx = dy = 0;      /* point matching: not supported */
            float n[6];
            /* m * [a c dx; b d dy] */
            n[0] = m[0] * a + m[2] * b;
            n[1] = m[1] * a + m[3] * b;
            n[2] = m[0] * c + m[2] * d;
            n[3] = m[1] * c + m[3] * d;
            n[4] = m[0] * dx + m[2] * dy + m[4];
            n[5] = m[1] * dx + m[3] * dy + m[5];
            outline(f, (int)sub, n, depth + 1);
            if (!(flags & 0x20))
                break;
        }
        return 1;
    }

    const u8 *ends = p + 10;
    if (ends + contours * 2 + 2 > end) return 0;
    int npts = contours ? (int)be16(ends + (contours - 1) * 2) + 1 : 0;
    if (npts > 4000) return 0;
    const u8 *q = ends + contours * 2;
    q += 2 + be16(q);               /* instructions */
    if (q > end) return 0;

    u8 *fl = malloc((u32)npts + 1);
    struct pt *pts = malloc((u32)npts * sizeof(struct pt) + 1);
    if (!fl || !pts) { if (fl) free(fl); if (pts) free(pts); return 0; }

    for (int i = 0; i < npts;)
    {
        if (q >= end) goto out;
        u8 c = *q++;
        int rep = 0;
        if (c & 8) { if (q >= end) goto out; rep = *q++; }
        for (int k = 0; k <= rep && i < npts; k++) fl[i++] = c;
    }
    int v = 0;
    for (int i = 0; i < npts; i++)
    {
        u8 c = fl[i];
        if (c & 2) { if (q >= end) goto out; v += (c & 16) ? *q : -(int)*q; q++; }
        else if (!(c & 16)) { if (q + 2 > end) goto out; v += sbe16(q); q += 2; }
        pts[i].x = (float)v;
    }
    v = 0;
    for (int i = 0; i < npts; i++)
    {
        u8 c = fl[i];
        if (c & 4) { if (q >= end) goto out; v += (c & 32) ? *q : -(int)*q; q++; }
        else if (!(c & 32)) { if (q + 2 > end) goto out; v += sbe16(q); q += 2; }
        pts[i].y = (float)v;
    }
    for (int i = 0; i < npts; i++)
    {
        float x = pts[i].x, y = pts[i].y;
        pts[i].x = m[0] * x + m[2] * y + m[4];
        pts[i].y = m[1] * x + m[3] * y + m[5];
    }

    int start = 0;
    for (int c = 0; c < contours; c++)
    {
        int last = (int)be16(ends + c * 2);
        if (last < start || last >= npts) break;
        int n = last - start + 1;
        /* Start from an on-curve point (or the middle of two off-curve ones). */
        int first = -1;
        for (int k = 0; k < n; k++)
            if (fl[start + k] & 1) { first = k; break; }
        struct pt s;
        if (first < 0)
        {
            s.x = (pts[start].x + pts[start + n - 1].x) / 2;
            s.y = (pts[start].y + pts[start + n - 1].y) / 2;
            first = 0;
            /* walk all points as off-curve */
            struct pt cur = s, ctrl;
            int have = 0;
            for (int k = 0; k <= n; k++)
            {
                struct pt pk = pts[start + (k % n)];
                if (have)
                {
                    struct pt mid = { (ctrl.x + pk.x) / 2, (ctrl.y + pk.y) / 2 };
                    add_quad(cur.x, cur.y, ctrl.x, ctrl.y, mid.x, mid.y);
                    cur = mid;
                }
                ctrl = pk;
                have = 1;
            }
            add_quad(cur.x, cur.y, ctrl.x, ctrl.y, s.x, s.y);
            start = last + 1;
            continue;
        }
        s = pts[start + first];
        struct pt cur = s, ctrl = s;
        int off = 0;
        for (int k = 1; k <= n; k++)
        {
            int i = start + (first + k) % n;
            struct pt pk = pts[i];
            if (fl[i] & 1)
            {
                if (off) add_quad(cur.x, cur.y, ctrl.x, ctrl.y, pk.x, pk.y);
                else add_line(cur.x, cur.y, pk.x, pk.y);
                cur = pk;
                off = 0;
            }
            else
            {
                if (off)
                {
                    struct pt mid = { (ctrl.x + pk.x) / 2, (ctrl.y + pk.y) / 2 };
                    add_quad(cur.x, cur.y, ctrl.x, ctrl.y, mid.x, mid.y);
                    cur = mid;
                }
                ctrl = pk;
                off = 1;
            }
        }
        if (off) add_quad(cur.x, cur.y, ctrl.x, ctrl.y, s.x, s.y);
        start = last + 1;
    }
out:
    free(fl);
    free(pts);
    return 1;
}

/* One letter: an 8-bit coverage bitmap (malloc'd; free with free()). */
int ttf_glyph(const struct ttf_font *f, int cp, int px, struct ttf_glyph *out)
{
    out->w = out->h = out->left = out->top = 0;
    out->alpha = 0;
    out->advance = ttf_advance(f, cp, px);
    int g = glyph_index(f, cp);
    if (cp != ' ' && g == 0 && cp > 127)
        return 0;                   /* not in this font */

    max_edge = 4096;
    edges = malloc((u32)max_edge * sizeof(struct tedge));
    if (!edges)
        return 0;
    nedge = 0;
    ex_min = ey_min = 1e9f;
    ex_max = ey_max = -1e9f;
    float s = (float)px / (float)f->units;
    float m[6] = { s, 0, 0, -s, 0, 0 };        /* y up -> y down, baseline at 0 */
    outline(f, g, m, 0);
    if (!nedge)
    {
        free(edges);
        return 1;
    }

    int x0 = (int)ex_min - (ex_min < 0 ? 1 : 0), y0 = (int)ey_min - (ey_min < 0 ? 1 : 0);
    int x1 = (int)ex_max + 1, y1 = (int)ey_max + 1;
    int w = x1 - x0 + 1, h = y1 - y0 + 1;
    if (w > 600 || h > 600 || w <= 0 || h <= 0)
    {
        free(edges);
        return 0;
    }
    u8 *a = malloc((u32)(w * h));
    float *cov = malloc((u32)(w + 2) * sizeof(float));
    float *xs = malloc((u32)nedge * sizeof(float));
    int *ds = malloc((u32)nedge * sizeof(int));
    if (!a || !cov || !xs || !ds)
    {
        if (a) free(a);
        if (cov) free(cov);
        if (xs) free(xs);
        if (ds) free(ds);
        free(edges);
        return 0;
    }
    for (int i = 0; i < w + 2; i++) cov[i] = 0;

    #define SUB 5
    for (int row = 0; row < h; row++)
    {
        for (int sub = 0; sub < SUB; sub++)
        {
            float y = (float)(y0 + row) + ((float)sub + 0.5f) / SUB;
            int n = 0;
            for (int i = 0; i < nedge; i++)
            {
                struct tedge *e = &edges[i];
                if (e->y0 <= y && e->y1 > y)
                {
                    xs[n] = e->x0 + (y - e->y0) * (e->x1 - e->x0) / (e->y1 - e->y0) - (float)x0;
                    ds[n] = e->dir;
                    n++;
                }
            }
            for (int i = 1; i < n; i++)
            {
                float x = xs[i];
                int d = ds[i], j = i;
                while (j > 0 && xs[j - 1] > x) { xs[j] = xs[j - 1]; ds[j] = ds[j - 1]; j--; }
                xs[j] = x;
                ds[j] = d;
            }
            int wind = 0;
            for (int i = 0; i + 1 < n; i++)
            {
                wind += ds[i];
                if (!wind) continue;
                float xa = xs[i], xb = xs[i + 1];
                if (xa < 0) xa = 0;
                if (xb > (float)w) xb = (float)w;
                if (xb <= xa) continue;
                int ia = (int)xa, ib = (int)xb;
                const float k = 1.0f / SUB;
                if (ia == ib) cov[ia] += (xb - xa) * k;
                else
                {
                    cov[ia] += ((float)(ia + 1) - xa) * k;
                    for (int x = ia + 1; x < ib; x++) cov[x] += k;
                    if (ib < w) cov[ib] += (xb - (float)ib) * k;
                }
            }
        }
        for (int x = 0; x < w; x++)
        {
            float c = cov[x];
            cov[x] = 0;
            if (c > 1) c = 1;
            /* a little more contrast: small unhinted letters look less washed out */
            c = c * (1.6f - 0.6f * c);
            int v = (int)(c * 255 + 0.5f);
            a[row * w + x] = (u8)(v > 255 ? 255 : v < 0 ? 0 : v);
        }
    }
    #undef SUB

    free(cov);
    free(xs);
    free(ds);
    free(edges);
    out->alpha = a;
    out->w = w;
    out->h = h;
    out->left = x0;
    out->top = y0;              /* from the baseline (negative: above it) */
    return 1;
}
