/*
 * MatrixOS settings
 *
 * Small preferences (like which wallpaper you picked) kept in their own
 * disk sector, next to the account sector. Without a disk they just
 * last until you turn the computer off.
 */
#include "../include/matrixos.h"

#define SETTINGS_SECTOR  1021
#define SETTINGS_VERSION 1

struct settings_record
{
    char magic[4];              /* "MXST" */
    unsigned int version;
    unsigned int wallpaper;
    unsigned char reserved[512 - 12];
} __attribute__((packed));

static struct settings_record record;

static void set_defaults(void)
{
    unsigned char *p = (unsigned char *)&record;

    for (unsigned int i = 0; i < sizeof(record); i++)
        p[i] = 0;

    record.magic[0] = 'M';
    record.magic[1] = 'X';
    record.magic[2] = 'S';
    record.magic[3] = 'T';
    record.version = SETTINGS_VERSION;
    record.wallpaper = 0;
}

static void save(void)
{
    if (ata_present())
        ata_write(SETTINGS_SECTOR, 1, &record);
}

void settings_load(void)
{
    if (ata_present() &&
        ata_read(SETTINGS_SECTOR, 1, &record) &&
        record.magic[0] == 'M' && record.magic[1] == 'X' &&
        record.magic[2] == 'S' && record.magic[3] == 'T' &&
        record.version == SETTINGS_VERSION)
    {
        return;
    }

    set_defaults();
}

int settings_wallpaper(void)
{
    return (int)record.wallpaper;
}

void settings_set_wallpaper(int index)
{
    record.wallpaper = (unsigned int)index;
    save();
}
