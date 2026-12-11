/*
 * MatrixOS sound driver
 *
 * Two kinds of hardware:
 *
 *   - Sound Blaster 16 (QEMU: -device sb16): real audio, 16-bit stereo at
 *     44100 samples a second, by DMA (channel 5). Three things are mixed:
 *     a small synthesizer (up to SOUND_VOICES notes at once, so tunes can
 *     have a melody and a bass line, each a soft triangle-ish wave with a
 *     short fade in and out so notes don't click), and recorded system
 *     sounds (assets/sounds.bin, kept on the disk), up to 4 at once, and
 *     a stream of samples from an app (music: WAV, MP3).
 *   - Intel AC'97 (QEMU: -device AC97; many real PCs from 2000-2010):
 *     the same 16-bit stereo sound, by PCI bus mastering. Used when
 *     there's no Sound Blaster.
 *   - PC speaker: the beeper every PC has. One note at a time, square
 *     wave, used when there's no other sound card.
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
#define SB_ACK16      (SB_BASE + 0xF)       /* acknowledges 16-bit IRQs */
#define SB_IRQ        5
#define SB_DMA16      5                     /* 16-bit DMA channel */

#define RATE          44100
#define HALF          4096                  /* 16-bit words per IRQ: 2048 stereo frames (~46ms) */

/* DMA can only reach the first 16MB, and 16-bit DMA can't cross a 128KB
   line: keep the buffer in the kernel's own (low) memory, on a 128KB line. */
static short dma_buffer[HALF * 2] __attribute__((aligned(131072)));
static int next_half = 0;

static int sb16 = 0;                    /* real audio: a Sound Blaster 16 ... */
static int ac97 = 0;                    /* ... or an AC'97 */
#define AUDIO (sb16 || ac97)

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

/* Recorded system sounds. */
#define EFFECT_VOICES 4
#define SOUNDS_SECTOR 15616
#define SOUNDS_SECTORS 768

struct effect
{
    char name[24];
    const short *samples;
    int count;
};

static struct effect effects[32];
static int effect_count = 0;
static struct { const short *samples; int count, position; } playing[EFFECT_VOICES];


/* ---------- the synthesizer (Sound Blaster) ---------- */

static int wave(unsigned int phase)
{
    /* Triangle (-128..127), with a touch of square for some brightness. */
    int t = (int)(phase >> 23);                         /* 0..511 */
    int tri = t < 256 ? t - 128 : 383 - t;
    int sq = phase & 0x80000000u ? 40 : -40;

    return (tri * 3 + sq) / 4;
}

/* Music from an app: a ring of stereo frames at RATE. */
#define STREAM_FRAMES (RATE * 3)
static short *stream = 0;                   /* STREAM_FRAMES * 2 */
static volatile unsigned int stream_read = 0, stream_write = 0;   /* frames, ever-growing */
static int stream_owner = 0;
static unsigned int stream_pos = 0;         /* resampling: 16.16 position */
static short stream_last[2];

static void render(short *out, int frames)
{
    int volume = settings_get(SET_VOLUME);              /* 0..10 */

    for (int i = 0; i < frames; i++)
    {
        int mix = 0;

        for (int v = 0; v < SOUND_VOICES; v++)
        {
            struct voice *s = &voices[v];

            if (s->gate && s->hz)
            {
                if (s->level < 4096)
                    s->level += 32;                     /* ~3ms fade in */
            }
            else if (s->level > 0)
            {
                s->level -= 12;                         /* ~8ms fade out */
                if (s->level < 0)
                    s->level = 0;
            }

            if (s->level > 0)
            {
                s->phase += s->step;
                mix += wave(s->phase) * s->level / 4096;
            }
        }

        /* Notes: four voices at full level could reach 4x, so keep them down. */
        int sample = mix * volume * 256 / 22;

        /* Recorded sounds (22050 a second: each sample twice). */
        int recorded = 0;
        for (int e = 0; e < EFFECT_VOICES; e++)
            if (playing[e].samples)
            {
                recorded += playing[e].samples[playing[e].position >> 1];
                if ((++playing[e].position >> 1) >= playing[e].count)
                    playing[e].samples = 0;
            }
        sample += recorded * volume / 11;

        int left = sample, right = sample;

        if (stream && stream_read != stream_write)
        {
            const short *f = &stream[(stream_read % STREAM_FRAMES) * 2];
            left += f[0] * volume / 10;
            right += f[1] * volume / 10;
            stream_read++;
        }

        if (left > 32767) left = 32767;
        if (left < -32768) left = -32768;
        if (right > 32767) right = 32767;
        if (right < -32768) right = -32768;

        out[i * 2] = (short)left;
        out[i * 2 + 1] = (short)right;
    }
}

static int dsp_write(unsigned char value);

static void sb_irq(void)
{
    inb(SB_ACK16);                                      /* acknowledge */

    if (!sb_running)
        return;

    /* A second of silence: pause the card until the next sound. */
    if (quiet_ticks > TIMER_HZ)
    {
        dsp_write(0xD5);                                /* pause 16-bit DMA */
        dsp_write(0xD9);                                /* and leave auto mode */
        sb_running = 0;
        return;
    }

    render(dma_buffer + next_half * HALF, HALF / 2);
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
    unsigned int words = HALF * 2;

    if (sb_running)
        return;

    unsigned int flags = irq_off();

    quiet_ticks = 0;
    next_half = 0;
    render(dma_buffer, HALF);                           /* the first sound, both halves */

    /* DMA channel 5 (16-bit): auto-repeat, memory -> card. Addresses and
       lengths are in 16-bit words. */
    outb(0xD4, 0x04 | (SB_DMA16 - 4));                  /* mask */
    outb(0xD8, 0);                                      /* reset flip-flop */
    outb(0xD6, 0x58 | (SB_DMA16 - 4));                  /* single, auto-init, read */
    outb(0xC4, (address >> 1) & 0xFF);
    outb(0xC4, (address >> 9) & 0xFF);
    outb(0x8B, (address >> 16) & 0xFF);                 /* page */
    outb(0xC6, (words - 1) & 0xFF);
    outb(0xC6, ((words - 1) >> 8) & 0xFF);
    outb(0xD4, SB_DMA16 - 4);                           /* unmask */

    dsp_write(0xD1);                                    /* speaker on */
    dsp_write(0x41);                                    /* output rate */
    dsp_write((RATE >> 8) & 0xFF);
    dsp_write(RATE & 0xFF);
    dsp_write(0xB6);                                    /* 16-bit, auto-init, output */
    dsp_write(0x30);                                    /* stereo, signed */
    dsp_write((HALF - 1) & 0xFF);                       /* IRQ every half */
    dsp_write(((HALF - 1) >> 8) & 0xFF);

    sb_running = 1;
    irq_restore(flags);
}


/* ---------- Intel AC'97 ---------- */

#define AC_RESET        0x00                /* mixer (NAM) registers */
#define AC_MASTER       0x02
#define AC_PCM_OUT      0x18
#define AC_EXT_ID       0x28
#define AC_EXT_CTRL     0x2A
#define AC_FRONT_RATE   0x2C

#define PO_BDBAR        0x10                /* bus master (NABM): PCM out */
#define PO_CIV          0x14
#define PO_LVI          0x15
#define PO_SR           0x16
#define PO_CR           0x1B
#define GLOB_CNT        0x2C
#define GLOB_STA        0x30

#define BDL_ENTRIES     32

struct bdl_entry { unsigned int address; unsigned short samples, flags; };

static unsigned short ac_mixer, ac_bus;     /* I/O ports */
static int ac_irq;
static struct bdl_entry ac_bdl[BDL_ENTRIES] __attribute__((aligned(8)));

/* Entry i plays half (i & 1) of dma_buffer. Keep the "last valid" entry
   one behind the current one, so the card never runs out. */
static void ac_feed(void)
{
    unsigned char civ = inb(ac_bus + PO_CIV) & 31;
    outb(ac_bus + PO_LVI, (civ + BDL_ENTRIES - 1) & 31);
}

static void ac_irq_handler(void)
{
    unsigned short status = inw(ac_bus + PO_SR);

    if (!(status & 0x1C))
        return;                                         /* not ours (shared line) */
    outw(ac_bus + PO_SR, 0x1C);                         /* acknowledge */

    if (!sb_running)
        return;

    if (quiet_ticks > TIMER_HZ)
    {
        outb(ac_bus + PO_CR, 0);                        /* stop */
        sb_running = 0;
        return;
    }

    /* The card moved on to entry CIV: fill the half it just finished. */
    unsigned char civ = inb(ac_bus + PO_CIV) & 31;
    render(dma_buffer + ((civ + 1) & 1) * HALF, HALF / 2);
    ac_feed();
}

static int ac97_detect(void)
{
    static const unsigned short ids[][2] = {
        { 0x8086, 0x2415 }, { 0x8086, 0x2425 }, { 0x8086, 0x2445 }, { 0x8086, 0x2485 },
        { 0x8086, 0x24C5 }, { 0x8086, 0x24D5 }, { 0x8086, 0x266E }, { 0x8086, 0x27DE },
    };
    int bus, dev, fn, found = 0;

    for (unsigned int i = 0; i < sizeof(ids) / sizeof(ids[0]) && !found; i++)
        found = pci_find(ids[i][0], ids[i][1], &bus, &dev, &fn);
    if (!found)
        return 0;

    unsigned int bar0 = pci_read(bus, dev, fn, 0x10), bar1 = pci_read(bus, dev, fn, 0x14);
    if (!(bar0 & 1) || !(bar1 & 1))
        return 0;                                       /* needs I/O ports */

    ac_mixer = (unsigned short)(bar0 & 0xFFFC);
    ac_bus = (unsigned short)(bar1 & 0xFFFC);
    ac_irq = pci_read(bus, dev, fn, 0x3C) & 0xFF;

    /* I/O and bus mastering on. */
    pci_write(bus, dev, fn, 0x04, pci_read(bus, dev, fn, 0x04) | 0x5);

    /* Wake the codec (cold reset off), wait for it to be ready. */
    outl(ac_bus + GLOB_CNT, 0x2);
    for (int i = 0; i < 100000 && !(inl(ac_bus + GLOB_STA) & 0x100); i++)
        io_wait();

    outw(ac_mixer + AC_RESET, 0);
    outw(ac_mixer + AC_MASTER, 0x0000);                 /* loudest, not muted */
    outw(ac_mixer + AC_PCM_OUT, 0x0808);

    /* 44100 samples a second (variable rate), if the codec can. */
    if (inw(ac_mixer + AC_EXT_ID) & 1)
    {
        outw(ac_mixer + AC_EXT_CTRL, inw(ac_mixer + AC_EXT_CTRL) | 1);
        outw(ac_mixer + AC_FRONT_RATE, RATE);
    }

    for (int i = 0; i < BDL_ENTRIES; i++)
    {
        ac_bdl[i].address = (unsigned int)(dma_buffer + (i & 1) * HALF);
        ac_bdl[i].samples = HALF;                       /* 16-bit samples */
        ac_bdl[i].flags = 0x8000;                       /* interrupt when done */
    }

    outb(ac_bus + PO_CR, 0x02);                         /* reset the PCM out engine */
    for (int i = 0; i < 1000 && (inb(ac_bus + PO_CR) & 0x02); i++)
        io_wait();
    outl(ac_bus + PO_BDBAR, (unsigned int)ac_bdl);

    if (ac_irq > 0 && ac_irq < 16)
    {
        irq_install_handler(ac_irq, ac_irq_handler);
        irq_unmask(ac_irq);
    }
    return 1;
}

static void ac97_start(void)
{
    if (sb_running)
        return;

    unsigned int flags = irq_off();

    quiet_ticks = 0;
    render(dma_buffer, HALF);                           /* both halves */

    outb(ac_bus + PO_CR, 0x02);                         /* back to entry 0 */
    for (int i = 0; i < 1000 && (inb(ac_bus + PO_CR) & 0x02); i++)
        io_wait();
    outl(ac_bus + PO_BDBAR, (unsigned int)ac_bdl);
    outb(ac_bus + PO_LVI, BDL_ENTRIES - 1);
    outw(ac_bus + PO_SR, 0x1C);
    outb(ac_bus + PO_CR, 0x11);                         /* run, interrupt on each entry */

    sb_running = 1;
    irq_restore(flags);
}

/* Start whichever card there is. */
static void audio_start(void)
{
    if (sb16)
        sb_start();
    else if (ac97)
        ac97_start();
}

/* Load the recorded system sounds from the disk. */
static void load_effects(void)
{
    unsigned char *buf = kmalloc(SOUNDS_SECTORS * 512);

    if (!buf)
        return;
    if (!ata_read(SOUNDS_SECTOR, SOUNDS_SECTORS, buf) || buf[0] != 'M' || buf[1] != 'X' ||
        buf[2] != 'S' || buf[3] != 'N')
    {
        kfree(buf);
        return;
    }

    unsigned int count = *(unsigned int *)(buf + 4);
    for (unsigned int i = 0; i < count && effect_count < 32; i++)
    {
        const unsigned char *e = buf + 8 + i * 32;
        unsigned int offset = *(const unsigned int *)(e + 24), samples = *(const unsigned int *)(e + 28);

        if (offset + samples * 2 > SOUNDS_SECTORS * 512)
            continue;
        struct effect *f = &effects[effect_count++];
        for (int k = 0; k < 23; k++)
            f->name[k] = (char)e[k];
        f->name[23] = 0;
        f->samples = (const short *)(buf + offset);
        f->count = (int)samples;
    }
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
    if (!AUDIO)
        ac97 = ac97_detect();
    if (ac97)
        load_effects();

    if (sb16)
    {
        load_effects();

        /* IRQ 5 (QEMU's default too). The card stays quiet until a sound plays. */
        outb(SB_MIXER_ADDR, 0x80);
        outb(SB_MIXER_DATA, 0x02);
        outb(SB_MIXER_ADDR, 0x81);                      /* DMA 1 (8-bit) and 5 (16-bit) */
        outb(SB_MIXER_DATA, 0x22);
        irq_install_handler(SB_IRQ, sb_irq);
        irq_unmask(SB_IRQ);
    }
}

const char *sound_device(void)
{
    return sb16 ? "Sound Blaster 16 (16-bit)" : ac97 ? "Intel AC'97" : "PC speaker";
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

    if (!count && !AUDIO)
        speaker(0);

    if (count && AUDIO)
        audio_start();

    return 1;
}

void sound_stop_owner(int owner)
{
    if (stream_owner == owner)
        sound_stream_stop(owner);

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
            s->step = n.hz * 97392u;        /* 2^32 / 44100 per Hz */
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
    for (int e = 0; e < EFFECT_VOICES; e++)
        if (playing[e].samples)
            busy = 1;
    if (stream_read != stream_write)
        busy = 1;
    quiet_ticks = busy ? 0 : quiet_ticks + 1;

    /* The PC speaker can only play one note: the highest (the melody). */
    if (!AUDIO)
        speaker(settings_get(SET_VOLUME) ? loudest : 0);
}

/* Play a recorded system sound by name ("app_open"). 1 = it's playing. */
int sound_effect(const char *name)
{
    if (!AUDIO || !settings_get(SET_SOUNDS))
        return 0;

    for (int i = 0; i < effect_count; i++)
    {
        const char *a = effects[i].name, *b = name;
        while (*a && *a == *b) { a++; b++; }
        if (*a || *b)
            continue;

        /* A free player (or take over the oldest). */
        unsigned int flags = irq_off();
        int slot = 0;
        for (int k = 0; k < EFFECT_VOICES; k++)
            if (!playing[k].samples)
            {
                slot = k;
                break;
            }
        playing[slot].samples = effects[i].samples;
        playing[slot].count = effects[i].count;
        playing[slot].position = 0;
        quiet_ticks = 0;
        irq_restore(flags);

        audio_start();
        return 1;
    }
    return 0;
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


/* ---------- music from apps ---------- */

/*
 * Queue 16-bit samples (mono or stereo, any rate up to 96000, at most
 * 32768 frames a call): they're
 * turned into 44100 stereo here. 1 = taken, 0 = not enough room yet
 * (try again a little later), -1 = can't play.
 */
int sound_stream(const short *in, int count, int rate, int channels, int owner)
{
    if (!AUDIO || count < 0 || count > 32768 || rate < 4000 || rate > 96000 ||
        (channels != 1 && channels != 2))
        return -1;

    if (!stream && !(stream = kmalloc(STREAM_FRAMES * 4)))
        return -1;

    if (stream_owner != owner)
    {
        /* Someone else's music stops. */
        unsigned int flags = irq_off();
        stream_read = stream_write = 0;
        irq_restore(flags);
        stream_owner = owner;
        stream_pos = 0;
        stream_last[0] = stream_last[1] = 0;
    }

    unsigned int step = (((unsigned int)rate << 15) / RATE) << 1;     /* input frames per output, 16.16 */
    unsigned int out_frames = (unsigned int)count / (unsigned int)rate * RATE
                            + (unsigned int)count % (unsigned int)rate * RATE / (unsigned int)rate + 4;

    if (stream_write - stream_read + out_frames > STREAM_FRAMES - 16)
        return 0;

    unsigned int pos = stream_pos;          /* 16.16, in input frames; -1 = stream_last */
    unsigned int w = stream_write;

    for (;;)
    {
        int index = (int)(pos >> 16);

        if (index >= count)
            break;

        int frac = (int)(pos & 0xFFFF) >> 1;     /* 0..32767 */
        int l0, r0, l1, r1;

        if (channels == 2)
        {
            l1 = in[index * 2]; r1 = in[index * 2 + 1];
            l0 = index ? in[index * 2 - 2] : stream_last[0];
            r0 = index ? in[index * 2 - 1] : stream_last[1];
        }
        else
        {
            l1 = r1 = in[index];
            l0 = r0 = index ? in[index - 1] : stream_last[0];
        }

        /* Linear: between the frame before and this one. */
        short *f = &stream[(w % STREAM_FRAMES) * 2];
        f[0] = (short)(l0 + (((l1 - l0) * frac) >> 15));
        f[1] = (short)(r0 + (((r1 - r0) * frac) >> 15));
        w++;
        pos += step;
    }

    stream_pos = pos - ((unsigned int)count << 16);
    if (count)
    {
        stream_last[0] = channels == 2 ? in[count * 2 - 2] : in[count - 1];
        stream_last[1] = channels == 2 ? in[count * 2 - 1] : in[count - 1];
    }

    stream_write = w;                       /* now the interrupt can play them */
    quiet_ticks = 0;
    audio_start();
    return 1;
}

int sound_stream_left(int owner)
{
    if (owner != stream_owner)
        return 0;
    return (int)(stream_write - stream_read);
}

void sound_stream_stop(int owner)
{
    if (owner != stream_owner)
        return;
    unsigned int flags = irq_off();
    stream_read = stream_write;
    irq_restore(flags);
}
