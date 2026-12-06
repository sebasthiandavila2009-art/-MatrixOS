// MatrixOS ATA Disk Driver
// Version 0.2 - PIO mode, LBA28, primary master; or the BIOS (USB sticks)
//
// Talks to the first IDE/ATA hard disk by polling its I/O ports.
// This is what QEMU gives you with -drive file=...,format=raw, and what
// many PCs offer in "IDE / legacy" mode. If no disk answers, the rest
// of MatrixOS keeps working with files in memory only.
//
// The disk must really be MatrixOS's (its first sector says MATRIXOS):
// on a real PC the first IDE disk can be the PC's own hard disk, and that
// is never touched.
//
// Started from a USB stick on a real PC, there's no IDE disk for it: then
// the stick is read and written through the BIOS (INT 13h), by stepping
// down to real mode for each call (boot/bios.asm).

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
static int bios_mode = 0;                   /* the disk is reached through the BIOS */

static int bios_read(unsigned int lba, unsigned int count, void *buffer);
static int bios_write(unsigned int lba, unsigned int count, const void *buffer);
static int bios_init(void);

/* Is this sector 0 MatrixOS's boot sector? */
static int ours(const unsigned char *s)
{
    static const char oem[8] = { 'M', 'A', 'T', 'R', 'I', 'X', 'O', 'S' };

    for (int i = 0; i < 8; i++)
        if (s[3 + i] != (unsigned char)oem[i])
            return 0;
    return s[510] == 0x55 && s[511] == 0xAA;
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
        return bios_init();

    outb(ATA_DRIVE, 0xA0);
    ata_delay();
    outb(ATA_SECTORS, 0);
    outb(ATA_LBA_LOW, 0);
    outb(ATA_LBA_MID, 0);
    outb(ATA_LBA_HIGH, 0);
    outb(ATA_COMMAND, CMD_IDENTIFY);
    ata_delay();

    if (inb(ATA_STATUS) == 0)
        return bios_init();             /* no drive */

    if (!wait_not_busy())
        return bios_init();

    /* Non-zero here means an ATAPI (CD-ROM) or SATA device, not a disk. */
    if (inb(ATA_LBA_MID) || inb(ATA_LBA_HIGH))
        return bios_init();

    if (!wait_data())
        return bios_init();

    for (int i = 0; i < 256; i++)
        identify[i] = inw(ATA_DATA);

    disk_sectors = identify[60] | ((unsigned int)identify[61] << 16);

    if (disk_sectors == 0)
        return bios_init();

    /* Only MatrixOS's own disk (not the PC's hard disk). */
    static unsigned char first[512];
    disk_present = 1;
    if (!ata_read(0, 1, first) || !ours(first))
    {
        disk_present = 0;
        return bios_init();
    }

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
    if (bios_mode)
        return bios_read(lba, count, buffer);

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
    if (bios_mode)
        return bios_write(lba, count, buffer);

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


/* ========================================
   The disk through the BIOS (a USB stick on a real PC)
   ======================================== */

struct bios_regs
{
    unsigned short ax, bx, cx, dx, si, di, es, flags;
    unsigned char bios_pic1, bios_pic2;
    unsigned short divisor;
    unsigned char pic1, pic2;
} __attribute__((packed));

#define BIOS_CODE   0x6000          /* boot/bios.asm runs here */
#define REGS        ((volatile struct bios_regs *)0x6800)
#define DAP         ((volatile unsigned char *)0x6780)
#define PARAMS      ((volatile unsigned char *)0x6900)
#define BOUNCE      ((unsigned char *)0x1000)   /* data passes through here (below 1MB) */
#define BOUNCE_MAX  40                          /* sectors */

extern const unsigned char bios_blob[], bios_blob_end[];
unsigned char bios_pic1 = 0xB8, bios_pic2 = 0x8F;  /* the BIOS's masks (saved by idt.c) */

static unsigned char bios_drive;
static int bios_ext;                /* LBA calls (INT 13h AH=42h/43h) work */
static unsigned int bios_spt, bios_heads;

static int bios_call(unsigned short ax, unsigned short bx, unsigned short cx, unsigned short dx,
                     unsigned short si)
{
    REGS->ax = ax;
    REGS->bx = bx;
    REGS->cx = cx;
    REGS->dx = dx;
    REGS->si = si;
    REGS->di = 0;
    REGS->es = 0;
    REGS->bios_pic1 = bios_pic1;
    REGS->bios_pic2 = bios_pic2;
    REGS->divisor = (unsigned short)(1193182 / TIMER_HZ);
    REGS->pic1 = inb(0x21);
    REGS->pic2 = inb(0xA1);

    __asm__ volatile ("call *%0" : : "r"(BIOS_CODE) : "memory", "cc");

    return !(REGS->flags & 1);              /* carry clear = it worked */
}

/* One piece (at most BOUNCE_MAX sectors), through the bounce buffer. */
static int bios_chunk(unsigned int lba, unsigned int n, int write)
{
    for (int attempt = 0; attempt < 3; attempt++)
    {
        int ok = 1;

        if (bios_ext)
        {
            DAP[0] = 0x10;
            DAP[1] = 0;
            DAP[2] = (unsigned char)n;
            DAP[3] = 0;
            DAP[4] = 0x00; DAP[5] = 0x10;           /* offset 0x1000 */
            DAP[6] = 0; DAP[7] = 0;                 /* segment 0 */
            for (int i = 0; i < 4; i++)
                DAP[8 + i] = (unsigned char)(lba >> (i * 8));
            for (int i = 12; i < 16; i++)
                DAP[i] = 0;
            ok = bios_call(write ? 0x4300 : 0x4200, 0, 0, bios_drive, 0x6780);
        }
        else
        {
            /* Old-style cylinder / head / sector, one sector at a time. */
            for (unsigned int k = 0; k < n && ok; k++)
            {
                unsigned int at = lba + k;
                unsigned int c = at / (bios_spt * bios_heads);
                unsigned int h = at / bios_spt % bios_heads;
                unsigned int sct = at % bios_spt + 1;

                if (c > 1023)
                    return 0;
                ok = bios_call((unsigned short)((write ? 0x0300 : 0x0200) | 1),
                               (unsigned short)(0x1000 + k * 512),
                               (unsigned short)(((c & 0xFF) << 8) | ((c >> 2) & 0xC0) | sct),
                               (unsigned short)((h << 8) | bios_drive), 0);
            }
        }

        if (ok)
            return 1;
        bios_call(0x0000, 0, 0, bios_drive, 0);      /* reset the drive, then try again */
    }
    return 0;
}

static int bios_read(unsigned int lba, unsigned int count, void *buffer)
{
    unsigned char *out = buffer;

    while (count)
    {
        unsigned int n = count > BOUNCE_MAX ? BOUNCE_MAX : count;

        if (!bios_chunk(lba, n, 0))
            return 0;
        for (unsigned int i = 0; i < n * 512; i++)
            out[i] = BOUNCE[i];

        out += n * 512;
        lba += n;
        count -= n;
    }
    return 1;
}

static int bios_write(unsigned int lba, unsigned int count, const void *buffer)
{
    const unsigned char *in = buffer;

    while (count)
    {
        unsigned int n = count > BOUNCE_MAX ? BOUNCE_MAX : count;

        for (unsigned int i = 0; i < n * 512; i++)
            BOUNCE[i] = in[i];
        if (!bios_chunk(lba, n, 1))
            return 0;

        in += n * 512;
        lba += n;
        count -= n;
    }
    return 1;
}

/* Started from a disk the BIOS knows (stage 2 left its number at 0x83F0)? Use that. */
static int bios_init(void)
{
    volatile unsigned char *handoff = (volatile unsigned char *)0x83F0;

    disk_present = 0;
    bios_mode = 0;

    if (handoff[0] != 'B' || handoff[1] != 'D')
        return 0;

    bios_drive = handoff[2];

    /* The real-mode helper goes to 0x6000. */
    unsigned char *to = (unsigned char *)BIOS_CODE;
    for (const unsigned char *p = bios_blob; p < bios_blob_end; p++)
        *to++ = *p;

    /* LBA calls? */
    bios_ext = bios_call(0x4100, 0x55AA, 0, bios_drive, 0) && REGS->bx == 0xAA55 && (REGS->cx & 1);

    /* The size, and the old-style layout for when LBA calls aren't there. */
    if (!bios_call(0x0800, 0, 0, bios_drive, 0))
    {
        if (!bios_ext)
            return 0;
        bios_spt = 63;
        bios_heads = 255;
    }
    else
    {
        bios_spt = REGS->cx & 0x3F;
        bios_heads = (REGS->dx >> 8) + 1u;
        if (!bios_spt)
            bios_spt = 63;
    }
    unsigned int cyls = ((REGS->cx >> 8) | ((REGS->cx & 0xC0u) << 2)) + 1u;
    disk_sectors = cyls * bios_heads * bios_spt;

    if (bios_ext)
    {
        for (int i = 0; i < 0x1E; i++)
            PARAMS[i] = 0;
        PARAMS[0] = 0x1A;
        if (bios_call(0x4800, 0, 0, bios_drive, 0x6900))
        {
            unsigned int lo = PARAMS[16] | PARAMS[17] << 8 | PARAMS[18] << 16 | (unsigned int)PARAMS[19] << 24;
            unsigned int hi = PARAMS[20] | PARAMS[21] << 8 | PARAMS[22] << 16 | (unsigned int)PARAMS[23] << 24;
            if (hi)
                lo = 0xFFFFFFFFu;
            if (lo > disk_sectors)
                disk_sectors = lo;
        }
    }

    if (disk_sectors < 16)
        return 0;

    /* It must be MatrixOS's disk. */
    bios_mode = 1;
    disk_present = 1;
    static unsigned char first[512];
    if (!bios_read(0, 1, first) || !ours(first))
    {
        bios_mode = 0;
        disk_present = 0;
        return 0;
    }

    return 1;
}

int ata_through_bios(void)
{
    return bios_mode;
}
