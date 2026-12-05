/*
 * MatrixOS sound driver
 *
 * Two kinds of hardware:
 *
 *   - Sound Blaster 16 (QEMU: -device sb16): real audio. MatrixOS runs a
 *     small synthesizer: up to SOUND_VOICES notes at once (so tunes can
 *     have a melody and a bass line), each a soft triangle-ish wave with
 *     a short fade in and out so notes don't click. Samples go to the card
 *     by DMA, 22050 times a second, 8-bit mono.
 *   - PC speaker: the beeper every PC has. One note at a time, square
 *     wave, used when there's no Sound Blaster.
 *
 * Apps (and the system) hand over a list of notes per voice; the timer
 * steps through them 100 times a second, so playback keeps going while
 * the app waits for events.
 *
 * The Sound Blaster only runs while something is playing: it's started
 * when a sound begins and paused again after a second of silence.
 */
#include "../include/matrixos.h"

/* ---------- Sound Blaster 16 ---------- */

#define SB_BASE       0x220
#define SB_MIXER_ADDR (SB_BASE + 0x4)
#define SB_MIXER_DATA (SB_BASE + 0x5)
#define SB_RESET      (SB_BASE + 0x6)
#define SB_READ       (SB_BASE + 0xA)
#define SB_WRITE      (SB_BASE + 0xC)
#define SB_STATUS     (SB_BASE + 0xE)       /* also acknowledges 8-bit IRQs */
#define SB_IRQ        5
#define SB_DMA        1                     /* 8-bit DMA channel */

#define RATE          22050
#define HALF          1024                  /* samples per IRQ (~46ms) */

/* DMA can only reach the first 16MB and can't cross a 64KB line: keep
   the buffer in the kernel's own (low) memory. */
static unsigned char dma_buffer[HALF * 2] __attribute__((aligned(4096)));
static int next_half = 0;

static int sb16 = 0;

/* Turn interrupts off, and later back to how they were. */
static unsigned int irq_off(void)
{
    unsigned int flags;
    __asm__ volatile ("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static void irq_restore(unsigned int flags)
{
    if (flags & 0x200)
        __asm__ volatile ("sti" : : : "memory");
}
static volatile int sb_running = 0;     /* DMA + interrupts going */
static volatile int quiet_ticks = 0;

/* ---------- PC speaker (PIT channel 2) ---------- */

#define PIT_CHANNEL2 0x42
#define PIT_COMMAND  0x43
#define SPEAKER_PORT 0x61

static unsigned int speaker_hz = 0;

static void speaker(unsigned int hz)
{
    if (hz == speaker_hz)
        return;

    speaker_hz = hz;

    if (!hz)
    {
        outb(SPEAKER_PORT, inb(SPEAKER_PORT) & 0xFC);
        return;
    }

    unsigned int divisor = 1193182 / hz;

    outb(PIT_COMMAND, 0xB6);                /* channel 2, square wave */
    outb(PIT_CHANNEL2, divisor & 0xFF);
    outb(PIT_CHANNEL2, (divisor >> 8) & 0xFF);
    outb(SPEAKER_PORT, inb(SPEAKER_PORT) | 3);
}

/* ---------- voices ---------- */

struct voice
{
    struct app_note *notes;         /* MAX_NOTES of them */
    int count;
    int position;                   /* next note to start */
    int remaining;                  /* ticks left of the current note */
    int length;                     /* ticks of the current note */
    int owner;
    volatile unsigned int hz;       /* sounding now (0 = silent) */
    volatile int gate;              /* 1 = note held */
    unsigned int phase, step;
    int level;                      /* envelope, 0..4096 */
};

static struct voice voices[SOUND_VOICES];
static int ready = 0;


/* ---------- the synthesizer (Sound Blaster) ---------- */

static int wave(unsigned int phase)
{
    /* Triangle (-128..127), with a touch of square for some brightness. */
    int t = (int)(phase >> 23);                         /* 0..511 */
    int tri = t < 256 ? t - 128 : 383 - t;
    int sq = phase & 0x80000000u ? 40 : -40;

    return (tri * 3 + sq) / 4;
}

static void render(unsigned char *out, int count)
{
    int volume = settings_get(SET_VOLUME);              /* 0..10 */

    for (int i = 0; i < count; i++)
    {
        int mix = 0;

        for (int v = 0; v < SOUND_VOICES; v++)
        {
            struct voice *s = &voices[v];

            if (s->gate && s->hz)
            {
                if (s->level < 4096)
                    s->level += 64;                     /* ~3ms fade in */
            }
            else if (s->level > 0)
            {
                s->level -= 24;                         /* ~8ms fade out */
                if (s->level < 0)
                    s->level = 0;
            }

            if (s->level > 0)
            {
                s->phase += s->step;
                mix += wave(s->phase) * s->level / 4096;
            }
        }

        /* Four voices at full level could reach 4x: keep it in range. */
        int sample = mix * volume / 22;

        if (sample > 127) sample = 127;
        if (sample < -128) sample = -128;

        out[i] = (unsigned char)(sample + 128);
    }
}

static int dsp_write(unsigned char value);

static void sb_irq(void)
{
    inb(SB_STATUS);                                     /* acknowledge */

    if (!sb_running)
        return;

    /* A second of silence: pause the card until the next sound. */
    if (quiet_ticks > TIMER_HZ)
    {
        dsp_write(0xD0);                                /* pause 8-bit DMA */
        dsp_write(0xDA);                                /* and leave auto mode */
        sb_running = 0;
        return;
    }

    render(dma_buffer + next_half * HALF, HALF);
    next_half ^= 1;
}

static int dsp_write(unsigned char value)
{
    /* The card says when it's ready for the next byte (bit 7 clear). */
    for (int i = 0; i < 100000; i++)
    {
        if (!(inb(SB_WRITE) & 0x80))
        {
            outb(SB_WRITE, value);
            return 1;
        }
    }

    return 0;
}

static int sb_detect(void)
{
    outb(SB_RESET, 1);
    for (int i = 0; i < 16; i++)
        io_wait();                                      /* >3 microseconds */
    outb(SB_RESET, 0);

    for (int i = 0; i < 10000; i++)
        if ((inb(SB_STATUS) & 0x80) && inb(SB_READ) == 0xAA)
            return 1;

    return 0;
}

/* Start the card playing (called when a sound begins, never from an interrupt). */
static void sb_start(void)
{
    unsigned int address = (unsigned int)dma_buffer;
    unsigned int length = HALF * 2;

    if (sb_running)
        return;

    unsigned int flags = irq_off();

    quiet_ticks = 0;
    next_half = 0;
    render(dma_buffer, HALF * 2);                       /* the first sound, both halves */

    /* DMA channel 1: auto-repeat, memory -> card. */
    outb(0x0A, 0x04 | SB_DMA);                          /* mask */
    outb(0x0C, 0);                                      /* reset flip-flop */
    outb(0x0B, 0x58 | SB_DMA);                          /* single, auto-init, read */
    outb(0x02, address & 0xFF);
    outb(0x02, (address >> 8) & 0xFF);
    outb(0x83, (address >> 16) & 0xFF);                 /* page */
    outb(0x03, (length - 1) & 0xFF);
    outb(0x03, ((length - 1) >> 8) & 0xFF);
    outb(0x0A, SB_DMA);                                 /* unmask */

    dsp_write(0xD1);                                    /* speaker on */
    dsp_write(0x41);                                    /* output rate */
    dsp_write((RATE >> 8) & 0xFF);
    dsp_write(RATE & 0xFF);
    dsp_write(0xC6);                                    /* 8-bit, auto-init, output */
    dsp_write(0x00);                                    /* mono, unsigned */
    dsp_write((HALF - 1) & 0xFF);                       /* IRQ every half */
    dsp_write(((HALF - 1) >> 8) & 0xFF);

    sb_running = 1;
    irq_restore(flags);
}


/* ---------- public ---------- */

void sound_init(void)
{
    for (int v = 0; v < SOUND_VOICES; v++)
    {
        voices[v].notes = kmalloc(MAX_NOTES * sizeof(struct app_note));
        voices[v].count = 0;
        voices[v].hz = 0;
        voices[v].gate = 0;
        voices[v].level = 0;
    }

    ready = voices[SOUND_VOICES - 1].notes != 0;
    sb16 = sb_detect();

    if (sb16)
    {
        /* IRQ 5 (QEMU's default too). The card stays quiet until a sound plays. */
        outb(SB_MIXER_ADDR, 0x80);
        outb(SB_MIXER_DATA, 0x02);
        irq_install_handler(SB_IRQ, sb_irq);
        irq_unmask(SB_IRQ);
    }
}

const char *sound_device(void)
{
    return sb16 ? "Sound Blaster 16" : "PC speaker";
}

int sound_play(int voice, const struct app_note *notes, int count, int owner)
{
    if (!ready || voice < 0 || voice >= SOUND_VOICES || count < 0)
        return 0;

    if (count > MAX_NOTES)
        count = MAX_NOTES;

    struct voice *s = &voices[voice];

    unsigned int flags = irq_off();
    for (int i = 0; i < count; i++)
        s->notes[i] = notes[i];
    s->count = count;
    s->position = 0;
    s->remaining = 0;
    s->owner = owner;
    s->gate = 0;
    s->hz = 0;
    irq_restore(flags);

    if (!count && !sb16)
        speaker(0);

    if (count && sb16)
        sb_start();

    return 1;
}

void sound_stop_owner(int owner)
{
    for (int v = 0; v < SOUND_VOICES; v++)
        if (voices[v].owner == owner && voices[v].count)
            sound_play(v, 0, 0, owner);
}

int sound_status(int voice)
{
    if (voice < 0 || voice >= SOUND_VOICES)
        return -1;

    struct voice *s = &voices[voice];

    if (!s->count || (s->position >= s->count && s->remaining <= 0))
        return -1;

    return s->position - 1;
}

/* 100 times a second, from the timer interrupt. */
void sound_tick(void)
{
    if (!ready)
        return;

    unsigned int loudest = 0;

    for (int v = 0; v < SOUND_VOICES; v++)
    {
        struct voice *s = &voices[v];

        if (!s->count)
            continue;

        if (s->remaining <= 0)
        {
            if (s->position >= s->count)
            {
                s->count = 0;               /* finished */
                s->gate = 0;
                s->hz = 0;
                continue;
            }

            struct app_note n = s->notes[s->position++];

            s->hz = n.hz;
            s->step = n.hz * 194783u;       /* 2^32 / 22050 per Hz */
            s->gate = n.hz != 0;
            s->remaining = n.ticks ? n.ticks : 1;
            s->length = s->remaining;
        }

        /* Let go just before the end, so repeated notes are heard. */
        if (s->remaining == 1 && s->length > 2)
            s->gate = 0;

        s->remaining--;

        if (s->gate && s->hz > loudest)
            loudest = s->hz;
    }

    /* Count silence, so the Sound Blaster can pause. */
    int busy = 0;
    for (int v = 0; v < SOUND_VOICES; v++)
        if (voices[v].count || voices[v].level > 0)
            busy = 1;
    quiet_ticks = busy ? 0 : quiet_ticks + 1;

    /* The PC speaker can only play one note: the highest (the melody). */
    if (!sb16)
        speaker(settings_get(SET_VOLUME) ? loudest : 0);
}

/* Built-in system sounds. */
void sound_chime(int which)
{
    static const struct app_note startup_hi[] = {
        { 523, 9 }, { 659, 9 }, { 784, 9 }, { 1047, 40 },
    };
    static const struct app_note startup_lo[] = {
        { 0, 9 }, { 262, 18 }, { 392, 40 },
    };
    static const struct app_note alarm[] = {
        { 1760, 12 }, { 0, 8 }, { 1760, 12 }, { 0, 8 }, { 1760, 12 }, { 0, 40 },
        { 1760, 12 }, { 0, 8 }, { 1760, 12 }, { 0, 8 }, { 1760, 12 }, { 0, 40 },
        { 1760, 12 }, { 0, 8 }, { 1760, 12 }, { 0, 8 }, { 1760, 12 },
    };
    static const struct app_note test[] = { { 880, 25 }, { 1175, 35 } };

    switch (which)
    {
    case SOUND_STARTUP:
        sound_play(2, startup_hi, 4, 0);
        sound_play(3, startup_lo, 3, 0);
        break;
    case SOUND_ALARM:
        sound_play(3, alarm, sizeof(alarm) / sizeof(alarm[0]), 0);
        break;
    default:
        sound_play(3, test, 2, 0);
        break;
    }
}
