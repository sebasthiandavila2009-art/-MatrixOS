// MatrixOS PS/2 Mouse Driver
// Version 0.7 - Interrupt driven

#include "../include/matrixos.h"

#define MOUSE_DATA_PORT    0x60
#define MOUSE_STATUS_PORT  0x64
#define MOUSE_COMMAND_PORT 0x64

#define BUFFER_SIZE 128

/* IRQ12 puts raw mouse bytes here; mouse_get_packet() assembles them. */
static volatile unsigned char buffer[BUFFER_SIZE];
static volatile unsigned int buffer_head = 0;
static volatile unsigned int buffer_tail = 0;

static int wait_write(void)
{
    unsigned int timeout = 100000;

    while (timeout--)
    {
        if ((inb(MOUSE_STATUS_PORT) & 2) == 0)
            return 1;
    }

    return 0;
}

static int wait_controller_read(void)
{
    unsigned int timeout = 100000;

    while (timeout--)
    {
        if (inb(MOUSE_STATUS_PORT) & 1)
            return 1;
    }

    return 0;
}

static void mouse_command(unsigned char command)
{
    if (!wait_write())
        return;

    outb(MOUSE_COMMAND_PORT, 0xD4);

    if (!wait_write())
        return;

    outb(MOUSE_DATA_PORT, command);
}

/*
 * Wait for the mouse's reply to a command (normally 0xFA = ACK)
 * and throw it away. The reply can take a moment to arrive, so we
 * WAIT for it instead of only checking once - otherwise a late ACK
 * would be mistaken for the first byte of a movement packet.
 */
static void discard_mouse_response(void)
{
    unsigned int timeout = 100000;

    while (timeout--)
    {
        if ((inb(MOUSE_STATUS_PORT) & 1) == 0)
            continue;

        (void)inb(MOUSE_DATA_PORT);
        return;
    }
}

static void mouse_irq(void)
{
    unsigned char value = inb(MOUSE_DATA_PORT);
    unsigned int next = (buffer_head + 1) % BUFFER_SIZE;

    if (next != buffer_tail)
    {
        buffer[buffer_head] = value;
        buffer_head = next;
    }
}

/*
 * Must run with interrupts still disabled: it talks to the PS/2
 * controller by polling.
 */
void mouse_init(void)
{
    unsigned char config;

    /* Enable the PS/2 auxiliary (mouse) port. */
    if (!wait_write())
        return;

    outb(MOUSE_COMMAND_PORT, 0xA8);

    /* Read controller configuration. */
    if (!wait_write())
        return;

    outb(MOUSE_COMMAND_PORT, 0x20);

    if (!wait_controller_read())
        return;

    config = inb(MOUSE_DATA_PORT);

    /*
     * Bit 0: keyboard interrupt (IRQ1) on
     * Bit 1: mouse interrupt (IRQ12) on
     * Bit 5: clear = mouse clock enabled
     */
    config |= 0x03;
    config &= (unsigned char)~0x20;

    if (!wait_write())
        return;

    outb(MOUSE_COMMAND_PORT, 0x60);

    if (!wait_write())
        return;

    outb(MOUSE_DATA_PORT, config);

    /* Disable reporting while configuring. */
    mouse_command(0xF5);
    discard_mouse_response();

    /* Defaults. */
    mouse_command(0xF6);
    discard_mouse_response();

    /* Enable movement reporting. */
    mouse_command(0xF4);
    discard_mouse_response();

    irq_install_handler(12, mouse_irq);
}

int mouse_get_packet(
    int *dx,
    int *dy,
    unsigned char *buttons)
{
    static unsigned char packet[3];
    static int packet_index = 0;

    while (buffer_tail != buffer_head)
    {
        unsigned char value = buffer[buffer_tail];
        buffer_tail = (buffer_tail + 1) % BUFFER_SIZE;

        /*
         * PS/2 packet byte 0 always has bit 3 set. If it isn't,
         * we're out of sync: drop bytes until a real packet starts.
         */
        if (packet_index == 0 && !(value & 0x08))
            continue;

        packet[packet_index++] = value;

        if (packet_index < 3)
            continue;

        packet_index = 0;

        *buttons = packet[0] & 0x07;

        /*
         * Movement is a 9-bit signed value: the low 8 bits are in
         * bytes 1/2, the sign bits are byte 0 bits 4 (X) and 5 (Y).
         */
        *dx = (int)packet[1] - ((packet[0] & 0x10) ? 256 : 0);
        *dy = (int)packet[2] - ((packet[0] & 0x20) ? 256 : 0);

        /* Overflow bits set: the movement value is garbage. */
        if (packet[0] & 0xC0)
        {
            *dx = 0;
            *dy = 0;
        }

        return 1;
    }

    return 0;
}
