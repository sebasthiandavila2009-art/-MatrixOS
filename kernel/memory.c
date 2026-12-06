/*
 * MatrixOS memory manager
 *
 * 1. Reads the BIOS memory map the bootloader left at BOOT_INFO to find
 *    out how much RAM the computer has.
 * 2. Makes sure the A20 line is on (without it, every odd megabyte of
 *    memory is a mirror of the one below and the heap would corrupt
 *    itself).
 * 3. Runs a heap starting at 1MB: kmalloc() hands out blocks, kfree()
 *    gives them back. Free neighbours are merged so memory doesn't
 *    fragment into useless slivers.
 */
#include "../include/matrixos.h"

#define BOOT_INFO      0x8000
#define E820_MAX       32
#define E820_USABLE    1

extern char __bss_end[];
#define HEAP_START     ((((unsigned int)__bss_end) + 0xFFFF) & ~0xFFFFu)   /* after the kernel's variables (at 1MB) */
#define HEAP_MAX_END   0x40000000u       /* below the app window (APP_BASE) */
#define FALLBACK_END   0x400000          /* 4MB if the BIOS gave no map */
#define LOW_HEAP_START 0x30000           /* used only if A20 can't be enabled */
#define LOW_HEAP_END   0x80000

#define ALIGNMENT      16
#define BLOCK_MAGIC    0x4D584D4Du       /* 'MXMM' - catches bad kfree() calls */

struct e820_entry
{
    unsigned long long base;
    unsigned long long length;
    unsigned int type;
    unsigned int attributes;
} __attribute__((packed));

struct block
{
    unsigned int magic;
    unsigned int size;          /* bytes of payload after this header */
    unsigned int free;
    struct block *next;
};

static struct block *heap_first = 0;
static unsigned int heap_start = 0;
static unsigned int heap_end = 0;
static unsigned int total_ram_kb = 0;
static int a20_enabled = 0;


/* ---------- A20 ---------- */

/*
 * With A20 off, address 0x107DFE wraps around to 0x007DFE (the boot
 * sector signature). Write one and see if the other changes.
 */
static int a20_check(void)
{
    volatile unsigned short *low = (volatile unsigned short *)0x007DFE;
    volatile unsigned short *high = (volatile unsigned short *)0x107DFE;
    unsigned short saved_low = *low;
    unsigned short saved_high = *high;
    int enabled;

    *low = 0x1234;
    *high = 0xABCD;
    enabled = (*low == 0x1234);

    *high = saved_high;
    *low = saved_low;

    return enabled;
}

static void kbc_wait(void)
{
    for (int i = 0; i < 100000 && (inb(0x64) & 2); i++)
        ;
}

/* Old-fashioned way: ask the keyboard controller to open the gate. */
static void a20_enable_kbc(void)
{
    kbc_wait();
    outb(0x64, 0xD1);                   /* write output port */
    kbc_wait();
    outb(0x60, 0xDF);                   /* ...with the A20 bit set */
    kbc_wait();
}


/* ---------- memory map ---------- */

static void detect_memory(void)
{
    unsigned short count = *(volatile unsigned short *)BOOT_INFO;
    struct e820_entry *entries = (struct e820_entry *)(BOOT_INFO + 4);
    unsigned long long total = 0;

    if (count > E820_MAX)
        count = E820_MAX;

    heap_end = 0;

    for (int i = 0; i < count; i++)
    {
        struct e820_entry *e = &entries[i];

        if (e->type != E820_USABLE || !(e->attributes & 1))
            continue;

        total += e->length;

        /* The heap uses the usable region that contains 1MB. */
        unsigned long long end = e->base + e->length;

        if (e->base <= HEAP_START && end > HEAP_START + 0x10000)
        {
            heap_end = end > HEAP_MAX_END ? HEAP_MAX_END : (unsigned int)end;
        }
    }

    if (count == 0 || heap_end == 0)
    {
        /* No usable map: assume a small but safe amount of RAM. */
        heap_end = FALLBACK_END;
        total = FALLBACK_END;
    }

    total_ram_kb = (unsigned int)(total / 1024);
}


/* ---------- heap ---------- */

static unsigned int align_up(unsigned int value)
{
    return (value + ALIGNMENT - 1) & ~(unsigned int)(ALIGNMENT - 1);
}

void memory_init(void)
{
    detect_memory();

    a20_enabled = a20_check();

    if (!a20_enabled)
    {
        a20_enable_kbc();
        a20_enabled = a20_check();
    }

    if (a20_enabled)
    {
        heap_start = HEAP_START;
    }
    else
    {
        /* Can't trust memory above 1MB: use a small low-memory heap. */
        heap_start = LOW_HEAP_START;
        heap_end = LOW_HEAP_END;
    }

    heap_first = (struct block *)heap_start;
    heap_first->magic = BLOCK_MAGIC;
    heap_first->size = heap_end - heap_start - sizeof(struct block);
    heap_first->free = 1;
    heap_first->next = 0;
}

void *kmalloc(unsigned int size)
{
    if (size == 0 || !heap_first)
        return 0;

    size = align_up(size);

    for (struct block *b = heap_first; b; b = b->next)
    {
        if (!b->free || b->size < size)
            continue;

        /* Split off the rest if it's big enough to be useful. */
        if (b->size >= size + sizeof(struct block) + 64)
        {
            struct block *rest =
                (struct block *)((unsigned char *)(b + 1) + size);

            rest->magic = BLOCK_MAGIC;
            rest->size = b->size - size - sizeof(struct block);
            rest->free = 1;
            rest->next = b->next;

            b->size = size;
            b->next = rest;
        }

        b->free = 0;
        return b + 1;
    }

    return 0;   /* out of memory */
}

void *kzalloc(unsigned int size)
{
    unsigned char *p = kmalloc(size);

    if (p)
    {
        for (unsigned int i = 0; i < size; i++)
            p[i] = 0;
    }

    return p;
}

void kfree(void *pointer)
{
    if (!pointer)
        return;

    struct block *b = (struct block *)pointer - 1;

    if (b->magic != BLOCK_MAGIC || b->free)
        return;     /* not ours, or already freed: ignore */

    b->free = 1;

    /* Merge every run of neighbouring free blocks. */
    for (struct block *cur = heap_first; cur; cur = cur->next)
    {
        while (cur->free && cur->next && cur->next->free)
        {
            cur->size += sizeof(struct block) + cur->next->size;
            cur->next = cur->next->next;
        }
    }
}

/* ---------- statistics ---------- */

unsigned int memory_total_kb(void)
{
    return total_ram_kb;
}

void memory_heap_stats(unsigned int *used, unsigned int *free_bytes)
{
    unsigned int u = 0;
    unsigned int f = 0;

    for (struct block *b = heap_first; b; b = b->next)
    {
        if (b->free)
            f += b->size;
        else
            u += b->size;
    }

    *used = u;
    *free_bytes = f;
}

int memory_a20_enabled(void)
{
    return a20_enabled;
}

/*
 * Allocate memory starting on an `align` boundary (a power of two).
 * *raw gets the pointer to pass to kfree() later.
 */
void *kmalloc_aligned(unsigned int size, unsigned int align, void **raw)
{
    unsigned char *p = kmalloc(size + align);

    *raw = p;

    if (!p)
        return 0;

    unsigned int a = ((unsigned int)p + align - 1) & ~(align - 1);
    return (void *)a;
}
