/*
 * MatrixOS settings
 *
 * Every preference from the Settings app, kept in its own disk sector
 * next to the account sector. Changing a setting saves it straight
 * away and re-applies the theme, so the whole system updates at once.
 * Without a disk, settings last until the computer is turned off.
 */
#include "../include/matrixos.h"

#define SETTINGS_SECTOR  13305          /* (until 4.9 it was 1021) */
#define OLD_SETTINGS_SECTOR 1021
#define SETTINGS_VERSION 4

struct settings_record
{
    char magic[4];              /* "MXST" */
    unsigned int version;
    unsigned int values[SET_COUNT];
    unsigned char reserved[512 - 8 - SET_COUNT * 4];
} __attribute__((packed));

static struct settings_record record;

/* Allowed range for each setting (0..max). */
static const int maximum[SET_COUNT] = {
    [SET_WALLPAPER] = 15,
    [SET_MODE] = 2,
    [SET_ACCENT] = ACCENT_COUNT,
    [SET_CLOCK_24H] = 1,
    [SET_SECONDS] = 1,
    [SET_SHOW_DATE] = 1,
    [SET_MOUSE_SPEED] = 2,
    [SET_SCROLL_SPEED] = 2,
    [SET_AVATAR] = ACCENT_COUNT,
    [SET_RESOLUTION] = 6,
    [SET_VOLUME] = 10,
    [SET_SOUNDS] = 1,
    [SET_WIDGETS] = 31,
};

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
    record.values[SET_SHOW_DATE] = 1;
    record.values[SET_MOUSE_SPEED] = 1;
    record.values[SET_SCROLL_SPEED] = 1;
    record.values[SET_RESOLUTION] = 1;      /* 1280 x 720 */
    record.values[SET_VOLUME] = 7;
    record.values[SET_SOUNDS] = 1;
    record.values[SET_WIDGETS] = 7;         /* welcome, calendar, wallpaper */
}

static void save(void)
{
    if (ata_present())
        ata_write(SETTINGS_SECTOR, 1, &record);
}

void settings_load(void)
{
    struct settings_record disk;

    set_defaults();

    if (!ata_present() || !ata_read(SETTINGS_SECTOR, 1, &disk))
        return;

    /* Moved here in 4.9: bring the settings over from where they were. */
    if (disk.magic[0] != 'M' || disk.magic[1] != 'X' || disk.magic[2] != 'S' || disk.magic[3] != 'T')
    {
        if (ata_read(OLD_SETTINGS_SECTOR, 1, &disk) &&
            disk.magic[0] == 'M' && disk.magic[1] == 'X' && disk.magic[2] == 'S' && disk.magic[3] == 'T')
            ata_write(SETTINGS_SECTOR, 1, &disk);
    }

    if (disk.magic[0] != 'M' || disk.magic[1] != 'X' ||
        disk.magic[2] != 'S' || disk.magic[3] != 'T')
        return;

    if (disk.version == 1)
    {
        /* Version 1 only had the wallpaper, in the same place. */
        record.values[SET_WALLPAPER] = disk.values[SET_WALLPAPER];
        save();
    }
    else if (disk.version == 2)
    {
        /* Version 2 ended at SET_AVATAR; the rest keep their defaults. */
        for (int i = 0; i <= SET_AVATAR; i++)
            record.values[i] = disk.values[i];
        save();
    }
    else if (disk.version == 3)
    {
        /* Version 3 ended at SET_SOUNDS. */
        for (int i = 0; i <= SET_SOUNDS; i++)
            record.values[i] = disk.values[i];
        save();
    }
    else if (disk.version == SETTINGS_VERSION)
    {
        for (int i = 0; i < SET_COUNT; i++)
            record.values[i] = disk.values[i];
    }

    for (int i = 0; i < SET_COUNT; i++)
        if ((int)record.values[i] > maximum[i])
            record.values[i] = 0;
}

int settings_get(int id)
{
    return (id >= 0 && id < SET_COUNT) ? (int)record.values[id] : 0;
}

void settings_set(int id, int value)
{
    if (id < 0 || id >= SET_COUNT || value < 0 || value > maximum[id])
        return;

    record.values[id] = (unsigned int)value;
    save();
    if (id != SET_WIDGETS)
        theme_apply();
}
