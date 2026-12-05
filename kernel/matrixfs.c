/*
 * MatrixOS MatrixFS
 * Version 0.3 - Saved to disk
 *
 * Files live in memory while MatrixOS runs, and every change is written
 * straight to the hard disk, so they're still there after a restart.
 * Without a disk (or on a disk error) everything still works in memory.
 *
 * On-disk layout (sectors are 512 bytes, LBA = sector number):
 *
 *   FS_START            superblock: magic "MXFS", version, sizes
 *   FS_START + 1 ..     entry table: 64 entries x 128 bytes (16 sectors)
 *   DATA_START ..       one 4KB slot (8 sectors) of file data per entry
 *
 * The kernel occupies sectors 1..1000, so the filesystem starts at 1024.
 */
#include "../include/matrixos.h"

#define MATRIXFS_MAX_FILES   64
#define MATRIXFS_NAME_MAX    32
#define MATRIXFS_DATA_MAX    4095               /* + NUL = one 4KB slot */

#define SECTOR_SIZE          512
#define FS_START             1024
#define FS_VERSION           1
#define TABLE_START          (FS_START + 1)
#define ENTRIES_PER_SECTOR   (SECTOR_SIZE / sizeof(struct disk_entry))
#define TABLE_SECTORS        (MATRIXFS_MAX_FILES / ENTRIES_PER_SECTOR)
#define SLOT_SECTORS         8
#define DATA_START           (TABLE_START + TABLE_SECTORS)
#define FS_END               (DATA_START + MATRIXFS_MAX_FILES * SLOT_SECTORS)

struct superblock
{
    char magic[4];
    unsigned int version;
    unsigned int max_files;
    unsigned int slot_sectors;
    unsigned char reserved[SECTOR_SIZE - 16];
} __attribute__((packed));

/* Exactly 128 bytes, 4 per sector. */
struct disk_entry
{
    unsigned char used;
    unsigned char directory;
    unsigned char reserved[2];
    unsigned int size;
    char name[MATRIXFS_NAME_MAX];
    char parent[MATRIXFS_NAME_MAX];
    unsigned char padding[56];
} __attribute__((packed));

static struct disk_entry table[MATRIXFS_MAX_FILES];
static char *file_data[MATRIXFS_MAX_FILES];        /* kmalloc'd contents */
static unsigned char sector_buffer[SLOT_SECTORS * SECTOR_SIZE];

static int matrixfs_initialized = 0;
static int disk_backed = 0;     /* 1 = changes are being saved */
static int disk_error = 0;


/* ========================================
   Internal string helpers
   ======================================== */

static void fs_copy(char *destination, const char *source)
{
    int i = 0;

    while (source[i] && i < MATRIXFS_NAME_MAX - 1)
    {
        destination[i] = source[i];
        i++;
    }

    destination[i] = 0;
}

static int fs_equal(const char *a, const char *b)
{
    while (*a && *b)
    {
        if (*a != *b)
            return 0;

        a++;
        b++;
    }

    return *a == 0 && *b == 0;
}

static int fs_length(const char *s)
{
    int n = 0;

    while (s[n])
        n++;

    return n;
}

static int valid_index(int index)
{
    return index >= 0 &&
           index < MATRIXFS_MAX_FILES &&
           table[index].used;
}


/* ========================================
   File contents (heap)
   ======================================== */

static void set_data(int index, const char *data)
{
    int size = data ? fs_length(data) : 0;

    if (size > MATRIXFS_DATA_MAX)
        size = MATRIXFS_DATA_MAX;

    kfree(file_data[index]);
    file_data[index] = 0;

    if (size > 0)
    {
        file_data[index] = kmalloc(size + 1);

        if (!file_data[index])
            size = 0;       /* out of memory: keep the file, empty */
        else
        {
            for (int i = 0; i < size; i++)
                file_data[index][i] = data[i];

            file_data[index][size] = 0;
        }
    }

    table[index].size = size;
}


/* ========================================
   Disk
   ======================================== */

static void disk_write(unsigned int lba, unsigned int count, const void *buffer)
{
    if (!disk_backed)
        return;

    if (!ata_write(lba, count, buffer))
        disk_error = 1;
}

/* Save one entry: its table sector, plus its contents. */
static void save_entry(int index)
{
    int first = index - index % ENTRIES_PER_SECTOR;

    if (!disk_backed)
        return;

    disk_write(TABLE_START + index / ENTRIES_PER_SECTOR, 1, &table[first]);

    if (table[index].used && !table[index].directory && table[index].size > 0)
    {
        unsigned int bytes = table[index].size + 1;
        unsigned int sectors = (bytes + SECTOR_SIZE - 1) / SECTOR_SIZE;

        for (unsigned int i = 0; i < sectors * SECTOR_SIZE; i++)
            sector_buffer[i] = i < table[index].size ? file_data[index][i] : 0;

        disk_write(DATA_START + index * SLOT_SECTORS, sectors, sector_buffer);
    }
}

static void save_everything(void)
{
    struct superblock *sb = (struct superblock *)sector_buffer;

    for (unsigned int i = 0; i < SECTOR_SIZE; i++)
        sector_buffer[i] = 0;

    sb->magic[0] = 'M';
    sb->magic[1] = 'X';
    sb->magic[2] = 'F';
    sb->magic[3] = 'S';
    sb->version = FS_VERSION;
    sb->max_files = MATRIXFS_MAX_FILES;
    sb->slot_sectors = SLOT_SECTORS;

    disk_write(FS_START, 1, sector_buffer);
    disk_write(TABLE_START, TABLE_SECTORS, table);

    for (int i = 0; i < MATRIXFS_MAX_FILES; i++)
    {
        if (table[i].used && !table[i].directory && table[i].size > 0)
            save_entry(i);
    }
}

/* Returns 1 if a valid MatrixFS was found and loaded. */
static int load_from_disk(void)
{
    struct superblock *sb = (struct superblock *)sector_buffer;

    if (!ata_read(FS_START, 1, sector_buffer))
        return 0;

    if (sb->magic[0] != 'M' || sb->magic[1] != 'X' ||
        sb->magic[2] != 'F' || sb->magic[3] != 'S' ||
        sb->version != FS_VERSION ||
        sb->max_files != MATRIXFS_MAX_FILES)
    {
        return 0;
    }

    if (!ata_read(TABLE_START, TABLE_SECTORS, table))
        return 0;

    for (int i = 0; i < MATRIXFS_MAX_FILES; i++)
    {
        /* Never trust lengths read from disk blindly. */
        table[i].name[MATRIXFS_NAME_MAX - 1] = 0;
        table[i].parent[MATRIXFS_NAME_MAX - 1] = 0;
        file_data[i] = 0;

        if (!table[i].used || table[i].directory)
        {
            table[i].size = 0;
            continue;
        }

        if (table[i].size > MATRIXFS_DATA_MAX)
            table[i].size = MATRIXFS_DATA_MAX;

        if (table[i].size == 0)
            continue;

        unsigned int sectors = (table[i].size + 1 + SECTOR_SIZE - 1) / SECTOR_SIZE;

        if (!ata_read(DATA_START + i * SLOT_SECTORS, sectors, sector_buffer))
        {
            table[i].size = 0;
            continue;
        }

        sector_buffer[table[i].size] = 0;
        set_data(i, (const char *)sector_buffer);
    }

    return 1;
}


/* ========================================
   Filesystem initialization
   ======================================== */

static void make_entry(int index, int directory, const char *name,
                       const char *parent, const char *data)
{
    table[index].used = 1;
    table[index].directory = (unsigned char)directory;
    fs_copy(table[index].name, name);
    fs_copy(table[index].parent, parent);
    set_data(index, directory ? 0 : data);
}

static void create_defaults(void)
{
    for (int i = 0; i < MATRIXFS_MAX_FILES; i++)
    {
        unsigned char *p = (unsigned char *)&table[i];

        for (unsigned int k = 0; k < sizeof(table[i]); k++)
            p[k] = 0;

        kfree(file_data[i]);
        file_data[i] = 0;
    }

    make_entry(0, 1, "System", "/", 0);
    make_entry(1, 1, "Documents", "/", 0);
    make_entry(2, 1, "Downloads", "/", 0);
    make_entry(3, 0, "Welcome.txt", "Documents",
               "Welcome to MatrixOS!\n\nOpen files from the Files app, "
               "type to edit them and press Save.");
    make_entry(4, 0, "About MatrixOS.txt", "System",
               "MatrixOS is an independent operating system by MatrixOS Co.");
}

void matrixfs_init(void)
{
    if (matrixfs_initialized)
        return;

    matrixfs_initialized = 1;

    disk_backed = ata_present() && ata_sector_count() >= FS_END;

    if (disk_backed && load_from_disk())
        return;

    /* First boot (or no disk): start with the default folders. */
    create_defaults();
    save_everything();
}

/* 1 = saving to disk, 0 = memory only, -1 = a disk write failed. */
int matrixfs_disk_status(void)
{
    if (!disk_backed)
        return 0;

    return disk_error ? -1 : 1;
}


/* ========================================
   Find entry
   ======================================== */

int matrixfs_find(const char *parent, const char *name)
{
    matrixfs_init();

    for (int i = 0; i < MATRIXFS_MAX_FILES; i++)
    {
        if (!table[i].used)
            continue;

        if (!fs_equal(table[i].parent, parent))
            continue;

        if (!fs_equal(table[i].name, name))
            continue;

        return i;
    }

    return -1;
}

static int matrixfs_find_free(void)
{
    for (int i = 0; i < MATRIXFS_MAX_FILES; i++)
    {
        if (!table[i].used)
            return i;
    }

    return -1;
}


/* ========================================
   Create / delete / rename / write
   ======================================== */

static int create_entry(const char *parent, const char *name,
                        int directory, const char *data)
{
    int index;

    matrixfs_init();

    if (!name || !name[0] || !parent)
        return -1;

    if (matrixfs_find(parent, name) >= 0)
        return -1;

    index = matrixfs_find_free();

    if (index < 0)
        return -1;

    make_entry(index, directory, name, parent, data);
    save_entry(index);

    return index;
}

int matrixfs_create_file(const char *parent, const char *name, const char *data)
{
    return create_entry(parent, name, 0, data);
}

int matrixfs_create_directory(const char *parent, const char *name)
{
    return create_entry(parent, name, 1, 0);
}

int matrixfs_delete(int index)
{
    matrixfs_init();

    if (!valid_index(index))
        return 0;

    /* The built-in root folders can't be deleted for now. */
    if (index <= 2)
        return 0;

    /*
     * Refuse to delete a folder that still has things in it,
     * otherwise its files would be left with no parent.
     */
    if (table[index].directory)
    {
        for (int i = 0; i < MATRIXFS_MAX_FILES; i++)
        {
            if (table[i].used && fs_equal(table[i].parent, table[index].name))
                return 0;
        }
    }

    kfree(file_data[index]);
    file_data[index] = 0;

    unsigned char *p = (unsigned char *)&table[index];

    for (unsigned int k = 0; k < sizeof(table[index]); k++)
        p[k] = 0;

    save_entry(index);

    return 1;
}

int matrixfs_rename(int index, const char *new_name)
{
    matrixfs_init();

    if (!valid_index(index) || !new_name || !new_name[0] || index <= 2)
        return 0;

    if (matrixfs_find(table[index].parent, new_name) >= 0)
        return 0;

    /* Renaming a folder: move its contents along with it. */
    if (table[index].directory)
    {
        for (int i = 0; i < MATRIXFS_MAX_FILES; i++)
        {
            if (table[i].used && fs_equal(table[i].parent, table[index].name))
            {
                fs_copy(table[i].parent, new_name);
                save_entry(i);
            }
        }
    }

    fs_copy(table[index].name, new_name);
    save_entry(index);

    return 1;
}

int matrixfs_write(int index, const char *data)
{
    matrixfs_init();

    if (!valid_index(index) || table[index].directory)
        return 0;

    set_data(index, data ? data : "");
    save_entry(index);

    return 1;
}


/* ========================================
   Queries
   ======================================== */

int matrixfs_is_directory(int index)
{
    return valid_index(index) ? table[index].directory : 0;
}

const char *matrixfs_name(int index)
{
    return valid_index(index) ? table[index].name : "";
}

const char *matrixfs_parent(int index)
{
    return valid_index(index) ? table[index].parent : "";
}

const char *matrixfs_read(int index)
{
    if (!valid_index(index) || table[index].directory || !file_data[index])
        return "";

    return file_data[index];
}

int matrixfs_size(int index)
{
    return valid_index(index) ? (int)table[index].size : 0;
}

int matrixfs_list(const char *parent, int *results, int max_results)
{
    int count = 0;

    matrixfs_init();

    for (int i = 0; i < MATRIXFS_MAX_FILES; i++)
    {
        if (!table[i].used || !fs_equal(table[i].parent, parent))
            continue;

        if (count >= max_results)
            break;

        results[count++] = i;
    }

    return count;
}

/* How full the filesystem is: entries used, entry limit, bytes of file data. */
void matrixfs_stats(int *used, int *max_entries, unsigned int *bytes)
{
    int u = 0;
    unsigned int b = 0;

    for (int i = 0; i < MATRIXFS_MAX_FILES; i++)
    {
        if (table[i].used)
        {
            u++;
            b += table[i].size;
        }
    }

    *used = u;
    *max_entries = MATRIXFS_MAX_FILES;
    *bytes = b;
}
