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

void rtc_read_date(int *year, int *month, int *day)
{
    unsigned char status_b;
    int d, mo, y, century;
    int tries = 1000;

    while ((cmos_read(0x0A) & 0x80) && tries--)
        ;

    d = cmos_read(0x07);
    mo = cmos_read(0x08);
    y = cmos_read(0x09);
    century = cmos_read(0x32);      /* not on every PC; checked below */
    status_b = cmos_read(0x0B);

    if (!(status_b & 0x04))
    {
        d = bcd_to_binary(d);
        mo = bcd_to_binary(mo);
        y = bcd_to_binary(y);
        century = bcd_to_binary(century);
    }

    if (century >= 19 && century <= 30)
        y += century * 100;
    else
        y += 2000;

    *year = y;
    *month = (mo >= 1 && mo <= 12) ? mo : 1;
    *day = (d >= 1 && d <= 31) ? d : 1;
}

/* Sakamoto's method. 0 = Sunday. */
int day_of_week(int year, int month, int day)
{
    static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };

    if (month < 3)
        year -= 1;

    return (year + year / 4 - year / 100 + year / 400 + t[month - 1] + day) % 7;
}

int days_in_month(int year, int month)
{
    static const int days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;

    return days[month - 1] + (month == 2 && leap);
}
