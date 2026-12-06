/*
 * MatrixOS CPU setup: GDT, TSS and paging
 *
 * GDT (segment table)
 *   0x08 kernel code    0x10 kernel data        (ring 0)
 *   0x1B user data      0x2B user code          (ring 3, apps)
 *   0x20 TSS            tells the CPU which stack to use when an app
 *                       calls into the kernel or gets interrupted
 *   0x30 / 0x38         16-bit code / data, for stepping down to real
 *                       mode to call the BIOS (USB stick disks)
 *
 * Paging
 *   All 4GB is identity-mapped with 4MB pages, kernel-only. Apps are
 *   linked to run at APP_BASE (0x40000000): before an app runs, that one
 *   4MB page is pointed at the app's own memory and marked user-
 *   accessible. Everything else stays kernel-only, so an app can read
 *   and write only its own memory - anything else is a page fault, and
 *   the kernel closes the app instead of crashing.
 */
#include "../include/matrixos.h"

struct gdt_entry
{
    unsigned short limit_low;
    unsigned short base_low;
    unsigned char base_mid;
    unsigned char access;
    unsigned char flags_limit;
    unsigned char base_high;
} __attribute__((packed));

struct gdt_pointer
{
    unsigned short limit;
    unsigned int base;
} __attribute__((packed));

struct tss tss;     /* used by the harness too: keep the name */

static struct gdt_entry gdt[8];
static struct gdt_pointer gdt_ptr;

/* Kernel stack used while an app is in a system call or interrupted. */
static unsigned char syscall_stack[16384] __attribute__((aligned(16)));

static unsigned int page_directory[1024] __attribute__((aligned(4096)));

#define PDE_PRESENT  0x01
#define PDE_WRITE    0x02
#define PDE_USER     0x04
#define PDE_4MB      0x80

static void set_gdt(int i, unsigned int base, unsigned int limit,
                    unsigned char access, unsigned char flags)
{
    gdt[i].limit_low = limit & 0xFFFF;
    gdt[i].base_low = base & 0xFFFF;
    gdt[i].base_mid = (base >> 16) & 0xFF;
    gdt[i].access = access;
    gdt[i].flags_limit = (unsigned char)((flags << 4) | ((limit >> 16) & 0x0F));
    gdt[i].base_high = (base >> 24) & 0xFF;
}

void cpu_init(void)
{
    set_gdt(0, 0, 0, 0, 0);
    set_gdt(1, 0, 0xFFFFF, 0x9A, 0xC);       /* kernel code */
    set_gdt(2, 0, 0xFFFFF, 0x92, 0xC);       /* kernel data */
    set_gdt(3, 0, 0xFFFFF, 0xF2, 0xC);       /* user data   */
    set_gdt(5, 0, 0xFFFFF, 0xFA, 0xC);       /* user code   */
    set_gdt(6, 0, 0xFFFF, 0x9A, 0x0);        /* 16-bit code, for BIOS calls (boot/bios.asm) */
    set_gdt(7, 0, 0xFFFF, 0x92, 0x0);        /* 16-bit data */

    unsigned char *t = (unsigned char *)&tss;
    for (unsigned int i = 0; i < sizeof(tss); i++)
        t[i] = 0;

    tss.ss0 = KERNEL_DS;
    tss.esp0 = (unsigned int)(syscall_stack + sizeof(syscall_stack));
    tss.iomap_base = sizeof(tss);            /* no I/O ports for apps */

    set_gdt(4, (unsigned int)&tss, sizeof(tss) - 1, 0x89, 0x0);

    gdt_ptr.limit = sizeof(gdt) - 1;
    gdt_ptr.base = (unsigned int)gdt;

    __asm__ volatile (
        "lgdt %0\n"
        "ljmp $0x08, $1f\n"
        "1:\n"
        "movw $0x10, %%ax\n"
        "movw %%ax, %%ds\n"
        "movw %%ax, %%es\n"
        "movw %%ax, %%fs\n"
        "movw %%ax, %%gs\n"
        "movw %%ax, %%ss\n"
        "movw $0x20, %%ax\n"
        "ltr %%ax\n"
        : : "m"(gdt_ptr) : "eax", "memory");
}

static void load_page_directory(void)
{
    __asm__ volatile ("movl %0, %%cr3" : : "r"(page_directory) : "memory");
}

void paging_init(void)
{
    for (int i = 0; i < 1024; i++)
        page_directory[i] = ((unsigned int)i << 22) | PDE_PRESENT | PDE_WRITE | PDE_4MB;

    load_page_directory();

    __asm__ volatile (
        "movl %%cr4, %%eax\n"
        "orl $0x10, %%eax\n"          /* PSE: allow 4MB pages */
        "movl %%eax, %%cr4\n"
        "movl %%cr0, %%eax\n"
        "orl $0x80000000, %%eax\n"    /* PG: paging on */
        "movl %%eax, %%cr0\n"
        : : : "eax", "memory");
}

/*
 * Point the app window at an app's 4MB of memory (or back at the
 * identity mapping, kernel-only, when physical is 0).
 */
void paging_map_app(unsigned int physical, unsigned int size)
{
    unsigned int first = APP_BASE >> 22;

    for (unsigned int i = 0; i < APP_SIZE_MAX >> 22; i++)
    {
        unsigned int pde = first + i;

        if (physical && i < size >> 22)
            page_directory[pde] = ((physical & 0xFFC00000) + (i << 22)) |
                                  PDE_PRESENT | PDE_WRITE | PDE_USER | PDE_4MB;
        else
            page_directory[pde] = (pde << 22) | PDE_PRESENT | PDE_WRITE | PDE_4MB;
    }

    load_page_directory();          /* flush the old translation */
}
