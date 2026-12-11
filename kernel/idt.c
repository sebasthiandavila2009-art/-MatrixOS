/*
 * MatrixOS interrupts
 *
 * Sets up the IDT (which code runs for each interrupt), remaps the two
 * 8259 PICs so hardware IRQs 0-15 arrive as interrupts 32-47 instead of
 * colliding with CPU exceptions, and dispatches each interrupt.
 */
#include "../include/matrixos.h"

#define PIC1_COMMAND 0x20
#define PIC1_DATA    0x21
#define PIC2_COMMAND 0xA0
#define PIC2_DATA    0xA1
#define PIC_EOI      0x20

#define IRQ_BASE 32

struct idt_entry
{
    unsigned short offset_low;
    unsigned short selector;
    unsigned char zero;
    unsigned char flags;
    unsigned short offset_high;
} __attribute__((packed));

struct idt_pointer
{
    unsigned short limit;
    unsigned int base;
} __attribute__((packed));

static struct idt_entry idt[256];
struct idt_pointer idt_descriptor;     /* used by idt_load in interrupts.asm */

static irq_handler_t irq_handlers[16][4];   /* PCI cards can share a line */

extern unsigned int isr_stub_table[49];
extern void idt_load(void);

static const char *exception_names[] = {
    "DIVIDE BY ZERO", "DEBUG", "NMI", "BREAKPOINT", "OVERFLOW",
    "BOUND RANGE", "INVALID OPCODE", "NO FPU", "DOUBLE FAULT",
    "FPU SEGMENT", "INVALID TSS", "SEGMENT MISSING", "STACK FAULT",
    "GENERAL PROTECTION", "PAGE FAULT", "RESERVED", "FPU ERROR",
    "ALIGNMENT CHECK", "MACHINE CHECK", "SIMD ERROR",
};

static void idt_set_gate(int n, unsigned int handler, unsigned char flags)
{
    idt[n].offset_low = handler & 0xFFFF;
    idt[n].selector = 0x08;            /* kernel code segment from the GDT */
    idt[n].zero = 0;
    idt[n].flags = flags;
    idt[n].offset_high = (handler >> 16) & 0xFFFF;
}

extern unsigned char bios_pic1, bios_pic2;     /* drivers/ata.c: used when calling the BIOS */

static void pic_remap(void)
{
    /* What the BIOS had, for when MatrixOS calls it later (USB sticks). */
    bios_pic1 = inb(PIC1_DATA);
    bios_pic2 = inb(PIC2_DATA);

    /* Start initialisation, cascade mode, expect ICW4. */
    outb(PIC1_COMMAND, 0x11); io_wait();
    outb(PIC2_COMMAND, 0x11); io_wait();

    /* New vector offsets. */
    outb(PIC1_DATA, IRQ_BASE); io_wait();
    outb(PIC2_DATA, IRQ_BASE + 8); io_wait();

    /* Slave PIC is on master IRQ2. */
    outb(PIC1_DATA, 0x04); io_wait();
    outb(PIC2_DATA, 0x02); io_wait();

    /* 8086 mode. */
    outb(PIC1_DATA, 0x01); io_wait();
    outb(PIC2_DATA, 0x01); io_wait();

    /*
     * Masks (1 = disabled). Enable only what MatrixOS uses:
     *   master: IRQ0 timer, IRQ1 keyboard, IRQ2 cascade
     *   slave:  IRQ12 mouse (bit 4)
     */
    outb(PIC1_DATA, 0xF8);
    outb(PIC2_DATA, 0xEF);
}

void irq_install_handler(int irq, irq_handler_t handler)
{
    if (irq < 0 || irq >= 16)
        return;
    for (int i = 0; i < 4; i++)
        if (!irq_handlers[irq][i] || irq_handlers[irq][i] == handler)
        {
            irq_handlers[irq][i] = handler;
            return;
        }
}

void irq_unmask(int irq)
{
    if (irq < 8)
        outb(PIC1_DATA, inb(PIC1_DATA) & (unsigned char)~(1 << irq));
    else
    {
        outb(PIC2_DATA, inb(PIC2_DATA) & (unsigned char)~(1 << (irq - 8)));
        outb(PIC1_DATA, inb(PIC1_DATA) & (unsigned char)~(1 << 2));
    }
}

void interrupt_dispatch(struct interrupt_frame *frame)
{
    unsigned int n = frame->int_no;

    if (n == SYSCALL_VECTOR)
    {
        syscall_dispatch(frame);
        return;
    }

    /* An app's first maths instruction since another app had the maths unit. */
    if (n == 7 && (frame->cs & 3) == 3)
    {
        proc_fpu_trap();
        return;
    }

    /* A CPU exception inside an app closes the app, not the system. */
    if (n < IRQ_BASE && (frame->cs & 3) == 3)
    {
        proc_fault(frame);
        return;
    }

    if (n < IRQ_BASE)
    {
        kernel_panic(
            n < sizeof(exception_names) / sizeof(exception_names[0])
                ? exception_names[n]
                : "CPU EXCEPTION",
            frame->eip);
        return;
    }

    int irq = n - IRQ_BASE;

    /*
     * IRQ7 / IRQ15 can be "spurious" (noise on the line). Check the
     * PIC's in-service register and ignore it if nothing is there.
     */
    if (irq == 7 || irq == 15)
    {
        unsigned short port = irq == 7 ? PIC1_COMMAND : PIC2_COMMAND;
        outb(port, 0x0B);
        if (!(inb(port) & 0x80))
        {
            if (irq == 15)
                outb(PIC1_COMMAND, PIC_EOI);
            return;
        }
    }

    for (int i = 0; i < 4 && irq_handlers[irq][i]; i++)
        irq_handlers[irq][i]();

    if (irq >= 8)
        outb(PIC2_COMMAND, PIC_EOI);
    outb(PIC1_COMMAND, PIC_EOI);

    /* Timer tick while an app is running: make sure it isn't stuck. */
    if (irq == 0 && (frame->cs & 3) == 3)
        proc_timer(frame);
}

void interrupts_init(void)
{
    /* 0x8E: present, ring 0 only, 32-bit interrupt gate. */
    for (int i = 0; i < 48; i++)
        idt_set_gate(i, isr_stub_table[i], 0x8E);

    /* 0xEE: same, but apps (ring 3) may call it - the system call. */
    idt_set_gate(SYSCALL_VECTOR, isr_stub_table[SYSCALL_VECTOR], 0xEE);

    idt_descriptor.limit = sizeof(idt) - 1;
    idt_descriptor.base = (unsigned int)idt;
    idt_load();

    pic_remap();
}
