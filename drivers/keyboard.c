// MatrixOS Keyboard Driver
// Version 0.8 - Interrupt driven, Shift / Caps Lock / Ctrl, arrows and editing keys

#include "../include/matrixos.h"
#include "../include/ui.h"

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
static int ctrl_down = 0;
static int alt_down = 0;
static int caps_lock = 0;
static int extended = 0;
static volatile int heard_keyboard = 0;     /* any byte from the keyboard since boot */
static volatile unsigned int dbg_irq, dbg_irq_bytes, dbg_poll_bytes, dbg_wakes, dbg_last;
static volatile int dbg_config = -2, dbg_ack = -2;
static unsigned int dbg_chars;
static unsigned char dbg_hist[8];
static unsigned int dbg_hist_n;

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

/* A keyboard byte (from the interrupt, or found waiting by the mouse driver). */
void keyboard_take_byte(unsigned char scancode)
{
    unsigned int next = (buffer_head + 1) % BUFFER_SIZE;

    heard_keyboard = 1;
    dbg_irq_bytes++;
    dbg_last = scancode;

    if (next != buffer_tail)        /* drop keys if the buffer is full */
    {
        buffer[buffer_head] = scancode;
        buffer_head = next;
    }
}

static void keyboard_irq(void)
{
    dbg_irq++;

    /* Already taken (by keyboard_get_char)? Then there's nothing to read. */
    unsigned char status = inb(0x64);
    if (!(status & 1))
        return;

    /*
     * The keyboard and the mouse share one data port. If what's waiting
     * is a mouse byte (bit 5), it goes to the mouse: read as a key it
     * could look like Ctrl or Alt being held, and typing would stop.
     */
    unsigned char value = inb(KEYBOARD_DATA);
    if (status & 0x20)
        mouse_take_byte(value);
    else
        keyboard_take_byte(value);
}

void keyboard_init(void)
{
    irq_install_handler(1, keyboard_irq);
}

/*
 * At the end of boot (interrupts still off): tell the keyboard itself to
 * send keys (0xF4, "enable scanning"). Some setups leave it silent after
 * the controller is set up for the mouse, so the login screen could not
 * be typed into even though the mouse worked.
 */
static void kbc_wait_write(void)
{
    for (int i = 0; i < 100000 && (inb(0x64) & 2); i++)
        ;
}

/* Read a reply from the controller itself (not a mouse byte); -1 if none came. */
static int kbc_read_reply(void)
{
    for (int i = 0; i < 200000; i++)
    {
        unsigned char status = inb(0x64);
        if (status & 1)
        {
            unsigned char value = inb(KEYBOARD_DATA);
            if (!(status & 0x20))
                return value;
        }
    }
    return -1;
}

void keyboard_wake(void)
{
    unsigned int flags;
    __asm__ volatile ("pushfl; popl %0; cli" : "=r"(flags) : : "memory");

    for (int i = 0; i < 64 && (inb(0x64) & 1); i++)
        (void)inb(KEYBOARD_DATA);

    /* The controller: keyboard + mouse interrupts on, both ports on,
       scancodes translated to set 1. */
    kbc_wait_write();
    outb(0x64, 0x20);
    int config = kbc_read_reply();
    dbg_config = config;
    dbg_wakes++;
    if (config >= 0)
    {
        config |= 0x43;
        config &= ~0x30;
        kbc_wait_write();
        outb(0x64, 0x60);
        kbc_wait_write();
        outb(KEYBOARD_DATA, (unsigned char)config);
    }

    kbc_wait_write();
    outb(0x64, 0xAE);                           /* keyboard port on */

    kbc_wait_write();
    outb(KEYBOARD_DATA, 0xF4);                  /* the keyboard: send keys */
    dbg_ack = kbc_read_reply();                 /* its ACK (0xFA) */

    /* The interrupt controller: keyboard (IRQ 1) and the cascade (IRQ 2) unmasked. */
    outb(0x21, inb(0x21) & (unsigned char)~0x06);

    if (flags & 0x200)
        __asm__ volatile ("sti" : : : "memory");
}

/*
 * Called often from the login screen and the desktop. Until the keyboard
 * has sent anything at all, wake it again every couple of seconds (a few
 * times): on some QEMU setups it stays silent after boot.
 */
void keyboard_watch(void)
{
    static unsigned int next_try = 0;
    static int tries = 0;

    if (heard_keyboard || tries >= 6)
        return;

    unsigned int now = timer_ticks();
    if (!next_try)
        next_try = now + TIMER_HZ * 2;
    if (now < next_try)
        return;

    next_try = now + TIMER_HZ * 2;
    tries++;
    keyboard_wake();
}

/*
 * Return the next typed character, or 0 if there is none.
 * Handles Shift and Caps Lock; ignores key releases and keys that
 * don't produce a character.
 */
static char get_char(void);

char keyboard_get_char(void)
{
    char c = get_char();
    if (c)
        dbg_chars++;
    return c;
}

static char get_char(void)
{
    /*
     * A byte waiting in the controller with no interrupt for it (a lost
     * interrupt would leave the keyboard silent forever): take it now.
     * Bit 0 = data waiting, bit 5 = it's from the mouse.
     */
    if (buffer_tail == buffer_head)
    {
        unsigned int flags;
        __asm__ volatile ("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
        unsigned char status = inb(0x64);
        if (status & 1)
        {
            unsigned char value = inb(KEYBOARD_DATA);
            if (status & 0x20)
                mouse_take_byte(value);
            else
            {
                heard_keyboard = 1;
                dbg_poll_bytes++;
                dbg_last = value;
                buffer[buffer_head] = value;
                buffer_head = (buffer_head + 1) % BUFFER_SIZE;
            }
        }
        if (flags & 0x200)
            __asm__ volatile ("sti" : : : "memory");
    }

    while (buffer_tail != buffer_head)
    {
        unsigned char scancode = buffer[buffer_tail];
        buffer_tail = (buffer_tail + 1) % BUFFER_SIZE;
        dbg_hist[dbg_hist_n++ & 7] = scancode;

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

            if (key == 0x1D)                    /* right Ctrl */
            {
                ctrl_down = !released;
                continue;
            }

            if (key == 0x38)                    /* right Alt (AltGr) */
            {
                if (released && alt_down)
                {
                    alt_down = 0;
                    return KEY_ALT_UP;
                }
                alt_down = !released;
                continue;
            }

            if (key == 0x2A || key == 0x36)     /* fake Shift around some keys */
                continue;

            if (released)
                continue;

            switch (key)
            {
            case 0x1C: return '\n';            /* keypad Enter */
            case 0x48: return shift_down ? KEY_SEL_UP : KEY_UP;
            case 0x50: return shift_down ? KEY_SEL_DOWN : KEY_DOWN;
            case 0x4B: return shift_down ? KEY_SEL_LEFT : KEY_LEFT;
            case 0x4D: return shift_down ? KEY_SEL_RIGHT : KEY_RIGHT;
            case 0x47: return shift_down ? KEY_SEL_HOME : KEY_HOME;
            case 0x4F: return shift_down ? KEY_SEL_END : KEY_END;
            case 0x49: return KEY_PAGE_UP;
            case 0x51: return KEY_PAGE_DOWN;
            case 0x53: return KEY_DELETE;
            case 0x37: return KEY_PRINT_SCREEN;     /* (comes as E0 2A E0 37) */
            }
            continue;
        }

        if (key == 0x1D)                         /* left Ctrl */
        {
            ctrl_down = !released;
            continue;
        }

        if (key == 0x38)                         /* left Alt */
        {
            if (released && alt_down)
            {
                alt_down = 0;
                return KEY_ALT_UP;
            }
            alt_down = !released;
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

        if (alt_down && key == 0x0F)             /* Alt + Tab */
            return KEY_ALT_TAB;

        if (ctrl_down)
        {
            /* Ctrl shortcuts: only the editing ones mean something. */
            switch (normal_map[key])
            {
            case 't': return KEY_NEW_TAB;
            case 'w': return KEY_CLOSE_TAB;
            case 'l': return KEY_FOCUS_BAR;
            case '\t': return KEY_NEXT_TAB;
            case 'a': return KEY_SELECT_ALL;
            case 'c': return KEY_COPY;
            case 'v': return KEY_PASTE;
            case 'x': return KEY_CUT;
            case 's': return KEY_SAVE;
            }
            continue;
        }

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

/* Numbers for finding keyboard trouble (shown on the login screen in debug builds). */
void keyboard_debug(char *out, int max)
{
    static const char hex[] = "0123456789ABCDEF";
    char n[12];
    const unsigned int v[6] = { dbg_irq, dbg_irq_bytes, dbg_poll_bytes, dbg_wakes, dbg_last, inb(0x21) };
    const char *names[6] = { "irq1 ", " bytes ", " polled ", " wakes ", " last ", " pic " };

    out[0] = 0;
    for (int i = 0; i < 6; i++)
    {
        str_append(out, names[i], max);
        if (i >= 4)
        {
            n[0] = hex[(v[i] >> 4) & 15]; n[1] = hex[v[i] & 15]; n[2] = 0;
        }
        else
            str_number(n, v[i]);
        str_append(out, n, max);
    }
    str_append(out, " cfg ", max);
    if (dbg_config < 0) str_append(out, "none", max);
    else { n[0] = hex[(dbg_config >> 4) & 15]; n[1] = hex[dbg_config & 15]; n[2] = 0; str_append(out, n, max); }
    str_append(out, " ack ", max);
    if (dbg_ack < 0) str_append(out, "none", max);
    else { n[0] = hex[(dbg_ack >> 4) & 15]; n[1] = hex[dbg_ack & 15]; n[2] = 0; str_append(out, n, max); }
    str_append(out, " chars ", max);
    str_number(n, dbg_chars);
    str_append(out, n, max);
    str_append(out, " mods ", max);
    n[0] = '0' + shift_down; n[1] = '0' + ctrl_down; n[2] = '0' + alt_down; n[3] = '0' + caps_lock; n[4] = '0' + extended; n[5] = 0;
    str_append(out, n, max);
    str_append(out, " q ", max);
    str_number(n, (buffer_head - buffer_tail) % BUFFER_SIZE);
    str_append(out, n, max);
    str_append(out, " h", max);
    for (unsigned int i = 0; i < 8; i++)
    {
        unsigned char b = dbg_hist[(dbg_hist_n + i) & 7];
        n[0] = ' '; n[1] = hex[b >> 4]; n[2] = hex[b & 15]; n[3] = 0;
        str_append(out, n, max);
    }
    str_append(out, " map ", max);
    {
        unsigned int sum = 0;
        for (unsigned int i = 0; i < sizeof(normal_map); i++)
            sum = sum * 31 + (unsigned char)normal_map[i] + (unsigned char)shift_map[i];
        str_number(n, sum % 100000);
        str_append(out, n, max);
        n[0] = ' '; n[1] = normal_map[0x1F] ? normal_map[0x1F] : '?'; n[2] = normal_map[0x1E] ? normal_map[0x1E] : '?'; n[3] = 0;
        str_append(out, n, max);
    }
    str_append(out, " status ", max);
    unsigned int st = inb(0x64);
    n[0] = hex[(st >> 4) & 15]; n[1] = hex[st & 15]; n[2] = 0;
    str_append(out, n, max);
}
