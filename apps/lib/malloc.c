/*
 * malloc / free / realloc for apps that need a general heap (the video
 * decoders, JavaScript). The app hands over a piece of its memory with
 * heap_init().
 *
 * Small blocks (up to 2KB) come in 16-byte sizes, each size with its own
 * list of freed blocks, so they are fast to get and give back. Bigger
 * blocks are kept in a list in address order and merged when freed.
 * New memory comes off the end ("the top").
 */
typedef unsigned int u32;
typedef __SIZE_TYPE__ size_t;

#define SMALL_MAX  2048
#define CLASSES    (SMALL_MAX / 16)
#define HEAD       8
#define MAGIC      0x4D454D00u          /* "MEM" + class (0 = big) */

struct head
{
    u32 size;                   /* bytes after the header */
    u32 tag;
};

struct big_free
{
    struct head h;
    struct big_free *next;
};

static unsigned char *top, *end;
static void *small_free[CLASSES + 1];
static struct big_free *big_list;

void heap_init(void *memory, u32 bytes)
{
    top = (unsigned char *)(((u32)memory + 15) & ~15u);
    end = (unsigned char *)memory + bytes;
    for (int i = 0; i <= CLASSES; i++)
        small_free[i] = 0;
    big_list = 0;
}

static struct head *from_top(u32 size, u32 tag)
{
    struct head *h;

    if (!top || (u32)(end - top) < size + HEAD)
        return 0;
    h = (struct head *)top;
    top += size + HEAD;
    h->size = size;
    h->tag = tag;
    return h;
}

static struct head *big_get(u32 want)
{
    struct big_free **link = &big_list;

    for (struct big_free *b = big_list; b; link = &b->next, b = b->next)
    {
        if (b->h.size < want)
            continue;

        /* Split off what's left, if it's worth it. */
        if (b->h.size >= want + HEAD + SMALL_MAX)
        {
            struct big_free *rest = (struct big_free *)((unsigned char *)b + HEAD + want);
            rest->h.size = b->h.size - want - HEAD;
            rest->h.tag = MAGIC;
            rest->next = b->next;
            *link = rest;
            b->h.size = want;
        }
        else
            *link = b->next;
        b->h.tag = MAGIC;
        return &b->h;
    }
    return 0;
}

static void big_put(struct head *h)
{
    struct big_free *b = (struct big_free *)h;
    struct big_free *prev = 0, *next = big_list;

    while (next && next < b)
    {
        prev = next;
        next = next->next;
    }

    b->next = next;
    if (prev)
        prev->next = b;
    else
        big_list = b;

    /* Merge with the block after, then with the one before. */
    if (next && (unsigned char *)b + HEAD + b->h.size == (unsigned char *)next)
    {
        b->h.size += HEAD + next->h.size;
        b->next = next->next;
    }
    if (prev && (unsigned char *)prev + HEAD + prev->h.size == (unsigned char *)b)
    {
        prev->h.size += HEAD + b->h.size;
        prev->next = b->next;
        b = prev;
    }

    /* The last block before the top: give it back to the top. */
    if ((unsigned char *)b + HEAD + b->h.size == top)
    {
        top = (unsigned char *)b;
        if (big_list == b)
            big_list = b->next;
        else
        {
            struct big_free *p = big_list;
            while (p && p->next != b)
                p = p->next;
            if (p)
                p->next = b->next;
        }
    }
}

void *malloc(size_t n)
{
    u32 want = ((u32)n + 15) & ~15u;
    struct head *h;

    if (!want)
        want = 16;
    if ((u32)n > 0x7FFFFFF0u)
        return 0;

    if (want <= SMALL_MAX)
    {
        u32 c = want / 16;
        if (small_free[c])
        {
            void *p = small_free[c];
            small_free[c] = *(void **)p;
            return p;
        }
        h = from_top(want, MAGIC | c);
        if (!h)
        {
            h = big_get(want);
            if (!h)
                return 0;
            h->tag = MAGIC | c;
            if (h->size != want)
                h->tag = MAGIC;         /* bigger than its class: stays "big" */
        }
        return h + 1;
    }

    h = big_get(want);
    if (!h)
        h = from_top(want, MAGIC);
    return h ? h + 1 : 0;
}

void free(void *p)
{
    if (!p)
        return;

    struct head *h = (struct head *)p - 1;
    u32 c = h->tag & 0xFF;

    if ((h->tag & ~0xFFu) != MAGIC)
        return;                         /* not ours (or freed twice) */
    if (c)
    {
        *(void **)p = small_free[c];
        small_free[c] = p;
    }
    else
        big_put(h);
}

size_t malloc_usable_size(void *p)
{
    return p ? ((struct head *)p - 1)->size : 0;
}

void *realloc(void *p, size_t n)
{
    if (!p)
        return malloc(n);
    if (!n)
    {
        free(p);
        return 0;
    }

    struct head *h = (struct head *)p - 1;
    if (h->size >= n && (h->size <= SMALL_MAX || h->size / 2 <= n))
        return p;

    /* The last block before the top can just grow. */
    u32 want = ((u32)n + 15) & ~15u;
    if (!(h->tag & 0xFF) && (unsigned char *)p + h->size == top && (u32)(end - (unsigned char *)p) >= want)
    {
        top = (unsigned char *)p + want;
        h->size = want;
        return p;
    }

    void *q = malloc(n);
    if (!q)
        return 0;

    u32 copy = h->size < n ? h->size : (u32)n;
    unsigned char *d = q, *s = p;
    u32 words = copy / 4;
    u32 *dw = (u32 *)d, *sw = (u32 *)s;
    for (u32 i = 0; i < words; i++)
        dw[i] = sw[i];
    for (u32 i = words * 4; i < copy; i++)
        d[i] = s[i];
    free(p);
    return q;
}

void *calloc(size_t count, size_t size)
{
    unsigned long long total = (unsigned long long)count * size;
    if (total > 0x7FFFFFF0u)
        return 0;

    u32 n = (u32)total;
    unsigned char *p = malloc(n);
    if (p)
    {
        u32 *w = (u32 *)p;
        for (u32 i = 0; i < n / 4; i++)
            w[i] = 0;
        for (u32 i = n / 4 * 4; i < n; i++)
            p[i] = 0;
    }
    return p;
}
