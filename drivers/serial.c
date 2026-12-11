/*
 * MatrixOS serial port (COM1): a log for finding problems.
 *
 * Everything written with serial_write goes out of COM1 at 115200 baud.
 * In QEMU, add "-serial stdio" (or "-serial file:log.txt") to see it.
 * On a real PC it needs a serial cable; without a port nothing happens.
 */
#include "../include/matrixos.h"

#define COM1 0x3F8

static int ready;

void serial_init(void)
{
    outb(COM1 + 1, 0x00);       /* no interrupts */
    outb(COM1 + 3, 0x80);       /* set the speed: */
    outb(COM1 + 0, 0x01);       /*   115200 baud */
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);       /* 8 bits, no parity, 1 stop bit */
    outb(COM1 + 2, 0xC7);       /* FIFO on */
    outb(COM1 + 4, 0x03);

    /* Is there a port at all? (An empty bus reads 0xFF.) */
    ready = inb(COM1 + 5) != 0xFF;
}

void serial_write(const char *text)
{
    if (!ready)
        return;

    for (; *text; text++)
    {
        if (*text == '\n')
        {
            for (int i = 0; i < 10000 && !(inb(COM1 + 5) & 0x20); i++)
                ;
            outb(COM1, '\r');
        }
        for (int i = 0; i < 10000 && !(inb(COM1 + 5) & 0x20); i++)
            ;
        outb(COM1, (unsigned char)*text);
    }
}
