/*
 * MatrixOS cookies: what websites ask the browser to remember.
 *
 * A site sends "Set-Cookie: name=value; Domain=...; Path=...; Expires=...",
 * and from then on every request to that site carries "Cookie: name=value".
 * That's how you stay logged in, and how a site remembers that you already
 * answered its cookie banner.
 *
 * Cookies with an expiry date are kept in /System/Web/cookies.txt, one per
 * line (tab-separated: domain, host only, path, secure, http only, expires,
 * name, value). Cookies without one ("session" cookies) last until
 * MatrixOS is turned off.
 *
 * Followed from RFC 6265: Domain (with a short list of shared endings such
 * as co.uk that no site may claim), Path, Expires, Max-Age (wins over
 * Expires), Secure (https only) and HttpOnly (hidden from page scripts).
 */
#include "../include/matrixos.h"
#include "../include/ui.h"

#define MAX_COOKIES  200
#define FILE_PATH    "/System/Web/cookies.txt"

struct cookie
{
    char domain[64];
    char path[64];
    char name[64];
    char value[640];
    unsigned int expires;           /* seconds (see now_seconds), 0 = when MatrixOS is turned off */
    unsigned int created;
    unsigned char host_only, secure, http_only, used;
};

static struct cookie jar[MAX_COOKIES];
static int loaded, dirty;
static unsigned int dirty_since;

/* ---------- small helpers ---------- */

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int eq_nocase(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b))
        a++, b++;
    return lower(*a) == lower(*b);
}

static int starts_nocase(const char *s, const char *p)
{
    while (*p)
        if (lower(*s++) != lower(*p++))
            return 0;
    return 1;
}

static void copy_lower(char *out, const char *in, int n, int max)
{
    int k = 0;
    for (int i = 0; i < n && in[i] && k < max - 1; i++)
        out[k++] = (char)lower(in[i]);
    out[k] = 0;
}

static void copy_n(char *out, const char *in, int n, int max)
{
    int k = 0;
    for (int i = 0; i < n && in[i] && k < max - 1; i++)
        out[k++] = in[i];
    out[k] = 0;
}

/* Days since 1970-01-01 for a date (the usual "days from civil" formula). */
static int days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

/* Seconds since 1970 by the computer's clock. */
static unsigned int now_seconds(void)
{
    int y, mo, d, h, mi, s;
    rtc_read_date(&y, &mo, &d);
    rtc_read(&h, &mi, &s);
    if (y < 1970)
        return 0;
    return (unsigned int)days_from_civil(y, mo, d) * 86400u + (unsigned int)(h * 3600 + mi * 60 + s);
}

/* "Wed, 21 Oct 2026 07:28:00 GMT" (also "21-Oct-2026 07:28:00") -> seconds, 0 if unreadable. */
static unsigned int parse_date(const char *t)
{
    static const char *const months = "janfebmaraprmayjunjulaugsepoctnovdec";
    int day = -1, month = -1, year = -1, h = -1, mi = 0, s = 0;

    while (*t)
    {
        while (*t && !((*t >= '0' && *t <= '9') || (lower(*t) >= 'a' && lower(*t) <= 'z')))
            t++;
        const char *w = t;
        while (*t && ((*t >= '0' && *t <= '9') || (lower(*t) >= 'a' && lower(*t) <= 'z') || *t == ':'))
            t++;
        int n = (int)(t - w);
        if (!n)
            break;

        if (h < 0 && n >= 5 && w[2] == ':')
        {
            h = (w[0] - '0') * 10 + (w[1] - '0');
            mi = (w[3] - '0') * 10 + (w[4] - '0');
            if (n >= 8 && w[5] == ':')
                s = (w[6] - '0') * 10 + (w[7] - '0');
        }
        else if (w[0] >= '0' && w[0] <= '9')
        {
            int v = 0;
            for (int i = 0; i < n && w[i] >= '0' && w[i] <= '9'; i++)
                v = v * 10 + (w[i] - '0');
            if (day < 0 && n <= 2) day = v;
            else if (year < 0 && (n == 4 || n == 2)) year = n == 2 ? (v < 70 ? 2000 + v : 1900 + v) : v;
        }
        else if (month < 0 && n >= 3)
        {
            for (int i = 0; i < 12; i++)
                if (lower(w[0]) == months[i * 3] && lower(w[1]) == months[i * 3 + 1] && lower(w[2]) == months[i * 3 + 2])
                    month = i + 1;
        }
    }

    if (day < 1 || month < 1 || year < 1970 || h < 0)
        return 0;
    if (year > 2105)
        year = 2105;                            /* still fits in 32 bits */
    return (unsigned int)days_from_civil(year, month, day) * 86400u + (unsigned int)(h * 3600 + mi * 60 + s);
}

/* Endings shared by many owners: a site can't set a cookie for all of them. */
static int public_suffix(const char *domain)
{
    static const char *const shared[] = {
        "co.uk", "org.uk", "ac.uk", "gov.uk", "com.au", "net.au", "org.au", "co.jp", "ne.jp",
        "com.br", "com.mx", "com.ar", "com.pr", "co.nz", "co.in", "co.za", "com.cn", "com.tw",
        "github.io", "blogspot.com", "herokuapp.com", "netlify.app", "vercel.app", "pages.dev",
        "web.app", "firebaseapp.com", "appspot.com", "azurewebsites.net", "cloudfront.net",
    };

    int dots = 0;
    for (const char *p = domain; *p; p++)
        dots += *p == '.';
    if (!dots)
        return 1;                               /* "com", "localhost" */

    for (unsigned int i = 0; i < sizeof(shared) / sizeof(shared[0]); i++)
        if (eq_nocase(domain, shared[i]))
            return 1;
    return 0;
}

/* host is domain, or ends with "." + domain. */
static int domain_match(const char *host, const char *domain)
{
    int h = str_len(host), d = str_len(domain);

    if (h == d)
        return eq_nocase(host, domain);
    return h > d && host[h - d - 1] == '.' && eq_nocase(host + h - d, domain);
}

static int path_match(const char *request, const char *cookie)
{
    int n = str_len(cookie);

    for (int i = 0; i < n; i++)
        if (request[i] != cookie[i])
            return 0;
    return request[n] == 0 || request[n] == '?' || cookie[n - 1] == '/' || request[n] == '/';
}

/* ---------- saving ---------- */

static void save(void)
{
    static char text[MAX_COOKIES * 120];
    unsigned int t = now_seconds();
    int o = 0;

    text[0] = 0;
    for (int i = 0; i < MAX_COOKIES; i++)
    {
        struct cookie *k = &jar[i];
        if (!k->used || !k->expires || k->expires <= t)
            continue;

        char num[12];
        const char *parts[] = { k->domain, "\t", k->host_only ? "1" : "0", "\t", k->path, "\t",
                                k->secure ? "1" : "0", "\t", k->http_only ? "1" : "0", "\t", 0, "\t",
                                k->name, "\t", k->value, "\n" };
        str_number(num, k->expires);
        parts[10] = num;

        int need = 0;
        for (unsigned int p = 0; p < sizeof(parts) / sizeof(parts[0]); p++)
            need += str_len(parts[p]);
        if (o + need >= (int)sizeof(text) - 1)
            break;
        for (unsigned int p = 0; p < sizeof(parts) / sizeof(parts[0]); p++)
        {
            str_copy(text + o, parts[p], (int)sizeof(text) - o);
            o += str_len(parts[p]);
        }
    }

    int f = matrixfs_resolve(FS_ROOT, FILE_PATH);
    if (f < 0)
    {
        int dir = matrixfs_resolve(FS_ROOT, "/System/Web");
        if (dir < 0)
        {
            int sys = matrixfs_resolve(FS_ROOT, "/System");
            if (sys < 0)
                sys = matrixfs_create_directory(FS_ROOT, "System");
            if (sys >= 0)
                dir = matrixfs_create_directory(sys, "Web");
        }
        if (dir >= 0)
            matrixfs_create_file(dir, "cookies.txt", text);
    }
    else
        matrixfs_write(f, text);

    dirty = 0;
}

static void load(void)
{
    if (loaded)
        return;
    loaded = 1;

    const char *t = matrixfs_read(matrixfs_resolve(FS_ROOT, FILE_PATH));
    unsigned int clock = now_seconds();
    int slot = 0;

    while (t && *t && slot < MAX_COOKIES)
    {
        const char *field[8];
        int len[8], k = 0;

        field[0] = t;
        while (*t && *t != '\n')
        {
            if (*t == '\t' && k < 7)
            {
                len[k] = (int)(t - field[k]);
                field[++k] = t + 1;
            }
            t++;
        }
        len[k] = (int)(t - field[k]);
        if (*t == '\n')
            t++;
        if (k != 7)
            continue;

        struct cookie *c = &jar[slot];
        unsigned int expires = 0;
        for (int i = 0; i < len[5]; i++)
            if (field[5][i] >= '0' && field[5][i] <= '9')
                expires = expires * 10 + (unsigned int)(field[5][i] - '0');
        if (!expires || (clock && expires <= clock))
            continue;

        copy_lower(c->domain, field[0], len[0], sizeof(c->domain));
        c->host_only = field[1][0] == '1';
        copy_n(c->path, field[2], len[2], sizeof(c->path));
        c->secure = field[3][0] == '1';
        c->http_only = field[4][0] == '1';
        c->expires = expires;
        copy_n(c->name, field[6], len[6], sizeof(c->name));
        copy_n(c->value, field[7], len[7], sizeof(c->value));
        c->created = 0;
        c->used = 1;
        slot++;
    }
}

/* Save now and then (not on every page: a site can set many at once). */
void cookies_tick(void)
{
    if (dirty && timer_ticks() - dirty_since > TIMER_HZ * 5)
        save();
}

/* ---------- the two directions ---------- */

/*
 * "Set-Cookie: ..." from host (path = the page's path), or document.cookie
 * from a page script (from_script: HttpOnly cookies can't be set or changed).
 */
void cookies_set(const char *host, const char *request_path, int secure_page, const char *line, int from_script)
{
    load();

    /* name=value */
    const char *p = line;
    while (*p == ' ')
        p++;
    const char *name = p;
    while (*p && *p != '=' && *p != ';')
        p++;
    if (*p != '=')
        return;
    int name_len = (int)(p - name);
    while (name_len && name[name_len - 1] == ' ')
        name_len--;
    if (!name_len || name_len >= 64)
        return;

    const char *value = ++p;
    while (*p && *p != ';')
        p++;
    int value_len = (int)(p - value);
    while (value_len && value[value_len - 1] == ' ')
        value_len--;
    if (value_len >= 2 && value[0] == '"' && value[value_len - 1] == '"')
        value++, value_len -= 2;

    struct cookie c;
    int have_max_age = 0;
    long long max_age = 0;
    unsigned int expires = 0;

    for (unsigned int i = 0; i < sizeof(c); i++)
        ((char *)&c)[i] = 0;
    copy_n(c.name, name, name_len, sizeof(c.name));
    copy_n(c.value, value, value_len, sizeof(c.value));
    copy_lower(c.domain, host, str_len(host), sizeof(c.domain));
    c.host_only = 1;

    /* The default path: the page's folder. */
    int last = 0;
    for (int i = 0; request_path[i] && request_path[i] != '?'; i++)
        if (request_path[i] == '/')
            last = i;
    copy_n(c.path, request_path[0] == '/' ? request_path : "/", last ? last : 1, sizeof(c.path));

    /* The attributes. */
    while (*p == ';')
    {
        p++;
        while (*p == ' ')
            p++;
        const char *a = p;
        while (*p && *p != ';' && *p != '=')
            p++;
        int a_len = (int)(p - a);
        while (a_len && a[a_len - 1] == ' ')
            a_len--;
        const char *v = "";
        int v_len = 0;
        if (*p == '=')
        {
            v = ++p;
            while (*p && *p != ';')
                p++;
            v_len = (int)(p - v);
            while (v_len && v[v_len - 1] == ' ')
                v_len--;
        }

        char attr[16], val[96];
        copy_lower(attr, a, a_len, sizeof(attr));
        copy_n(val, v, v_len, sizeof(val));

        if (eq_nocase(attr, "domain") && val[0])
        {
            char *d = val[0] == '.' ? val + 1 : val;
            char dom[64];
            copy_lower(dom, d, str_len(d), sizeof(dom));
            if (public_suffix(dom) || !domain_match(c.domain, dom))
                return;                             /* not this site's to set */
            str_copy(c.domain, dom, sizeof(c.domain));
            c.host_only = 0;
        }
        else if (eq_nocase(attr, "path") && val[0] == '/')
            str_copy(c.path, val, sizeof(c.path));
        else if (eq_nocase(attr, "max-age"))
        {
            int neg = val[0] == '-', k = neg;
            max_age = 0;
            for (; val[k] >= '0' && val[k] <= '9'; k++)
                if (max_age < 400LL * 86400)
                    max_age = max_age * 10 + (val[k] - '0');
            if (neg)
                max_age = -max_age;
            have_max_age = 1;
        }
        else if (eq_nocase(attr, "expires"))
        {
            expires = parse_date(val);
            if (!expires)
                expires = 1;                        /* unreadable: treat as already gone */
        }
        else if (eq_nocase(attr, "secure"))
            c.secure = 1;
        else if (eq_nocase(attr, "httponly"))
            c.http_only = 1;
    }

    if ((c.secure && !secure_page) || (from_script && c.http_only))
        return;
    if ((starts_nocase(c.name, "__Secure-") || starts_nocase(c.name, "__Host-")) && !c.secure)
        return;

    unsigned int clock = now_seconds();
    int remove = 0;

    if (have_max_age)
    {
        if (max_age <= 0) remove = 1;
        else c.expires = clock + (unsigned int)max_age;
    }
    else if (expires)
    {
        if (clock && expires <= clock) remove = 1;
        else c.expires = expires;
    }

    /* Replace the same cookie (name + domain + path), or find a free slot. */
    int slot = -1, oldest = 0;
    for (int i = 0; i < MAX_COOKIES; i++)
    {
        struct cookie *k = &jar[i];
        if (k->used && str_eq(k->name, c.name) && str_eq(k->domain, c.domain) && str_eq(k->path, c.path))
        {
            if (from_script && k->http_only)
                return;
            slot = i;
            break;
        }
    }

    if (remove)
    {
        if (slot >= 0)
        {
            jar[slot].used = 0;
            if (jar[slot].expires)
            {
                dirty = 1;
                dirty_since = timer_ticks();
            }
        }
        return;
    }

    if (slot < 0)
    {
        for (int i = 0; i < MAX_COOKIES && slot < 0; i++)
            if (!jar[i].used)
                slot = i;
        if (slot < 0)
        {
            /* Full: the one that would run out first goes (session cookies before saved ones). */
            for (int i = 1; i < MAX_COOKIES; i++)
            {
                unsigned int a = jar[i].expires ? jar[i].expires : 1, b = jar[oldest].expires ? jar[oldest].expires : 1;
                if (a < b)
                    oldest = i;
            }
            slot = oldest;
        }
    }

    int was_saved = jar[slot].used && jar[slot].expires;
    c.used = 1;
    c.created = timer_ticks();
    jar[slot] = c;

    if (c.expires || was_saved)
    {
        dirty = 1;
        dirty_since = timer_ticks();
    }
}

/* "a=1; b=2" for a request to host/path. Scripts don't see HttpOnly ones. */
int cookies_header(const char *host, const char *path, int secure, int for_script, char *out, int max)
{
    unsigned int clock = now_seconds();
    int o = 0;

    load();
    out[0] = 0;

    /* Longer paths first, as browsers do: two passes are plenty. */
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < MAX_COOKIES; i++)
        {
            struct cookie *c = &jar[i];
            int long_path = str_len(c->path) > 1;

            if (!c->used || long_path != (pass == 0))
                continue;
            if (c->expires && clock && c->expires <= clock)
            {
                c->used = 0;
                continue;
            }
            if ((c->secure && !secure) || (for_script && c->http_only))
                continue;
            if (c->host_only ? !eq_nocase(host, c->domain) : !domain_match(host, c->domain))
                continue;
            if (!path_match(path[0] ? path : "/", c->path))
                continue;

            int need = str_len(c->name) + 1 + str_len(c->value) + (o ? 2 : 0);
            if (o + need >= max)
                return o;
            if (o)
            {
                out[o++] = ';';
                out[o++] = ' ';
            }
            str_copy(out + o, c->name, max - o);
            o += str_len(c->name);
            out[o++] = '=';
            str_copy(out + o, c->value, max - o);
            o += str_len(c->value);
        }

    return o;
}

/* Settings > Privacy: forget them all. */
void cookies_clear(void)
{
    load();
    for (int i = 0; i < MAX_COOKIES; i++)
        jar[i].used = 0;
    save();
}

int cookies_count(void)
{
    int n = 0;
    load();
    for (int i = 0; i < MAX_COOKIES; i++)
        n += jar[i].used;
    return n;
}

/* ---------- for page scripts (document.cookie), by page address ---------- */

static int split_url(const char *url, char *host, int host_max, const char **path)
{
    int secure = starts_nocase(url, "https://");
    const char *p = url;

    if (secure) p += 8;
    else if (starts_nocase(url, "http://")) p += 7;
    else return -1;

    int n = 0;
    while (*p && *p != '/' && *p != ':' && *p != '?' && *p != '#' && n < host_max - 1)
        host[n++] = (char)lower(*p++);
    host[n] = 0;
    while (*p && *p != '/' && *p != '?' && *p != '#')
        p++;
    *path = *p == '/' ? p : "/";
    return secure;
}

int cookies_for_url(const char *url, char *out, int max)
{
    char host[128];
    const char *path;
    int secure = split_url(url, host, sizeof(host), &path);

    out[0] = 0;
    if (secure < 0 || !host[0])
        return 0;
    return cookies_header(host, path, secure, 1, out, max);
}

void cookies_set_for_url(const char *url, const char *line)
{
    char host[128];
    const char *path;
    int secure = split_url(url, host, sizeof(host), &path);

    if (secure >= 0 && host[0])
        cookies_set(host, path, secure, line, 1);
}
