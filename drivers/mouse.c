// MatrixOS PS/2 Mouse Driver
// Version 0.8 - Interrupt driven, scroll wheel

#include "../include/matrixos.h"

#define MOUSE_DATA_PORT    0x60
#define MOUSE_STATUS_PORT  0x64
#define MOUSE_COMMAND_PORT 0x64

#define BUFFER_SIZE 128

/* IRQ12 puts raw mouse bytes here; mouse_get_packet() assembles them. */
static volatile unsigned char buffer[BUFFER_SIZE];
static volatile unsigned int buffer_head = 0;
static volatile unsigned int buffer_tail = 0;

/* 3 for a plain mouse, 4 once the scroll wheel has been switched on. */
static int packet_size = 3;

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

/* Wait for one byte from the mouse; returns -1 on timeout. */
static int read_mouse_byte(void)
{
    unsigned int timeout = 100000;

    while (timeout--)
    {
        if (inb(MOUSE_STATUS_PORT) & 1)
            return inb(MOUSE_DATA_PORT);
    }

    return -1;
}

static void set_sample_rate(unsigned char rate)
{
    mouse_command(0xF3);
    discard_mouse_response();
    mouse_command(rate);
    discard_mouse_response();
}

/* A mouse byte (from the interrupt, or found waiting by the keyboard driver). */
void mouse_take_byte(unsigned char value)
{
    unsigned int next = (buffer_head + 1) % BUFFER_SIZE;

    if (next != buffer_tail)
    {
        buffer[buffer_head] = value;
        buffer_head = next;
    }
}

static void mouse_irq(void)
{
    unsigned char status = inb(MOUSE_STATUS_PORT);
    if (!(status & 1))
        return;

    /* A keyboard byte (bit 5 clear) waiting here belongs to the keyboard. */
    unsigned char value = inb(MOUSE_DATA_PORT);
    if (!(status & 0x20))
    {
        keyboard_take_byte(value);
        return;
    }

    mouse_take_byte(value);
}

/*
 * Must run with interrupts still disabled: it talks to the PS/2
 * controller by polling.
 */
void mouse_init(void)
{
    unsigned char config;

    /* Anything left in the controller (keys pressed during boot, replies)
       would be read as the configuration below: throw it away first. */
    for (int i = 0; i < 64 && (inb(MOUSE_STATUS_PORT) & 1); i++)
        (void)inb(MOUSE_DATA_PORT);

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
    /*
     * Also make sure the keyboard stays on whatever was read: bit 4 clear =
     * keyboard clock enabled, bit 6 set = scancodes translated to set 1.
     */
    config |= 0x43;
    config &= (unsigned char)~0x30;

    if (!wait_write())
        return;

    outb(MOUSE_COMMAND_PORT, 0x60);

    if (!wait_write())
        return;

    outb(MOUSE_DATA_PORT, config);

    /* And switch the keyboard port on (in case it was off). */
    if (wait_write())
        outb(MOUSE_COMMAND_PORT, 0xAE);

    /* Disable reporting while configuring. */
    mouse_command(0xF5);
    discard_mouse_response();

    /* Defaults. */
    mouse_command(0xF6);
    discard_mouse_response();

    /*
     * The "IntelliMouse" knock: sample rates 200, 100, 80 in a row.
     * A mouse with a scroll wheel then reports ID 3 and starts
     * sending 4-byte packets (the 4th byte is the wheel).
     */
    set_sample_rate(200);
    set_sample_rate(100);
    set_sample_rate(80);

    mouse_command(0xF2);                /* get device ID */
    if (read_mouse_byte() == 0xFA && read_mouse_byte() == 3)
        packet_size = 4;

    /* Enable movement reporting. */
    mouse_command(0xF4);
    discard_mouse_response();

    irq_install_handler(12, mouse_irq);
}

int mouse_get_packet(
    int *dx,
    int *dy,
    int *dz,
    unsigned char *buttons)
{
    static unsigned char packet[4];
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

        if (packet_index < packet_size)
            continue;

        packet_index = 0;

        *buttons = packet[0] & 0x07;

        /*
         * Movement is a 9-bit signed value: the low 8 bits are in
         * bytes 1/2, the sign bits are byte 0 bits 4 (X) and 5 (Y).
         */
        *dx = (int)packet[1] - ((packet[0] & 0x10) ? 256 : 0);
        *dy = (int)packet[2] - ((packet[0] & 0x20) ? 256 : 0);

        /* Wheel: low 4 bits of byte 3, signed. Positive = towards you. */
        *dz = 0;

        if (packet_size == 4)
        {
            int z = packet[3] & 0x0F;
            *dz = z >= 8 ? z - 16 : z;
        }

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
