/*
 * MatrixOS timer
 *
 * The PIT (8253/8254 chip) fires IRQ0 1000 times a second: timer_ms()
 * counts those, for smooth animation (60 frames a second needs better
 * than the 10ms steps of the old 100Hz timer). Every 10th one is a
 * "tick" (TIMER_HZ, 100 a second): what the rest of MatrixOS and the
 * apps count in, and when the sound mixer runs.
 */
#include "../include/matrixos.h"

#define PIT_FREQUENCY 1193182
#define PIT_CHANNEL0  0x40
#define PIT_COMMAND   0x43
#define IRQ_HZ        1000

static volatile unsigned int ticks = 0;
static volatile unsigned int ms = 0;
static int part = 0;

static void timer_irq(void)
{
    ms++;
    if (++part >= IRQ_HZ / TIMER_HZ)
    {
        part = 0;
        ticks++;
        sound_tick();
    }
}

void timer_init(void)
{
    unsigned int divisor = PIT_FREQUENCY / IRQ_HZ;

    irq_install_handler(0, timer_irq);

    outb(PIT_COMMAND, 0x36);                  /* channel 0, lo/hi, square wave */
    outb(PIT_CHANNEL0, divisor & 0xFF);
    outb(PIT_CHANNEL0, (divisor >> 8) & 0xFF);
}

unsigned int timer_ticks(void)
{
    return ticks;
}

unsigned int timer_ms(void)
{
    return ms;
}

void timer_sleep(unsigned int count)
{
    unsigned int start = ticks;

    while (ticks - start < count)
        cpu_idle();
}
