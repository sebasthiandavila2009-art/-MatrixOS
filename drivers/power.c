/*
 * MatrixOS power: turning the computer off and restarting it.
 *
 * Shut down uses ACPI, the standard every PC since about 2000 has: the
 * BIOS leaves tables in memory that say which port turns the power off
 * (the FADT's PM1 control block) and what to write there (the \_S5
 * sleep type, found in the DSDT). If that fails, the ports QEMU, Bochs
 * and VirtualBox listen on are tried.
 *
 * Restart tries the PCI reset port (0xCF9), then the keyboard
 * controller's reset line, then a deliberate crash (triple fault).
 */
#include "../include/matrixos.h"

struct sdt_header
{
    char signature[4];
    unsigned int length;
    unsigned char revision, checksum;
    char oem[6], oem_table[8];
    unsigned int oem_revision, creator, creator_revision;
} __attribute__((packed));

static int sig_is(const void *p, const char *sig, int n)
{
    const char *a = p;
    for (int i = 0; i < n; i++)
        if (a[i] != sig[i])
            return 0;
    return 1;
}

static int checksum_ok(const void *p, unsigned int length)
{
    const unsigned char *b = p;
    unsigned char sum = 0;
    for (unsigned int i = 0; i < length; i++)
        sum += b[i];
    return sum == 0;
}

/* The "RSD PTR " structure: in the BIOS area (0xE0000-0xFFFFF) or the EBDA. */
static const unsigned char *find_rsdp(void)
{
    unsigned int ebda = (unsigned int)(*(volatile unsigned short *)0x40E) << 4;
    unsigned int ranges[2][2] = { { ebda, ebda + 1024 }, { 0xE0000, 0x100000 } };

    for (int r = 0; r < 2; r++)
    {
        if (ranges[r][0] < 0x80000 || ranges[r][0] >= 0x100000)
            continue;
        for (unsigned int a = ranges[r][0]; a < ranges[r][1]; a += 16)
            if (sig_is((const void *)a, "RSD PTR ", 8) && checksum_ok((const void *)a, 20))
                return (const unsigned char *)a;
    }
    return 0;
}

static const struct sdt_header *find_table(const char *sig)
{
    const unsigned char *rsdp = find_rsdp();
    if (!rsdp)
        return 0;

    const struct sdt_header *rsdt = (const struct sdt_header *)*(const unsigned int *)(rsdp + 16);
    if (!rsdt || !sig_is(rsdt->signature, "RSDT", 4) || rsdt->length < sizeof(*rsdt) || rsdt->length > 4096)
        return 0;

    int count = (int)(rsdt->length - sizeof(*rsdt)) / 4;
    const unsigned int *entries = (const unsigned int *)(rsdt + 1);

    for (int i = 0; i < count; i++)
    {
        const struct sdt_header *t = (const struct sdt_header *)entries[i];
        if (t && sig_is(t->signature, sig, 4))
            return t;
    }
    return 0;
}

/* The two numbers in the DSDT's \_S5_ package: what to write to turn off. */
static int find_s5(const struct sdt_header *dsdt, unsigned int *type_a, unsigned int *type_b)
{
    const unsigned char *p = (const unsigned char *)(dsdt + 1);
    const unsigned char *end = (const unsigned char *)dsdt + dsdt->length;

    for (; p + 8 < end; p++)
    {
        if (!sig_is(p, "_S5_", 4))
            continue;
        /* NameOp (0x08) before it (maybe with a root/parent prefix), PackageOp (0x12) after. */
        if (!((p[-1] == 0x08) || (p[-2] == 0x08 && p[-1] == '\\')) || p[4] != 0x12)
            continue;

        const unsigned char *q = p + 5;
        q += ((*q & 0xC0) >> 6) + 2;                    /* package length, element count */

        unsigned int v[2];
        for (int k = 0; k < 2; k++)
        {
            if (*q == 0x0A) { q++; v[k] = *q++; }       /* BytePrefix */
            else if (*q == 0x00) { v[k] = 0; q++; }     /* Zero */
            else if (*q == 0x01) { v[k] = 1; q++; }     /* One */
            else v[k] = *q++;
        }
        *type_a = v[0] & 7;
        *type_b = v[1] & 7;
        return 1;
    }
    return 0;
}

void power_off(void)
{
    __asm__ volatile ("cli");

    const unsigned char *fadt = (const unsigned char *)find_table("FACP");

    if (fadt)
    {
        const struct sdt_header *dsdt = (const struct sdt_header *)*(const unsigned int *)(fadt + 40);
        unsigned int smi_cmd = *(const unsigned int *)(fadt + 48);
        unsigned char acpi_enable = fadt[52];
        unsigned int pm1a = *(const unsigned int *)(fadt + 64), pm1b = *(const unsigned int *)(fadt + 68);
        unsigned int type_a = 5, type_b = 5;

        if (dsdt && sig_is(dsdt->signature, "DSDT", 4))
            find_s5(dsdt, &type_a, &type_b);

        /* ACPI mode on (if the BIOS left it off). */
        if (pm1a && smi_cmd && acpi_enable && !(inw(pm1a) & 1))
        {
            outb(smi_cmd, acpi_enable);
            for (int i = 0; i < 300000 && !(inw(pm1a) & 1); i++)
                io_wait();
        }

        if (pm1a)
            outw(pm1a, (unsigned short)((type_a << 10) | (1 << 13)));
        if (pm1b)
            outw(pm1b, (unsigned short)((type_b << 10) | (1 << 13)));
        for (int i = 0; i < 100000; i++)
            io_wait();
    }

    /* Emulators. */
    outw(0x604, 0x2000);                                /* QEMU (newer) */
    outw(0xB004, 0x2000);                               /* QEMU (older), Bochs */
    outw(0x4004, 0x3400);                               /* VirtualBox */

    for (;;)
        __asm__ volatile ("hlt");
}

void power_restart(void)
{
    __asm__ volatile ("cli");

    outb(0xCF9, 0x02);                                  /* PCI reset control */
    io_wait();
    outb(0xCF9, 0x06);
    for (int i = 0; i < 100000; i++)
        io_wait();

    for (int i = 0; i < 100000 && (inb(0x64) & 2); i++)
        ;
    outb(0x64, 0xFE);                                   /* keyboard controller: pulse reset */
    for (int i = 0; i < 100000; i++)
        io_wait();

    /* Last resort: an empty interrupt table, then an interrupt. */
    struct { unsigned short limit; unsigned int base; } __attribute__((packed)) none = { 0, 0 };
    __asm__ volatile ("lidt %0; int $3" : : "m"(none));
    for (;;)
        __asm__ volatile ("hlt");
}
