// MatrixOS Keyboard Driver
// Version 0.7 - Interrupt driven, Shift / Caps Lock

#include "../include/matrixos.h"

#define KEYBOARD_DATA 0x60

#define BUFFER_SIZE 64

/*
 * IRQ1 puts raw scancodes here; keyboard_get_char() takes them out.
 * One writer (the interrupt) and one reader (the main loop), so no
 * locking is needed.
 */
static volatile unsigned char buffer[BUFFER_SIZE];
static volatile unsigned int buffer_head = 0;
static volatile unsigned int buffer_tail = 0;

static int shift_down = 0;
static int caps_lock = 0;
static int extended = 0;

/* Scancode set 1 -> character, without and with Shift. */
static const char normal_map[0x3A] = {
    0, 27, '1','2','3','4','5','6','7','8','9','0','-','=','\b',
    '\t','q','w','e','r','t','y','u','i','o','p','[',']','\n',
    0, 'a','s','d','f','g','h','j','k','l',';','\'','`',
    0, '\\','z','x','c','v','b','n','m',',','.','/', 0,
    '*', 0, ' '
};

static const char shift_map[0x3A] = {
    0, 27, '!','@','#','$','%','^','&','*','(',')','_','+','\b',
    '\t','Q','W','E','R','T','Y','U','I','O','P','{','}','\n',
    0, 'A','S','D','F','G','H','J','K','L',':','"','~',
    0, '|','Z','X','C','V','B','N','M','<','>','?', 0,
    '*', 0, ' '
};

static void keyboard_irq(void)
{
    unsigned char scancode = inb(KEYBOARD_DATA);
    unsigned int next = (buffer_head + 1) % BUFFER_SIZE;

    if (next != buffer_tail)        /* drop keys if the buffer is full */
    {
        buffer[buffer_head] = scancode;
        buffer_head = next;
    }
}

void keyboard_init(void)
{
    irq_install_handler(1, keyboard_irq);
}

/*
 * Return the next typed character, or 0 if there is none.
 * Handles Shift and Caps Lock; ignores key releases and keys that
 * don't produce a character.
 */
char keyboard_get_char(void)
{
    while (buffer_tail != buffer_head)
    {
        unsigned char scancode = buffer[buffer_tail];
        buffer_tail = (buffer_tail + 1) % BUFFER_SIZE;

        if (scancode == 0xE0)
        {
            extended = 1;
            continue;
        }

        int released = scancode & 0x80;
        unsigned char key = scancode & 0x7F;

        if (extended)
        {
            extended = 0;

            if (released)
                continue;

            switch (key)
            {
            case 0x1C: return '\n';            /* keypad Enter */
            case 0x48: return KEY_UP;
            case 0x50: return KEY_DOWN;
            case 0x4B: return KEY_LEFT;
            case 0x4D: return KEY_RIGHT;
            }
            continue;
        }

        if (key == 0x2A || key == 0x36)          /* left / right Shift */
        {
            shift_down = !released;
            continue;
        }

        if (released)
            continue;

        if (key == 0x3A)                         /* Caps Lock */
        {
            caps_lock = !caps_lock;
            continue;
        }

        if (key >= sizeof(normal_map))
            continue;

        char c = shift_down ? shift_map[key] : normal_map[key];

        if (caps_lock)
        {
            if (c >= 'a' && c <= 'z')
                c = c - 'a' + 'A';
            else if (c >= 'A' && c <= 'Z')
                c = c - 'A' + 'a';
        }

        if (c)
            return c;
    }

    return 0;
}
