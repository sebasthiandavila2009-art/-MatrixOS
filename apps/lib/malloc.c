/*
 * malloc / free / realloc for apps that need a general heap (the video
 * decoders). The app hands over a piece of its memory with heap_init();
 * blocks are kept in a list in address order and merged when freed.
 */
#include "../matrix.h"
#include "video.h"

struct chunk
{
    u32 size;                   /* bytes after this header */
    u32 used;
    struct chunk *next;
    u32 pad;
};

static struct chunk *first_chunk = 0;

void heap_init(void *memory, u32 bytes)
{
    first_chunk = (struct chunk *)(((u32)memory + 15) & ~15u);
    first_chunk->size = bytes - 32;
    first_chunk->used = 0;
    first_chunk->next = 0;
}

void *malloc(unsigned long n)
{
    u32 want = ((u32)n + 15) & ~15u;
    if (!want)
        want = 16;

    for (struct chunk *c = first_chunk; c; c = c->next)
    {
        if (c->used || c->size < want)
            continue;

        /* Split off what's left, if it's worth it. */
        if (c->size >= want + sizeof(struct chunk) + 64)
        {
            struct chunk *rest = (struct chunk *)((char *)(c + 1) + want);
            rest->size = c->size - want - sizeof(struct chunk);
            rest->used = 0;
            rest->next = c->next;
            c->next = rest;
            c->size = want;
        }
        c->used = 1;
        return c + 1;
    }
    return 0;
}

void free(void *p)
{
    if (!p)
        return;

    struct chunk *c = (struct chunk *)p - 1;
    c->used = 0;

    /* Merge free neighbours (one pass over the list). */
    for (struct chunk *a = first_chunk; a; a = a->next)
        while (!a->used && a->next && !a->next->used &&
               (char *)(a + 1) + a->size == (char *)a->next)
        {
            a->size += sizeof(struct chunk) + a->next->size;
            a->next = a->next->next;
        }
}

void *realloc(void *p, unsigned long n)
{
    if (!p)
        return malloc(n);

    struct chunk *c = (struct chunk *)p - 1;
    if (c->size >= n)
        return p;

    void *q = malloc(n);
    if (!q)
        return 0;

    unsigned char *d = q, *s = p;
    for (u32 i = 0; i < c->size; i++)
        d[i] = s[i];
    free(p);
    return q;
}

void *calloc(unsigned long count, unsigned long size)
{
    unsigned long n = count * size;
    unsigned char *p = malloc(n);
    if (p)
        for (unsigned long i = 0; i < n; i++)
            p[i] = 0;
    return p;
}
