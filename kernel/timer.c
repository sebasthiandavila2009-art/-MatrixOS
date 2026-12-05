/*
 * MatrixOS timer
 *
 * Programs the PIT (8253/8254 chip) to fire IRQ0 TIMER_HZ times per
 * second and counts the ticks.
 */
#include "../include/matrixos.h"

#define PIT_FREQUENCY 1193182
#define PIT_CHANNEL0  0x40
#define PIT_COMMAND   0x43

static volatile unsigned int ticks = 0;

static void timer_irq(void)
{
    ticks++;
    sound_tick();
}

void timer_init(void)
{
    unsigned int divisor = PIT_FREQUENCY / TIMER_HZ;

    irq_install_handler(0, timer_irq);

    outb(PIT_COMMAND, 0x36);                  /* channel 0, lo/hi, square wave */
    outb(PIT_CHANNEL0, divisor & 0xFF);
    outb(PIT_CHANNEL0, (divisor >> 8) & 0xFF);
}

unsigned int timer_ticks(void)
{
    return ticks;
}

void timer_sleep(unsigned int count)
{
    unsigned int start = ticks;

    while (ticks - start < count)
        cpu_idle();
}
