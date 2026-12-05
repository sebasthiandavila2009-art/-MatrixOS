/*
 * MatrixOS real-time clock
 *
 * Reads the time from the CMOS clock chip (the battery-backed clock
 * that keeps time while the PC is off).
 */
#include "../include/matrixos.h"

#define CMOS_ADDRESS 0x70
#define CMOS_DATA    0x71

static unsigned char cmos_read(unsigned char reg)
{
    outb(CMOS_ADDRESS, reg);
    return inb(CMOS_DATA);
}

static int bcd_to_binary(int value)
{
    return (value & 0x0F) + ((value >> 4) * 10);
}

void rtc_read(int *hour, int *minute, int *second)
{
    int h, m, s;
    unsigned char status_b;
    int tries = 1000;

    /* Don't read in the middle of the chip updating its registers. */
    while ((cmos_read(0x0A) & 0x80) && tries--)
        ;

    s = cmos_read(0x00);
    m = cmos_read(0x02);
    h = cmos_read(0x04);
    status_b = cmos_read(0x0B);

    int pm = h & 0x80;
    h &= 0x7F;

    /* Bit 2 set = binary values, clear = BCD (the usual case). */
    if (!(status_b & 0x04))
    {
        s = bcd_to_binary(s);
        m = bcd_to_binary(m);
        h = bcd_to_binary(h);
    }

    /* Bit 1 clear = 12-hour mode. */
    if (!(status_b & 0x02))
    {
        if (h == 12)
            h = 0;
        if (pm)
            h += 12;
    }

    *hour = h % 24;
    *minute = m % 60;
    *second = s % 60;
}
