// MatrixOS ATA Disk Driver
// Version 0.1 - PIO mode, LBA28, primary master
//
// Talks to the first IDE/ATA hard disk by polling its I/O ports.
// This is what QEMU gives you with -drive file=...,format=raw, and what
// many PCs offer in "IDE / legacy" mode. If no disk answers, the rest
// of MatrixOS keeps working with files in memory only.

#include "../include/matrixos.h"

#define ATA_DATA        0x1F0
#define ATA_ERROR       0x1F1
#define ATA_SECTORS     0x1F2
#define ATA_LBA_LOW     0x1F3
#define ATA_LBA_MID     0x1F4
#define ATA_LBA_HIGH    0x1F5
#define ATA_DRIVE       0x1F6
#define ATA_STATUS      0x1F7
#define ATA_COMMAND     0x1F7
#define ATA_CONTROL     0x3F6

#define STATUS_ERR  0x01
#define STATUS_DRQ  0x08
#define STATUS_DF   0x20
#define STATUS_BSY  0x80

#define CMD_READ     0x20
#define CMD_WRITE    0x30
#define CMD_FLUSH    0xE7
#define CMD_IDENTIFY 0xEC

static int disk_present = 0;
static unsigned int disk_sectors = 0;

static inline unsigned short inw(unsigned short port)
{
    unsigned short value;
    __asm__ volatile ("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void outw(unsigned short port, unsigned short value)
{
    __asm__ volatile ("outw %0, %1" : : "a"(value), "Nd"(port));
}

/* Reading the alternate status 4 times gives the drive ~400ns to update. */
static void ata_delay(void)
{
    for (int i = 0; i < 4; i++)
        (void)inb(ATA_CONTROL);
}

static int wait_not_busy(void)
{
    for (int i = 0; i < 1000000; i++)
    {
        if (!(inb(ATA_STATUS) & STATUS_BSY))
            return 1;
    }

    return 0;
}

/* Wait until the drive is ready to move data (DRQ) or reports an error. */
static int wait_data(void)
{
    for (int i = 0; i < 1000000; i++)
    {
        unsigned char status = inb(ATA_STATUS);

        if (status & STATUS_BSY)
            continue;

        if (status & (STATUS_ERR | STATUS_DF))
            return 0;

        if (status & STATUS_DRQ)
            return 1;
    }

    return 0;
}

static void select_lba(unsigned int lba, unsigned char count)
{
    outb(ATA_DRIVE, 0xE0 | ((lba >> 24) & 0x0F));   /* master, LBA mode */
    ata_delay();
    outb(ATA_SECTORS, count);
    outb(ATA_LBA_LOW, lba & 0xFF);
    outb(ATA_LBA_MID, (lba >> 8) & 0xFF);
    outb(ATA_LBA_HIGH, (lba >> 16) & 0xFF);
}

int ata_init(void)
{
    unsigned short identify[256];

    disk_present = 0;

    /* Interrupts off for this drive: we poll. */
    outb(ATA_CONTROL, 0x02);

    /* 0xFF = nothing on the bus at all. */
    if (inb(ATA_STATUS) == 0xFF)
        return 0;

    outb(ATA_DRIVE, 0xA0);
    ata_delay();
    outb(ATA_SECTORS, 0);
    outb(ATA_LBA_LOW, 0);
    outb(ATA_LBA_MID, 0);
    outb(ATA_LBA_HIGH, 0);
    outb(ATA_COMMAND, CMD_IDENTIFY);
    ata_delay();

    if (inb(ATA_STATUS) == 0)
        return 0;                       /* no drive */

    if (!wait_not_busy())
        return 0;

    /* Non-zero here means an ATAPI (CD-ROM) or SATA device, not a disk. */
    if (inb(ATA_LBA_MID) || inb(ATA_LBA_HIGH))
        return 0;

    if (!wait_data())
        return 0;

    for (int i = 0; i < 256; i++)
        identify[i] = inw(ATA_DATA);

    disk_sectors = identify[60] | ((unsigned int)identify[61] << 16);

    if (disk_sectors == 0)
        return 0;

    disk_present = 1;
    return 1;
}

int ata_present(void)
{
    return disk_present;
}

unsigned int ata_sector_count(void)
{
    return disk_sectors;
}

int ata_read(unsigned int lba, unsigned int count, void *buffer)
{
    unsigned short *out = buffer;

    if (!disk_present || lba + count > disk_sectors)
        return 0;

    while (count)
    {
        unsigned int chunk = count > 255 ? 255 : count;

        if (!wait_not_busy())
            return 0;

        select_lba(lba, (unsigned char)chunk);
        outb(ATA_COMMAND, CMD_READ);

        for (unsigned int s = 0; s < chunk; s++)
        {
            ata_delay();

            if (!wait_data())
                return 0;

            for (int i = 0; i < 256; i++)
                *out++ = inw(ATA_DATA);
        }

        lba += chunk;
        count -= chunk;
    }

    return 1;
}

int ata_write(unsigned int lba, unsigned int count, const void *buffer)
{
    const unsigned short *in = buffer;

    if (!disk_present || lba + count > disk_sectors)
        return 0;

    while (count)
    {
        unsigned int chunk = count > 255 ? 255 : count;

        if (!wait_not_busy())
            return 0;

        select_lba(lba, (unsigned char)chunk);
        outb(ATA_COMMAND, CMD_WRITE);

        for (unsigned int s = 0; s < chunk; s++)
        {
            ata_delay();

            if (!wait_data())
                return 0;

            for (int i = 0; i < 256; i++)
                outw(ATA_DATA, *in++);
        }

        lba += chunk;
        count -= chunk;
    }

    /* Make sure the data really reaches the disk, not just its cache. */
    outb(ATA_COMMAND, CMD_FLUSH);
    wait_not_busy();

    return 1;
}
