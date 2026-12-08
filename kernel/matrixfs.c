/*
 * MatrixOS MatrixFS 2
 *
 * A real block filesystem on the hard disk:
 *
 *   - up to 2048 files and folders, each pointing at its folder by
 *     number, so folders can be nested without name mix-ups
 *   - files stored in 4KB blocks: 12 direct blocks, then one block listing
 *     further blocks (up to ~4MB); bigger files (videos) list *lists* of
 *     blocks instead ("big" files, 4.9), up to the whole disk
 *   - every change is written to disk straight away
 *
 * On-disk layout, starting at sector FS_START (a block is 4KB = 8 sectors):
 *
 *   block 0           superblock ("MXF2", sizes)
 *   block 1           block bitmap (1 bit per block, 1 = used)
 *   blocks 2..65      inode table: 2048 inodes x 128 bytes
 *   blocks 66..       file contents and block lists
 *
 * Inode 0 is the top folder ("/"). Files from MatrixFS 1 (sector 1024)
 * are copied over the first time MatrixFS 2 starts. Without a disk,
 * everything works the same, in memory only.
 */
#include "../include/matrixos.h"

#define SECTOR          512
#define BLOCK           4096
#define SECTORS_PER_BLOCK (BLOCK / SECTOR)
#define FS_START        16384           /* sector: 8MB into the disk */
#define FS_VERSION      2
#define MAX_INODES      2048
#define MAX_BLOCKS      (BLOCK * 8)     /* one bitmap block = 128MB */
#define BITMAP_BLOCK    1
#define INODE_BLOCK     2
#define INODE_BLOCKS    (MAX_INODES * 128 / BLOCK)
#define FIRST_DATA      (INODE_BLOCK + INODE_BLOCKS)
#define DIRECT          12
#define PER_INDIRECT    (BLOCK / 4)
#define MAX_FILE_BLOCKS (DIRECT + PER_INDIRECT)          /* a normal file */
#define MAX_BIG_BLOCKS  (DIRECT + PER_INDIRECT * PER_INDIRECT)   /* a big file */
#define CACHE_LIMIT     (4u * 1024 * 1024)      /* bigger files are read in pieces, not kept */
#define MEMORY_BLOCKS   2048            /* 8MB "disk" without a real one */

#define V1_START        1024            /* MatrixFS 1, for migration */

#define TYPE_FILE 1
#define TYPE_DIR  2
#define FLAG_PROTECTED 1                /* built-in folders */

struct superblock
{
    char magic[4];                      /* "MXF2" */
    unsigned int version;
    unsigned int block_count;
    unsigned int inode_count;
} __attribute__((packed));

struct inode
{
    unsigned char used;
    unsigned char type;
    unsigned char flags;
    unsigned char big;                  /* 1: indirect lists lists of blocks */
    unsigned int size;
    unsigned int parent;
    unsigned int direct[DIRECT];
    unsigned int indirect;
    char name[FS_NAME_MAX];
} __attribute__((packed));              /* 128 bytes */

static struct inode *inodes = 0;        /* whole table, kept in memory */
static unsigned char *bitmap = 0;       /* one block */
static char *cache[MAX_INODES];         /* file contents read so far */
static unsigned int block_count = 0;
static int on_disk = 0;
static int disk_error = 0;
static int ready = 0;
static unsigned char *memory_disk = 0;  /* without a disk */


/* ========================================
   Small helpers
   ======================================== */

static void copy_name(char *dst, const char *src)
{
    int i = 0;

    while (src[i] && i < FS_NAME_MAX - 1)
    {
        dst[i] = src[i];
        i++;
    }

    while (i < FS_NAME_MAX)
        dst[i++] = 0;
}

static int same(const char *a, const char *b)
{
    while (*a && *a == *b)
    {
        a++;
        b++;
    }

    return *a == *b;
}

static int same_nocase(const char *a, const char *b)
{
    while (*a && *b)
    {
        char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a;
        char y = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;

        if (x != y)
            return 0;
        a++;
        b++;
    }

    return *a == 0 && *b == 0;
}

static unsigned int length(const char *s)
{
    unsigned int n = 0;

    while (s[n])
        n++;

    return n;
}

static void zero(void *p, unsigned int n)
{
    unsigned char *b = p;

    while (n--)
        *b++ = 0;
}

static void copy(void *dst, const void *src, unsigned int n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;

    while (n--)
        *d++ = *s++;
}

static int valid(int i)
{
    return inodes && i >= 0 && i < MAX_INODES && inodes[i].used;
}

static int good_name(const char *name)
{
    if (!name || !name[0])
        return 0;

    for (int k = 0; name[k]; k++)
        if (name[k] == '/')
            return 0;                   /* "/" separates folders in paths */

    return !same(name, ".") && !same(name, "..");
}


/* ========================================
   Block I/O
   ======================================== */

static int read_block(unsigned int block, void *buf)
{
    if (block >= block_count)
        return 0;

    if (!on_disk)
    {
        copy(buf, memory_disk + block * BLOCK, BLOCK);
        return 1;
    }

    return ata_read(FS_START + block * SECTORS_PER_BLOCK, SECTORS_PER_BLOCK, buf);
}

/* Write part of a block: count sectors starting at sector `first` in it. */
static int write_part(unsigned int block, unsigned int first, unsigned int count,
                      const void *buf)
{
    if (block >= block_count)
        return 0;

    if (!on_disk)
    {
        copy(memory_disk + block * BLOCK + first * SECTOR, buf, count * SECTOR);
        return 1;
    }

    if (!ata_write(FS_START + block * SECTORS_PER_BLOCK + first, count, buf))
    {
        disk_error = 1;
        return 0;
    }

    return 1;
}

static int write_block(unsigned int block, const void *buf)
{
    return write_part(block, 0, SECTORS_PER_BLOCK, buf);
}

/* The inode table has 4 inodes per sector: write just that sector. */
static void save_inode(int i)
{
    unsigned int sector = (unsigned int)i / 4;

    write_part(INODE_BLOCK + sector / SECTORS_PER_BLOCK, sector % SECTORS_PER_BLOCK, 1,
               &inodes[i - i % 4]);
}

static void save_bitmap(void)
{
    write_block(BITMAP_BLOCK, bitmap);
}


/* ========================================
   Block allocation
   ======================================== */

static int block_used(unsigned int b)
{
    return bitmap[b / 8] & (1 << (b % 8));
}

static void set_block(unsigned int b, int used)
{
    if (b >= block_count)
        return;

    if (used)
        bitmap[b / 8] |= (unsigned char)(1 << (b % 8));
    else
        bitmap[b / 8] &= (unsigned char)~(1 << (b % 8));
}

static unsigned int free_blocks(void)
{
    unsigned int n = 0;

    for (unsigned int b = FIRST_DATA; b < block_count; b++)
        if (!block_used(b))
            n++;

    return n;
}

static unsigned int next_free = FIRST_DATA;

static unsigned int allocate_block(void)
{
    for (unsigned int k = 0; k < block_count - FIRST_DATA; k++)
    {
        unsigned int b = next_free;

        next_free = next_free + 1 < block_count ? next_free + 1 : FIRST_DATA;

        if (!block_used(b))
        {
            set_block(b, 1);
            return b;
        }
    }

    return 0;
}

static unsigned int block_of(int i, unsigned int k);

/* How many list blocks a file of `blocks` blocks needs. */
static unsigned int list_blocks(unsigned int blocks, int big)
{
    if (blocks <= DIRECT)
        return 0;
    if (!big)
        return 1;
    return 1 + (blocks - DIRECT + PER_INDIRECT - 1) / PER_INDIRECT;
}

/* How many blocks a file currently holds (contents + block lists). */
static unsigned int blocks_held(int i)
{
    unsigned int blocks = (inodes[i].size + BLOCK - 1) / BLOCK;

    return blocks + (inodes[i].indirect ? list_blocks(blocks, inodes[i].big) : 0);
}

/* Free the data blocks in a list block (and, for a list of lists, the lists too). */
static void release_list(unsigned int block, int depth)
{
    unsigned int *list = kmalloc(BLOCK);

    if (list && read_block(block, list))
        for (int k = 0; k < PER_INDIRECT; k++)
            if (list[k] >= FIRST_DATA && list[k] < block_count)
            {
                if (depth > 1)
                    release_list(list[k], depth - 1);
                set_block(list[k], 0);
            }

    kfree(list);
}

/* Give back every block a file uses. */
static void release_blocks(int i)
{
    struct inode *n = &inodes[i];

    for (int k = 0; k < DIRECT; k++)
    {
        if (n->direct[k])
            set_block(n->direct[k], 0);
        n->direct[k] = 0;
    }

    if (n->indirect)
    {
        release_list(n->indirect, n->big ? 2 : 1);
        set_block(n->indirect, 0);
        n->indirect = 0;
    }

    n->big = 0;
    n->size = 0;
    block_of(-1, 0);                    /* its lists are gone */
}

/* The disk block holding block k of file i (0 = none). Keeps the last list read. */
static unsigned int block_of(int i, unsigned int k)
{
    static unsigned int list[PER_INDIRECT];
    static unsigned int list_at = 0;            /* which list block is in `list` */
    static unsigned int top[PER_INDIRECT];
    static unsigned int top_at = 0;
    if (i < 0)
    {
        list_at = top_at = 0;           /* forget_lists() */
        return 0;
    }

    struct inode *n = &inodes[i];

    if (k < DIRECT)
        return n->direct[k];
    if (!n->indirect)
        return 0;

    k -= DIRECT;
    unsigned int list_block = n->indirect;

    if (n->big)
    {
        if (k / PER_INDIRECT >= PER_INDIRECT)
            return 0;
        if (top_at != n->indirect)
        {
            if (!read_block(n->indirect, top))
                return 0;
            top_at = n->indirect;
        }
        list_block = top[k / PER_INDIRECT];
        k %= PER_INDIRECT;
        if (list_block < FIRST_DATA)
            return 0;
    }
    else if (k >= PER_INDIRECT)
        return 0;

    if (list_at != list_block)
    {
        if (!read_block(list_block, list))
            return 0;
        list_at = list_block;
    }
    return list[k];
}

/* After a file's lists change, the remembered lists may be out of date. */
static void forget_lists(void)
{
    block_of(-1, 0);
}

/* ========================================
   File contents
   ======================================== */

/* Read a whole file into memory (cached, unless it's big). Always NUL-terminated. */
static char *load(int i)
{
    if (cache[i])
        return cache[i];

    struct inode *n = &inodes[i];
    unsigned int blocks = (n->size + BLOCK - 1) / BLOCK;
    char *data = kmalloc(blocks * BLOCK + 1);

    if (!data)
        return 0;

    for (unsigned int k = 0; k < blocks; k++)
    {
        unsigned int b = block_of(i, k);

        if (b < FIRST_DATA || !read_block(b, data + k * BLOCK))
            zero(data + k * BLOCK, BLOCK);
    }

    data[n->size] = 0;
    if (n->size <= CACHE_LIMIT)
        cache[i] = data;
    else
    {
        /* Too big to keep: the caller gets it once (kept until the next big read). */
        static char *last_big = 0;
        kfree(last_big);
        last_big = data;
    }
    return data;
}

/* Part of a file: bytes [offset, offset + max) into buf. Returns how many. */
int matrixfs_read_at(int i, unsigned int offset, void *buf, unsigned int max)
{
    if (!valid(i) || inodes[i].type != TYPE_FILE || offset >= inodes[i].size)
        return 0;

    unsigned int size = inodes[i].size;
    if (max > size - offset)
        max = size - offset;

    if (cache[i])
    {
        copy(buf, cache[i] + offset, max);
        return (int)max;
    }

    unsigned char *block = kmalloc(BLOCK);
    if (!block)
        return 0;

    unsigned char *out = buf;
    unsigned int done = 0;

    while (done < max)
    {
        unsigned int at = offset + done;
        unsigned int k = at / BLOCK, in = at % BLOCK;
        unsigned int chunk = BLOCK - in < max - done ? BLOCK - in : max - done;
        unsigned int b = block_of(i, k);

        if (b < FIRST_DATA || !read_block(b, block))
            zero(block, BLOCK);
        copy(out + done, block + in, chunk);
        done += chunk;
    }

    kfree(block);
    return (int)done;
}

int matrixfs_write_bytes(int i, const void *bytes, unsigned int size)
{
    if (!valid(i) || inodes[i].type != TYPE_FILE)
        return 0;

    struct inode *n = &inodes[i];
    unsigned int blocks = (size + BLOCK - 1) / BLOCK;
    int big = blocks > MAX_FILE_BLOCKS;
    unsigned int needed = blocks + list_blocks(blocks, big);

    if (blocks > MAX_BIG_BLOCKS || needed > free_blocks() + blocks_held(i))
        return 0;                       /* too big, or the disk is full */

    unsigned char *block = kmalloc(BLOCK);
    unsigned int *list = blocks > DIRECT ? kmalloc(BLOCK) : 0;
    unsigned int *top = big ? kmalloc(BLOCK) : 0;
    char *copy_of = size <= CACHE_LIMIT ? kmalloc(size + 1) : 0;

    if (!block || (size <= CACHE_LIMIT && !copy_of) || (blocks > DIRECT && !list) || (big && !top))
    {
        kfree(block);
        kfree(list);
        kfree(top);
        kfree(copy_of);
        return 0;
    }

    release_blocks(i);
    forget_lists();

    if (list)
        zero(list, BLOCK);
    if (top)
        zero(top, BLOCK);

    const unsigned char *src = bytes;
    unsigned int list_block = 0;

    for (unsigned int k = 0; k < blocks; k++)
    {
        unsigned int b = allocate_block();
        unsigned int chunk = size - k * BLOCK < BLOCK ? size - k * BLOCK : BLOCK;

        copy(block, src + k * BLOCK, chunk);
        zero(block + chunk, BLOCK - chunk);
        write_block(b, block);

        if (k < DIRECT)
            n->direct[k] = b;
        else if (!big)
            list[k - DIRECT] = b;
        else
        {
            /* Big: lists of 1024 blocks, each listed in the top block. */
            unsigned int j = k - DIRECT;
            list[j % PER_INDIRECT] = b;
            if (j % PER_INDIRECT == PER_INDIRECT - 1 || k == blocks - 1)
            {
                list_block = allocate_block();
                write_block(list_block, list);
                top[j / PER_INDIRECT] = list_block;
                zero(list, BLOCK);
            }
        }
    }

    if (list && !big)
    {
        n->indirect = allocate_block();
        write_block(n->indirect, list);
    }
    if (big)
    {
        n->indirect = allocate_block();
        write_block(n->indirect, top);
    }

    n->size = size;
    n->big = (unsigned char)big;
    kfree(block);
    kfree(list);
    kfree(top);

    save_inode(i);
    save_bitmap();

    /* Keep the new contents cached (not big ones). */
    kfree(cache[i]);
    cache[i] = 0;
    if (copy_of)
    {
        copy(copy_of, src, size);
        copy_of[size] = 0;
        cache[i] = copy_of;
    }
    return 1;
}

int matrixfs_write(int i, const char *text)
{
    if (!text)
        text = "";

    return matrixfs_write_bytes(i, text, length(text));
}


/* ========================================
   Creating, formatting, mounting
   ======================================== */

static int new_inode(int parent, const char *name, int type, int flags)
{
    for (int i = 1; i < MAX_INODES; i++)
    {
        if (inodes[i].used)
            continue;

        zero(&inodes[i], sizeof(inodes[i]));
        inodes[i].used = 1;
        inodes[i].type = (unsigned char)type;
        inodes[i].flags = (unsigned char)flags;
        inodes[i].parent = (unsigned int)parent;
        copy_name(inodes[i].name, name);
        save_inode(i);
        return i;
    }

    return -1;
}

static void format(void)
{
    unsigned char *block = kmalloc(BLOCK);

    zero(inodes, MAX_INODES * sizeof(struct inode));
    zero(bitmap, BLOCK);

    for (unsigned int b = 0; b < FIRST_DATA; b++)
        set_block(b, 1);

    /* Inode 0: the top folder. */
    inodes[0].used = 1;
    inodes[0].type = TYPE_DIR;
    inodes[0].flags = FLAG_PROTECTED;
    copy_name(inodes[0].name, "/");

    for (int b = 0; b < INODE_BLOCKS; b++)
        write_block(INODE_BLOCK + b, (unsigned char *)inodes + b * BLOCK);

    save_bitmap();

    /* The superblock goes last: until it's there, the disk isn't "MXF2". */
    if (block)
    {
        struct superblock *sb = (struct superblock *)block;

        zero(block, BLOCK);
        sb->magic[0] = 'M'; sb->magic[1] = 'X'; sb->magic[2] = 'F'; sb->magic[3] = '2';
        sb->version = FS_VERSION;
        sb->block_count = block_count;
        sb->inode_count = MAX_INODES;
        write_block(0, block);
        kfree(block);
    }
}

static int mount(void)
{
    unsigned char *block = kmalloc(BLOCK);
    struct superblock *sb = (struct superblock *)block;
    int ok = 0;

    if (block && read_block(0, block) &&
        sb->magic[0] == 'M' && sb->magic[1] == 'X' && sb->magic[2] == 'F' && sb->magic[3] == '2' &&
        sb->version == FS_VERSION && sb->inode_count == MAX_INODES &&
        sb->block_count > FIRST_DATA && sb->block_count <= block_count)
    {
        /* A disk that got bigger since: the extra space is simply free. */
        ok = read_block(BITMAP_BLOCK, bitmap);

        for (int b = 0; b < INODE_BLOCKS && ok; b++)
            ok = read_block(INODE_BLOCK + b, (unsigned char *)inodes + b * BLOCK);

        if (ok && sb->block_count < block_count)
        {
            for (unsigned int b = sb->block_count; b < block_count; b++)
                set_block(b, 0);

            sb->block_count = block_count;
            write_block(0, block);
            save_bitmap();
        }
    }

    kfree(block);

    if (!ok)
        return 0;

    /* Never trust what's on disk blindly. */
    inodes[0].used = 1;
    inodes[0].type = TYPE_DIR;

    for (int i = 0; i < MAX_INODES; i++)
    {
        inodes[i].name[FS_NAME_MAX - 1] = 0;

        if (inodes[i].parent >= MAX_INODES || (int)inodes[i].parent == i)
            inodes[i].parent = 0;

        if (inodes[i].big > 1)
            inodes[i].big = 0;
        if ((inodes[i].size + BLOCK - 1) / BLOCK > (unsigned int)(inodes[i].big ? MAX_BIG_BLOCKS : MAX_FILE_BLOCKS))
            inodes[i].size = 0;
    }

    return 1;
}

/* Copy files from MatrixFS 1 (64 entries at sector 1024), if there are any. */
static int import_v1(void)
{
    struct v1_entry
    {
        unsigned char used, directory, reserved[2];
        unsigned int size;
        char name[32];
        char parent[32];
        unsigned char padding[56];
    } __attribute__((packed));

    unsigned char *table = kmalloc(SECTOR * 17);
    char *data = kmalloc(4096);
    int imported = 0;

    if (!on_disk || !table || !data || !ata_read(V1_START, 17, table) ||
        table[0] != 'M' || table[1] != 'X' || table[2] != 'F' || table[3] != 'S')
    {
        kfree(table);
        kfree(data);
        return 0;
    }

    struct v1_entry *old = (struct v1_entry *)(table + SECTOR);
    int mapped[64];

    for (int i = 0; i < 64; i++)
    {
        mapped[i] = -1;
        old[i].name[31] = 0;
        old[i].parent[31] = 0;
    }

    /* Top level first, then whatever is inside, until nothing new appears. */
    for (int round = 0; round < 64; round++)
    {
        int progress = 0;

        for (int i = 0; i < 64; i++)
        {
            if (!old[i].used || mapped[i] >= 0 || !good_name(old[i].name))
                continue;

            int parent = -1;

            if (same(old[i].parent, "/"))
                parent = 0;
            else
                for (int j = 0; j < 64 && parent < 0; j++)
                    if (mapped[j] >= 0 && old[j].directory && same(old[j].name, old[i].parent))
                        parent = mapped[j];

            if (parent < 0)
                continue;

            int existing = matrixfs_find(parent, old[i].name);

            if (old[i].directory)
                mapped[i] = existing >= 0 ? existing
                                          : new_inode(parent, old[i].name, TYPE_DIR, 0);
            else if (existing < 0)
            {
                unsigned int size = old[i].size > 4095 ? 4095 : old[i].size;

                mapped[i] = new_inode(parent, old[i].name, TYPE_FILE, 0);

                if (mapped[i] >= 0 && size && ata_read(V1_START + 17 + i * 8, 8, data))
                    matrixfs_write_bytes(mapped[i], data, size);
            }

            progress = 1;

            if (mapped[i] < 0)
                mapped[i] = 0x7FFFFFFF;     /* couldn't copy: don't retry */
            else
                imported++;
        }

        if (!progress)
            break;
    }

    kfree(table);
    kfree(data);
    return imported;
}

static int folder(int parent, const char *name, int flags)
{
    int i = matrixfs_find(parent, name);

    if (i < 0)
        i = new_inode(parent, name, TYPE_DIR, flags);
    else if (flags && (inodes[i].type != TYPE_DIR || !(inodes[i].flags & flags)))
    {
        inodes[i].type = TYPE_DIR;
        inodes[i].flags |= (unsigned char)flags;
        save_inode(i);
    }

    return i;
}

static void create_defaults(int welcome)
{
    int system = folder(0, "System", FLAG_PROTECTED);
    int documents = folder(0, "Documents", FLAG_PROTECTED);
    folder(0, "Downloads", FLAG_PROTECTED);

    if (!welcome)
        return;

    if (documents >= 0 && matrixfs_find(documents, "Welcome.txt") < 0)
        matrixfs_create_file(documents, "Welcome.txt",
            "Welcome to MatrixOS!\n\n"
            "Open files from the Files app, type to edit them and press Save.\n"
            "Folders can go inside folders, and files can be up to 4MB.");

    if (system >= 0 && matrixfs_find(system, "About MatrixOS.txt") < 0)
        matrixfs_create_file(system, "About MatrixOS.txt",
            "MatrixOS is an independent operating system by MatrixOS Co.\n"
            "Storage: MatrixFS 2.");
}

void matrixfs_init(void)
{
    if (ready)
        return;

    ready = 1;
    inodes = kmalloc(MAX_INODES * sizeof(struct inode));
    bitmap = kmalloc(BLOCK);

    if (!inodes || !bitmap)
        kernel_panic("NOT ENOUGH MEMORY FOR FILES", 0);

    for (int i = 0; i < MAX_INODES; i++)
        cache[i] = 0;

    unsigned int disk = ata_present() ? ata_sector_count() : 0;

    if (disk >= FS_START + (FIRST_DATA + 256) * SECTORS_PER_BLOCK)
    {
        on_disk = 1;
        block_count = (disk - FS_START) / SECTORS_PER_BLOCK;

        if (block_count > MAX_BLOCKS)
            block_count = MAX_BLOCKS;

        if (mount())
        {
            create_defaults(0);         /* in case one went missing */
            return;
        }

        format();
        create_defaults(import_v1() == 0);
        return;
    }

    /* No disk (or one too small): keep everything in memory. */
    on_disk = 0;
    block_count = MEMORY_BLOCKS;
    memory_disk = kmalloc(MEMORY_BLOCKS * BLOCK);

    if (!memory_disk)
        kernel_panic("NOT ENOUGH MEMORY FOR FILES", 1);

    format();
    create_defaults(1);
}


/* ========================================
   Public API
   ======================================== */

int matrixfs_disk_status(void)
{
    if (!on_disk)
        return 0;

    return disk_error ? -1 : 1;
}

int matrixfs_find(int dir, const char *name)
{
    if (!valid(dir) || !name)
        return -1;

    for (int i = 1; i < MAX_INODES; i++)
        if (inodes[i].used && (int)inodes[i].parent == dir && same(inodes[i].name, name))
            return i;

    return -1;
}

int matrixfs_list(int dir, int *results, int max)
{
    int n = 0;

    if (!valid(dir))
        return 0;

    for (int i = 1; i < MAX_INODES && n < max; i++)
        if (inodes[i].used && (int)inodes[i].parent == dir)
            results[n++] = i;

    return n;
}

static int create(int dir, const char *name, int type)
{
    if (!valid(dir) || inodes[dir].type != TYPE_DIR || !good_name(name))
        return -1;

    if (matrixfs_find(dir, name) >= 0)
        return -1;

    return new_inode(dir, name, type, 0);
}

int matrixfs_create_file(int dir, const char *name, const char *data)
{
    int i = create(dir, name, TYPE_FILE);

    if (i >= 0 && data && data[0] && !matrixfs_write(i, data))
    {
        matrixfs_delete(i);
        return -1;
    }

    return i;
}

int matrixfs_create_directory(int dir, const char *name)
{
    return create(dir, name, TYPE_DIR);
}

/* Is anything protected at or inside i? */
static int holds_protected(int i, int depth)
{
    if (inodes[i].flags & FLAG_PROTECTED)
        return 1;

    if (inodes[i].type != TYPE_DIR || depth > 64)
        return 0;

    for (int k = 1; k < MAX_INODES; k++)
        if (inodes[k].used && (int)inodes[k].parent == i && k != i && holds_protected(k, depth + 1))
            return 1;

    return 0;
}

static void remove_tree(int i, int depth)
{
    if (inodes[i].type == TYPE_DIR && depth < 64)
        for (int k = 1; k < MAX_INODES; k++)
            if (inodes[k].used && (int)inodes[k].parent == i && k != i)
                remove_tree(k, depth + 1);

    release_blocks(i);
    kfree(cache[i]);
    cache[i] = 0;
    zero(&inodes[i], sizeof(inodes[i]));
    save_inode(i);
}

/* Folders go with everything inside them. */
int matrixfs_delete(int i)
{
    if (!valid(i) || i == 0 || holds_protected(i, 0))
        return 0;

    remove_tree(i, 0);
    save_bitmap();
    return 1;
}

int matrixfs_rename(int i, const char *name)
{
    if (!valid(i) || i == 0 || (inodes[i].flags & FLAG_PROTECTED) || !good_name(name))
        return 0;

    int other = matrixfs_find((int)inodes[i].parent, name);

    if (other >= 0 && other != i)
        return 0;

    copy_name(inodes[i].name, name);
    save_inode(i);
    return 1;
}

/* Move a file or folder into another folder (keeps its name). */
int matrixfs_move(int i, int dir)
{
    if (!valid(i) || i == 0 || !valid(dir) || inodes[dir].type != TYPE_DIR ||
        (inodes[i].flags & FLAG_PROTECTED))
        return 0;

    if ((int)inodes[i].parent == dir)
        return 1;

    /* Not into itself, or a folder inside it. */
    for (int at = dir, k = 0; k < MAX_INODES; k++)
    {
        if (at == i)
            return 0;
        if (at == 0)
            break;
        at = (int)inodes[at].parent;
    }

    if (matrixfs_find(dir, inodes[i].name) >= 0)
        return 0;

    inodes[i].parent = (unsigned int)dir;
    save_inode(i);
    return 1;
}

int matrixfs_is_directory(int i)
{
    return valid(i) && inodes[i].type == TYPE_DIR;
}

int matrixfs_is_protected(int i)
{
    return valid(i) && (inodes[i].flags & FLAG_PROTECTED);
}

const char *matrixfs_name(int i)
{
    return valid(i) ? inodes[i].name : "";
}

int matrixfs_parent(int i)
{
    return valid(i) ? (int)inodes[i].parent : 0;
}

int matrixfs_size(int i)
{
    return valid(i) ? (int)inodes[i].size : 0;
}

const char *matrixfs_read(int i)
{
    if (!valid(i) || inodes[i].type != TYPE_FILE)
        return "";

    char *data = load(i);
    return data ? data : "";
}

/* "/Documents/Work" for a folder or file, "/" for the top. */
void matrixfs_path(int i, char *out, int max)
{
    int chain[32];
    int depth = 0;
    int n = 0;

    while (valid(i) && i != 0 && depth < 32)
    {
        chain[depth++] = i;
        i = (int)inodes[i].parent;
    }

    if (depth == 0 && max > 1)
        out[n++] = '/';

    for (int d = depth - 1; d >= 0 && n < max - 1; d--)
    {
        out[n++] = '/';

        for (const char *s = inodes[chain[d]].name; *s && n < max - 1; s++)
            out[n++] = *s;
    }

    out[n] = 0;
}

/*
 * Follow a path from a folder: "Work", "Work/2026", "/Documents", "..",
 * "." - upper/lower case doesn't matter. -1 if it doesn't exist.
 */
int matrixfs_resolve(int start, const char *path)
{
    int at = path[0] == '/' ? 0 : start;
    char part[FS_NAME_MAX];

    if (!valid(at))
        return -1;

    while (*path)
    {
        while (*path == '/')
            path++;

        int n = 0;

        while (*path && *path != '/')
        {
            if (n < FS_NAME_MAX - 1)
                part[n++] = *path;
            path++;
        }

        part[n] = 0;

        if (n == 0 || same(part, "."))
            continue;

        if (same(part, ".."))
        {
            at = (int)inodes[at].parent;
            continue;
        }

        if (inodes[at].type != TYPE_DIR)
            return -1;

        int found = matrixfs_find(at, part);

        for (int i = 1; i < MAX_INODES && found < 0; i++)
            if (inodes[i].used && (int)inodes[i].parent == at && same_nocase(inodes[i].name, part))
                found = i;

        if (found < 0)
            return -1;

        at = found;
    }

    return at;
}

void matrixfs_stats(int *used, int *max_entries, unsigned int *bytes_used, unsigned int *bytes_total)
{
    int u = 0;

    for (int i = 1; i < MAX_INODES; i++)
        if (inodes && inodes[i].used)
            u++;

    *used = u;
    *max_entries = MAX_INODES - 1;
    *bytes_total = (block_count - FIRST_DATA) * BLOCK;
    *bytes_used = *bytes_total - free_blocks() * BLOCK;
}
