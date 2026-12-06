/*
 * MatrixOS Music
 *
 * Plays your MP3 and WAV files (from Music, Downloads and Documents),
 * plus tunes written as notes: a melody and a bass line, played by the
 * sound driver's synthesizer (Sound Blaster 16, or just the melody on
 * the PC speaker).
 *
 * The tunes are classics that are free for everyone to use (their
 * composers lived long ago), plus the MatrixOS theme. MP3s are decoded
 * by minimp3 (apps/lib/mp3.c).
 *
 * Note format: "E5:2" = the E in octave 5 for 2 units, "R:2" = rest,
 * "T:12" = from here on, one unit lasts 12 ticks (100 ticks a second).
 */
#include "matrix.h"
#include "lib/mp3.h"

APP_WITH_MEMORY("Music", APP_ICON_MUSIC, 16);

#define WIDTH   820
#define HEIGHT  500
#define LEFT_W  320
#define ROW_H   52

struct track
{
    const char *title;
    const char *artist;
    u32 color_top, color_bottom;
    const char *melody;
    const char *bass;
};

static const struct track tracks[] = {
    {
        "MatrixOS Theme", "MatrixOS Co.", 0x2F7BFF, 0x0B1E5C,
        "T:9 C5:2 E5:2 G5:2 C6:4 B5:2 G5:2 E5:2 F5:4 A5:2 G5:2 E5:4 D5:4 "
        "C5:2 E5:2 G5:2 C6:4 D6:2 E6:4 D6:2 C6:2 B5:2 G5:2 C6:8 "
        "A5:2 G5:2 E5:2 G5:4 F5:2 E5:2 D5:2 E5:4 C5:2 D5:2 E5:4 G5:4 "
        "A5:2 G5:2 E5:2 C6:4 B5:2 G5:2 B5:2 C6:16",
        "T:9 C3:8 E3:8 F3:8 G3:8 A3:8 E3:8 G3:8 C3:8 "
        "A2:8 E3:8 F3:8 C3:8 F3:8 G3:8 C3:16",
    },
    {
        "Ode to Joy", "Ludwig van Beethoven", 0xFFB020, 0xA33A00,
        "T:12 E5:4 E5:4 F5:4 G5:4 G5:4 F5:4 E5:4 D5:4 C5:4 C5:4 D5:4 E5:4 E5:6 D5:2 D5:8 "
        "E5:4 E5:4 F5:4 G5:4 G5:4 F5:4 E5:4 D5:4 C5:4 C5:4 D5:4 E5:4 D5:6 C5:2 C5:8 "
        "D5:4 D5:4 E5:4 C5:4 D5:4 E5:2 F5:2 E5:4 C5:4 D5:4 E5:2 F5:2 E5:4 D5:4 C5:4 D5:4 G4:8 "
        "E5:4 E5:4 F5:4 G5:4 G5:4 F5:4 E5:4 D5:4 C5:4 C5:4 D5:4 E5:4 D5:6 C5:2 C5:8",
        "T:12 C3:16 G2:16 C3:16 G2:16 C3:16 G2:16 C3:16 G2:8 C3:8 "
        "G2:16 G2:8 C3:8 G2:16 C3:8 G2:8 C3:16 G2:16 C3:16 G2:8 C3:8",
    },
    {
        "Fur Elise", "Ludwig van Beethoven", 0xE0507A, 0x5A0E3A,
        "T:13 E5:1 D#5:1 E5:1 D#5:1 E5:1 B4:1 D5:1 C5:1 A4:2 R:1 C4:1 E4:1 A4:1 "
        "B4:2 R:1 E4:1 G#4:1 B4:1 C5:2 R:1 E4:1 E5:1 D#5:1 "
        "E5:1 D#5:1 E5:1 B4:1 D5:1 C5:1 A4:2 R:1 C4:1 E4:1 A4:1 B4:2 R:1 E4:1 C5:1 B4:1 A4:4 R:2 "
        "E5:1 D#5:1 E5:1 D#5:1 E5:1 B4:1 D5:1 C5:1 A4:2 R:1 C4:1 E4:1 A4:1 "
        "B4:2 R:1 E4:1 G#4:1 B4:1 C5:2 R:1 E4:1 E5:1 D#5:1 "
        "E5:1 D#5:1 E5:1 B4:1 D5:1 C5:1 A4:2 R:1 C4:1 E4:1 A4:1 B4:2 R:1 E4:1 C5:1 B4:1 A4:6",
        "T:13 R:8 A2:1 E3:1 A3:1 R:3 E2:1 E3:1 G#3:1 R:3 A2:1 E3:1 A3:1 R:3 "
        "R:6 A2:1 E3:1 A3:1 R:3 E2:1 E3:1 G#3:1 R:3 A2:1 E3:1 A3:2 R:2 "
        "R:8 A2:1 E3:1 A3:1 R:3 E2:1 E3:1 G#3:1 R:3 A2:1 E3:1 A3:1 R:3 "
        "R:6 A2:1 E3:1 A3:1 R:3 E2:1 E3:1 G#3:1 R:3 A2:1 E3:1 A3:4",
    },
    {
        "Greensleeves", "Traditional", 0x2FB463, 0x0B4A3A,
        "T:20 A4:2 C5:4 D5:2 E5:3 F5:1 E5:2 D5:4 B4:2 G4:3 A4:1 B4:2 C5:4 A4:2 "
        "A4:3 G#4:1 A4:2 B4:4 G#4:2 E4:4 A4:2 C5:4 D5:2 E5:3 F5:1 E5:2 D5:4 B4:2 "
        "G4:3 A4:1 B4:2 C5:3 B4:1 A4:2 G#4:3 F#4:1 G#4:2 A4:6 "
        "G5:6 G5:3 F#5:1 E5:2 D5:4 B4:2 G4:3 A4:1 B4:2 C5:4 A4:2 A4:3 G#4:1 A4:2 "
        "B4:4 G#4:2 E4:4 R:2 G5:6 G5:3 F#5:1 E5:2 D5:4 B4:2 G4:3 A4:1 B4:2 "
        "C5:3 B4:1 A4:2 G#4:3 F#4:1 G#4:2 A4:6",
        "T:20 R:2 A2:6 C3:6 G2:6 E2:6 A2:6 E2:6 E2:6 A2:6 A2:6 C3:6 G2:6 E2:6 A2:6 E2:6 A2:6 "
        "C3:6 C3:6 G2:6 E2:6 A2:6 E2:6 E2:6 A2:6 C3:6 C3:6 G2:6 E2:6 A2:6 E2:6 A2:6",
    },
    {
        "Mountain King", "Edvard Grieg", 0x9B5CFF, 0x2A0E6A,
        "T:16 B3:1 C#4:1 D4:1 E4:1 F#4:1 D4:1 F#4:2 F4:1 C#4:1 F4:2 E4:1 C4:1 E4:2 "
        "B3:1 C#4:1 D4:1 E4:1 F#4:1 D4:1 F#4:1 B4:1 A4:1 F#4:1 D4:1 F#4:1 A4:4 "
        "T:12 B3:1 C#4:1 D4:1 E4:1 F#4:1 D4:1 F#4:2 F4:1 C#4:1 F4:2 E4:1 C4:1 E4:2 "
        "B3:1 C#4:1 D4:1 E4:1 F#4:1 D4:1 F#4:1 B4:1 A4:1 F#4:1 D4:1 F#4:1 A4:4 "
        "T:9 B4:1 C#5:1 D5:1 E5:1 F#5:1 D5:1 F#5:2 F5:1 C#5:1 F5:2 E5:1 C5:1 E5:2 "
        "B4:1 C#5:1 D5:1 E5:1 F#5:1 D5:1 F#5:1 B5:1 A5:1 F#5:1 D5:1 F#5:1 A5:4 "
        "T:7 B4:1 C#5:1 D5:1 E5:1 F#5:1 D5:1 F#5:2 F5:1 C#5:1 F5:2 E5:1 C5:1 E5:2 "
        "B4:1 C#5:1 D5:1 E5:1 F#5:1 D5:1 F#5:1 B5:1 A5:1 F#5:1 D5:1 F#5:1 B5:6",
        "T:16 B2:2 F#2:2 B2:2 F#2:2 B2:2 F#2:2 B2:2 F#2:2 B2:2 F#2:2 D3:2 F#2:2 "
        "T:12 B2:2 F#2:2 B2:2 F#2:2 B2:2 F#2:2 B2:2 F#2:2 B2:2 F#2:2 D3:2 F#2:2 "
        "T:9 B2:2 F#2:2 B2:2 F#2:2 B2:2 F#2:2 B2:2 F#2:2 B2:2 F#2:2 D3:2 F#2:2 "
        "T:7 B2:2 F#2:2 B2:2 F#2:2 B2:2 F#2:2 B2:2 F#2:2 B2:2 F#2:2 B2:6",
    },
    {
        "Canon in D", "Johann Pachelbel", 0x36C5F0, 0x0A3D66,
        "T:28 F#5:2 E5:2 D5:2 C#5:2 B4:2 A4:2 B4:2 C#5:2 "
        "D5:2 C#5:2 B4:2 A4:2 G4:2 F#4:2 G4:2 E4:2 "
        "D4:1 F#4:1 A4:1 G4:1 F#4:1 D4:1 F#4:1 E4:1 D4:1 B3:1 D4:1 A4:1 G4:1 B4:1 A4:1 G4:1 "
        "F#4:1 D4:1 E4:1 C#5:1 D5:1 F#5:1 A5:1 A4:1 B4:1 G4:1 A4:1 F#4:1 D4:1 D5:2 R:1",
        "T:28 D3:2 A2:2 B2:2 F#2:2 G2:2 D2:2 G2:2 A2:2 "
        "D3:2 A2:2 B2:2 F#2:2 G2:2 D2:2 G2:2 A2:2 "
        "D3:2 A2:2 B2:2 F#2:2 G2:2 D2:2 G2:2 A2:2 "
        "D3:2 A2:2 B2:2 F#2:2 G2:2 D2:2 G2:2 A2:2 D2:2",
    },
    {
        "Twinkle, Twinkle", "Traditional", 0xFFD84A, 0x8A5A00,
        "T:13 C5:4 C5:4 G5:4 G5:4 A5:4 A5:4 G5:8 F5:4 F5:4 E5:4 E5:4 D5:4 D5:4 C5:8 "
        "G5:4 G5:4 F5:4 F5:4 E5:4 E5:4 D5:8 G5:4 G5:4 F5:4 F5:4 E5:4 E5:4 D5:8 "
        "C5:4 C5:4 G5:4 G5:4 A5:4 A5:4 G5:8 F5:4 F5:4 E5:4 E5:4 D5:4 D5:4 C5:8",
        "T:13 C3:16 F3:8 C3:8 F3:8 C3:8 G2:8 C3:8 C3:8 G2:8 C3:8 G2:8 "
        "C3:8 G2:8 C3:8 G2:8 C3:16 F3:8 C3:8 F3:8 C3:8 G2:8 C3:8",
    },
};

#define TRACKS ((int)(sizeof(tracks) / sizeof(tracks[0])))

#define MAX_ENTRIES 80
#define FILE_MAX    (4352 * 1024)       /* the biggest file MatrixOS can keep (~4.2MB) */
#define LIST_Y      74

enum { KIND_TUNE, KIND_WAV, KIND_MP3 };

struct entry
{
    int kind;
    int tune;                   /* KIND_TUNE: index into tracks[] */
    char path[160];             /* files */
    char title[48];
    char artist[48];
    u32 length;                 /* ticks (100 a second), 0 = not known yet */
    u32 color_top, color_bottom;
};

static struct entry list[MAX_ENTRIES];
static int count = 0;
static int scroll = 0;          /* first row shown */

static struct app_theme theme;
static int mouse_x = -1, mouse_y = -1;

static int current = 0;
static int playing = 0;
static u32 started = 0;         /* tunes: tick the track (virtually) started */
static u32 paused_at = 0;       /* position while paused (ticks) */
static char message[80] = "";   /* e.g. a file that couldn't be played */

static struct app_note melody[MAX_NOTES], bass[MAX_NOTES];

/* ---------- files being played ---------- */

static unsigned char *file = 0;     /* the whole file */
static int file_len = 0;
static char file_loaded[160] = "";
static int data_start, data_end;    /* the sound in it (after headers / tags) */
static int at;                      /* next byte to decode */
static int rate = 44100, channels = 2, bits = 16;
static u32 base_ticks;              /* position where the feeding started */
static u32 fed_frames;              /* frames handed to the sound card since then */
static int feeding_done;            /* reached the end of the file */
static short *pcm = 0;              /* decoded frame */
static int pending = 0;             /* decoded frames not yet taken by the card */


/* ---------- notes ---------- */

/* Octave 4, in hundredths of a hertz. */
static const u32 octave4[12] = {
    26163, 27718, 29366, 31113, 32963, 34923, 36999, 39200, 41530, 44000, 46616, 49388
};

/* Turn "E5:2 R:1 T:12 ..." into notes. Returns how many. */
static int parse(const char *s, struct app_note *out, int max, u32 *total)
{
    int n = 0, unit = 12;

    *total = 0;

    while (*s)
    {
        while (*s == ' ')
            s++;
        if (!*s)
            break;

        char letter = *s++;
        int semitone = -1, octave = 4, sharp = 0, value = 0;

        if (letter != 'R' && letter != 'T')
        {
            static const int base[7] = { 9, 11, 0, 2, 4, 5, 7 };   /* A..G */
            semitone = base[(letter - 'A') % 7];

            if (*s == '#')
            {
                sharp = 1;
                s++;
            }
            if (*s >= '0' && *s <= '9')
                octave = *s++ - '0';
        }

        if (*s == ':')
            s++;
        while (*s >= '0' && *s <= '9')
            value = value * 10 + (*s++ - '0');

        if (letter == 'T')
        {
            unit = value ? value : 12;
            continue;
        }

        if (n >= max)
            break;

        u32 hz = 0;

        if (semitone >= 0)
        {
            int i = semitone + sharp;
            int oct = octave;

            if (i >= 12)
            {
                i -= 12;
                oct++;
            }

            hz = octave4[i];
            while (oct > 4) { hz *= 2; oct--; }
            while (oct < 4) { hz /= 2; oct++; }
            hz = (hz + 50) / 100;
        }

        out[n].hz = (unsigned short)hz;
        out[n].ticks = (unsigned short)(value * unit);
        *total += out[n].ticks;
        n++;
    }

    return n;
}

/* Start a voice part-way through: skip `offset` ticks of its notes. */
static int skip(struct app_note *notes, int count, u32 offset)
{
    int i = 0;

    while (i < count && offset >= notes[i].ticks)
    {
        offset -= notes[i].ticks;
        i++;
    }

    if (i < count)
        notes[i].ticks = (unsigned short)(notes[i].ticks - offset);

    return i;
}

/* Solid triangles from thin columns (pointing right, or left if dir < 0). */
static void triangle(int x, int cy, int w, int h, int dir, u32 color)
{
    for (int c = 0; c < w; c++)
    {
        int half = h * (w - c) / (2 * w);
        int col = dir > 0 ? x + c : x + w - 1 - c;
        fill(col, cy - half, 1, half * 2 + 1, color, 255);
    }
}


/* ---------- small helpers ---------- */

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int ends_with(const char *name, const char *ext)
{
    int n = str_len(name), k = str_len(ext);
    if (n <= k)
        return 0;
    for (int i = 0; i < k; i++)
        if (lower(name[n - k + i]) != ext[i])
            return 0;
    return 1;
}

static u32 rd16(const unsigned char *p) { return (u32)p[0] | (u32)p[1] << 8; }
static u32 rd32(const unsigned char *p) { return rd16(p) | rd16(p + 2) << 16; }

/* frames at rate -> ticks, without overflowing */
static u32 frames_to_ticks(u32 frames, u32 hz)
{
    if (!hz)
        return 0;
    return frames / hz * 100 + frames % hz * 100 / hz;
}

static void format_time(char *out, u32 t)
{
    char part[4];
    u32 s = t / 100;

    str_number(out, (int)(s / 60));
    str_append(out, ":", 8);
    str_two(part, (int)(s % 60));
    str_append(out, part, 8);
}

/* Colours for a file's cover, picked from its name. */
static void colors_for(struct entry *e)
{
    static const u32 tops[6] = { 0x2F7BFF, 0xE0507A, 0x2FB463, 0x9B5CFF, 0xFFB020, 0x36C5F0 };
    static const u32 bottoms[6] = { 0x0B1E5C, 0x5A0E3A, 0x0B4A3A, 0x2A0E6A, 0xA33A00, 0x0A3D66 };
    u32 h = 7;
    for (const char *c = e->path; *c; c++)
        h = h * 31 + (unsigned char)*c;
    e->color_top = tops[h % 6];
    e->color_bottom = bottoms[h % 6];
}


/* ---------- the library ---------- */

static void add_file(const char *folder, const char *name)
{
    if (count >= MAX_ENTRIES || (!ends_with(name, ".mp3") && !ends_with(name, ".wav")))
        return;

    struct entry *e = &list[count];
    str_copy(e->path, folder, sizeof(e->path));
    str_append(e->path, "/", sizeof(e->path));
    str_append(e->path, name, sizeof(e->path));

    for (int i = 0; i < count; i++)
        if (str_eq(list[i].path, e->path))
            return;

    e->kind = ends_with(name, ".mp3") ? KIND_MP3 : KIND_WAV;
    str_copy(e->title, name, sizeof(e->title));
    int n = str_len(e->title);
    if (n > 4 && n < (int)sizeof(e->title) - 1)
        e->title[n - 4] = 0;                        /* without ".mp3" */
    str_copy(e->artist, e->kind == KIND_MP3 ? "MP3" : "WAV", sizeof(e->artist));
    e->length = 0;
    colors_for(e);
    count++;
}

static void scan(const char *folder, int depth)
{
    char name[64];

    for (int i = 0; ; i++)
    {
        int kind = file_list(folder, i, name);
        if (!kind)
            break;

        if (kind == 1)
            add_file(folder, name);
        else if (kind == 2 && depth < 2)
        {
            char sub[160];
            str_copy(sub, folder, sizeof(sub));
            str_append(sub, "/", sizeof(sub));
            str_append(sub, name, sizeof(sub));
            scan(sub, depth + 1);
        }
    }
}

static void build_list(void)
{
    count = 0;
    folder_create("/Music");
    scan("/Music", 0);
    scan("/Downloads", 1);
    scan("/Documents", 1);

    for (int i = 0; i < TRACKS && count < MAX_ENTRIES; i++)
    {
        struct entry *e = &list[count++];
        u32 a, b;

        e->kind = KIND_TUNE;
        e->tune = i;
        e->path[0] = 0;
        str_copy(e->title, tracks[i].title, sizeof(e->title));
        str_copy(e->artist, tracks[i].artist, sizeof(e->artist));
        parse(tracks[i].melody, melody, MAX_NOTES, &a);
        parse(tracks[i].bass, bass, MAX_NOTES, &b);
        e->length = a > b ? a : b;
        e->color_top = tracks[i].color_top;
        e->color_bottom = tracks[i].color_bottom;
    }
}


/* ---------- reading a file ---------- */

/* ID3v2 text (title / artist): plain or UTF-8 or UTF-16, kept as plain letters. */
static void id3_text(const unsigned char *p, int size, char *out, int max)
{
    int enc = p[0], n = 0;
    p++;
    size--;

    if (enc == 1 || enc == 2)
    {
        int little = 1;
        if (size >= 2 && p[0] == 0xFE && p[1] == 0xFF) { little = 0; p += 2; size -= 2; }
        else if (size >= 2 && p[0] == 0xFF && p[1] == 0xFE) { p += 2; size -= 2; }
        if (enc == 2)
            little = 0;
        for (int i = 0; i + 1 < size && n < max - 1; i += 2)
        {
            int c = little ? p[i] | p[i + 1] << 8 : p[i] << 8 | p[i + 1];
            if (!c)
                break;
            out[n++] = c < 128 ? (char)c : '?';
        }
    }
    else
    {
        for (int i = 0; i < size && n < max - 1; i++)
        {
            int c = p[i];
            if (!c)
                break;
            if (c >= 0x80)
            {
                if (enc == 3 && (c & 0xC0) == 0x80)
                    continue;                       /* rest of a UTF-8 letter */
                c = '?';
            }
            out[n++] = (char)c;
        }
    }
    out[n] = 0;
}

/* Skip an ID3v2 tag at the start, and pick up the title and artist. */
static int read_id3(struct entry *e)
{
    if (file_len < 10 || file[0] != 'I' || file[1] != 'D' || file[2] != '3')
        return 0;

    int version = file[3];
    int size = (file[6] & 127) << 21 | (file[7] & 127) << 14 | (file[8] & 127) << 7 | (file[9] & 127);
    int end = 10 + size;
    if (end > file_len)
        end = file_len;

    int p = 10;
    if (file[5] & 0x40 && p + 4 <= end)             /* extended header: skip it */
        p += version == 4 ? ((file[p] & 127) << 21 | (file[p + 1] & 127) << 14 |
                             (file[p + 2] & 127) << 7 | (file[p + 3] & 127))
                          : (file[p] << 24 | file[p + 1] << 16 | file[p + 2] << 8 | file[p + 3]) + 4;

    while (version >= 3 && p + 10 <= end && file[p])
    {
        int fsize = version == 4
            ? (file[p + 4] & 127) << 21 | (file[p + 5] & 127) << 14 | (file[p + 6] & 127) << 7 | (file[p + 7] & 127)
            : file[p + 4] << 24 | file[p + 5] << 16 | file[p + 6] << 8 | file[p + 7];

        if (fsize <= 0 || p + 10 + fsize > end)
            break;

        const unsigned char *id = file + p;
        if (id[0] == 'T' && id[1] == 'I' && id[2] == 'T' && id[3] == '2')
        {
            char t[48];
            id3_text(file + p + 10, fsize, t, sizeof(t));
            if (t[0])
                str_copy(e->title, t, sizeof(e->title));
        }
        else if (id[0] == 'T' && id[1] == 'P' && id[2] == 'E' && id[3] == '1')
        {
            char t[48];
            id3_text(file + p + 10, fsize, t, sizeof(t));
            if (t[0])
                str_copy(e->artist, t, sizeof(e->artist));
        }
        p += 10 + fsize;
    }

    return end;
}

/* Load a file and find its sound. 1 = ok (message says why not). */
static int load(struct entry *e)
{
    if (str_eq(file_loaded, e->path))
        return 1;

    file_loaded[0] = 0;

    if (!file && !(file = mem_alloc(FILE_MAX)))
    {
        str_copy(message, "Not enough memory to play files.", sizeof(message));
        return 0;
    }

    file_len = file_read(e->path, file, FILE_MAX);
    if (file_len <= 0)
    {
        str_copy(message, "Couldn't read that file.", sizeof(message));
        return 0;
    }

    if (e->kind == KIND_WAV)
    {
        if (file_len < 44 || rd32(file) != 0x46464952 || rd32(file + 8) != 0x45564157)   /* RIFF / WAVE */
        {
            str_copy(message, "That isn't a WAV file.", sizeof(message));
            return 0;
        }

        int p = 12, fmt = 0;
        data_start = data_end = 0;

        while (p + 8 <= file_len)
        {
            u32 id = rd32(file + p), size = rd32(file + p + 4);

            if (id == 0x20746D66 && size >= 16)             /* "fmt " */
            {
                fmt = (int)rd16(file + p + 8);
                channels = (int)rd16(file + p + 10);
                rate = (int)rd32(file + p + 12);
                bits = (int)rd16(file + p + 22);
            }
            else if (id == 0x61746164)                      /* "data" */
            {
                data_start = p + 8;
                data_end = size > (u32)(file_len - data_start) ? file_len : data_start + (int)size;
                break;
            }
            p += 8 + (int)((size + 1) & ~1u);
        }

        if ((fmt != 1 && fmt != 0xFFFE) || !data_start || (bits != 8 && bits != 16) ||
            (channels != 1 && channels != 2) || rate < 4000 || rate > 96000)
        {
            str_copy(message, "This WAV can't be played (only 8 or 16-bit PCM).", sizeof(message));
            return 0;
        }

        u32 frames = (u32)(data_end - data_start) / (u32)(channels * bits / 8);
        e->length = frames_to_ticks(frames, (u32)rate);
    }
    else
    {
        data_start = read_id3(e);
        data_end = file_len;

        /* How long: count the frames (quick, without decoding). */
        u32 samples = 0;
        int p = data_start, hz = 0, first = -1;

        mp3_reset();
        while (p < data_end)
        {
            int fb, r, ch;
            int n = mp3_frame(file + p, data_end - p, 0, &fb, &r, &ch);
            if (!fb)
                break;
            if (n)
            {
                samples += (u32)n;
                hz = r;
                if (first < 0)
                    first = p;
            }
            p += fb;
        }
        mp3_reset();

        if (!hz)
        {
            str_copy(message, "No sound found in that MP3.", sizeof(message));
            return 0;
        }
        if (first > data_start)
            data_start = first;
        rate = hz;
        e->length = frames_to_ticks(samples, (u32)hz);
    }

    str_copy(file_loaded, e->path, sizeof(file_loaded));
    return 1;
}


/* ---------- playing ---------- */

/* Hand the sound card about a second more (called often while playing). */
static void feed(void)
{
    struct entry *e = &list[current];
    int guard = 0;

    while (!feeding_done && audio_left() < 44100 && guard++ < 200)
    {
        if (pending)
        {
            int r = audio_play(pcm, pending, rate, channels);
            if (r == 0)
                return;                             /* the card is full: later */
            if (r < 0)
            {
                str_copy(message, "No sound card for music (start QEMU with -device sb16).", sizeof(message));
                feeding_done = 1;
                return;
            }
            fed_frames += (u32)pending;
            pending = 0;
            continue;
        }

        if (e->kind == KIND_WAV)
        {
            int frame_bytes = channels * bits / 8;
            int frames = (data_end - at) / frame_bytes;
            if (frames <= 0)
            {
                feeding_done = 1;
                break;
            }
            if (frames > 4096)
                frames = 4096;

            if (bits == 16)
                for (int i = 0; i < frames * channels; i++)
                    pcm[i] = (short)rd16(file + at + i * 2);
            else
                for (int i = 0; i < frames * channels; i++)
                    pcm[i] = (short)(((int)file[at + i] - 128) << 8);

            at += frames * frame_bytes;
            pending = frames;
        }
        else
        {
            int fb, r, ch;
            int n = mp3_frame(file + at, data_end - at, pcm, &fb, &r, &ch);
            if (!fb)
            {
                feeding_done = 1;
                break;
            }
            at += fb;
            if (n)
            {
                rate = r;
                channels = ch;
                pending = n;
            }
        }
    }
}

static u32 position(void)
{
    struct entry *e = &list[current];

    if (!playing)
        return paused_at;

    u32 p;

    if (e->kind == KIND_TUNE)
        p = ticks() - started;
    else
    {
        u32 queued = frames_to_ticks((u32)audio_left(), 44100);
        u32 fed = frames_to_ticks(fed_frames, (u32)rate);
        p = base_ticks + (fed > queued ? fed - queued : 0);
    }

    return e->length && p > e->length ? e->length : p;
}

static void stop_sound(void)
{
    sound_stop(0);
    sound_stop(1);
    audio_stop();
}

static void play_from(u32 offset)
{
    struct entry *e = &list[current];

    stop_sound();
    message[0] = 0;

    if (e->kind == KIND_TUNE)
    {
        u32 t;
        int nm = parse(tracks[e->tune].melody, melody, MAX_NOTES, &t);
        int nb = parse(tracks[e->tune].bass, bass, MAX_NOTES, &t);
        int sm = skip(melody, nm, offset);
        int sb = skip(bass, nb, offset);

        sound_play(0, melody + sm, nm - sm);
        sound_play(1, bass + sb, nb - sb);

        started = ticks() - offset;
        playing = 1;
        set_timer(10);
        return;
    }

    if (!load(e))
    {
        playing = 0;
        set_timer(0);
        return;
    }

    /* Where to start in the file. */
    if (e->kind == KIND_WAV)
    {
        int frame_bytes = channels * bits / 8;
        int overflow;
        u32 frame = (u32)mul_div_u64(offset, (u64)rate, 100, &overflow);
        at = data_start + (int)frame * frame_bytes;
        if (at > data_end)
            at = data_end;
    }
    else
    {
        int overflow;
        at = data_start + (e->length ? (int)mul_div_u64((u64)(data_end - data_start), offset, e->length, &overflow) : 0);
        mp3_reset();
    }

    base_ticks = offset;
    fed_frames = 0;
    feeding_done = 0;
    pending = 0;
    playing = 1;
    feed();
    set_timer(5);
}

static void pause(void)
{
    paused_at = position();
    playing = 0;
    stop_sound();
    set_timer(0);
}

static void select_entry(int i, int start)
{
    if (!count)
        return;

    stop_sound();
    current = (i + count) % count;
    paused_at = 0;
    playing = 0;
    message[0] = 0;

    /* Keep it in view. */
    int rows = (HEIGHT - LIST_Y - 10) / ROW_H;
    if (current < scroll)
        scroll = current;
    if (current >= scroll + rows)
        scroll = current - rows + 1;

    if (start)
        play_from(0);
    else
        set_timer(0);

    /* A file's length (and its tags) are known once it's been read. */
    if (!start && list[current].kind != KIND_TUNE)
        load(&list[current]);
}


/* ---------- drawing ---------- */

static int hover(int x, int y, int w, int h)
{
    return inside(mouse_x, mouse_y, x, y, w, h);
}

static void draw_cover(int x, int y, int size, const struct entry *e)
{
    /* A gradient tile in the track's colours with a big note on it. */
    for (int row = 0; row < size; row += 4)
        fill(x, y + row, size, 4, mix(e->color_top, e->color_bottom, row * 255 / size), 255);

    int s = size / 10;
    circle(x + size * 36 / 100, y + size * 68 / 100, s + 4, 0xFFFFFF, 235);
    circle(x + size * 66 / 100, y + size * 62 / 100, s + 4, 0xFFFFFF, 235);
    fill(x + size * 36 / 100 + s - 1, y + size * 26 / 100, s / 2 + 2, size * 42 / 100, 0xFFFFFF, 235);
    fill(x + size * 66 / 100 + s - 1, y + size * 20 / 100, s / 2 + 2, size * 42 / 100, 0xFFFFFF, 235);
    line(x + size * 36 / 100 + s, y + size * 27 / 100, x + size * 66 / 100 + s + s / 2,
         y + size * 21 / 100, s - 2, 0xFFFFFF, 235);

    if (e->kind != KIND_TUNE)
    {
        const char *tag = e->kind == KIND_MP3 ? "MP3" : "WAV";
        int tw = text_width(tag, FONT_SMALL) + 14;
        round_rect(x + size - tw - 10, y + 10, tw, 22, 11, 0x000000, 90);
        text(x + size - tw - 3, y + 13, tag, 0xFFFFFF, FONT_SMALL);
    }
}

/* Text shortened with "..." to fit. */
static void fit_text(int x, int y, const char *s, int max_w, u32 rgb, int font, int centered)
{
    char buf[64];
    str_copy(buf, s, sizeof(buf));
    while (str_len(buf) > 3 && text_width(buf, font) > max_w)
    {
        int n = str_len(buf);
        buf[n - 4] = '.';
        buf[n - 3] = '.';
        buf[n - 2] = '.';
        buf[n - 1] = 0;
    }
    if (centered)
        text_centered(x, y, buf, rgb, font);
    else
        text(x, y, buf, rgb, font);
}

static void draw(void)
{
    char buf[16], buf2[16];
    const struct entry *t = &list[current];

    fill(0, 0, WIDTH, HEIGHT, theme.window, 255);

    /* Now playing (left). */
    fill(0, 0, LEFT_W, HEIGHT, theme.light ? 0xF1F3F7 : mix(theme.window, 0x000000, 60), 255);
    fill(LEFT_W, 0, 1, HEIGHT, theme.divider, 255);

    int cover = 220, cx = (LEFT_W - cover) / 2, cy = 28;

    round_rect(cx, cy + 6, cover, cover, 18, 0x000000, 50);
    draw_cover(cx, cy, cover, t);

    fit_text(LEFT_W / 2, cy + cover + 18, t->title, LEFT_W - 30, theme.text, FONT_TITLE, 1);
    fit_text(LEFT_W / 2, cy + cover + 22 + font_height(FONT_TITLE), t->artist, LEFT_W - 30,
             theme.text_dim, FONT_UI, 1);

    /* Progress. */
    int px = 34, pw = LEFT_W - 68, py = cy + cover + 86;
    u32 pos = position(), len = t->length;
    int ov;
    int done = len ? (int)mul_div_u64(pos > len ? len : pos, (u64)pw, len, &ov) : 0;

    round_rect(px, py, pw, 6, 3, theme.divider, 255);
    if (done > 0)
        round_rect(px, py, done, 6, 3, theme.accent, 255);
    circle(px + done, py + 3, 7, theme.text, 255);

    format_time(buf, pos);
    if (len)
        format_time(buf2, len);
    else
        str_copy(buf2, "--:--", sizeof(buf2));
    text(px, py + 14, buf, theme.text_dim, FONT_SMALL);
    text_right(px + pw, py + 14, buf2, theme.text_dim, FONT_SMALL);

    /* Controls. */
    int by = py + 62, mid = LEFT_W / 2;
    u32 ink = theme.text;

    if (hover(mid - 98, by - 22, 44, 44))
        circle(mid - 76, by, 22, theme.hover, 60);
    triangle(mid - 88, by, 12, 18, -1, ink);
    triangle(mid - 77, by, 12, 18, -1, ink);
    fill(mid - 90, by - 9, 3, 19, ink, 255);

    circle(mid, by, 30, theme.accent, 255);
    if (hover(mid - 30, by - 30, 60, 60))
        circle(mid, by, 30, 0xFFFFFF, 30);

    if (playing)
    {
        fill(mid - 9, by - 11, 6, 22, 0xFFFFFF, 255);
        fill(mid + 3, by - 11, 6, 22, 0xFFFFFF, 255);
    }
    else
        triangle(mid - 7, by, 20, 24, 1, 0xFFFFFF);

    if (hover(mid + 54, by - 22, 44, 44))
        circle(mid + 76, by, 22, theme.hover, 60);
    triangle(mid + 65, by, 12, 18, 1, ink);
    triangle(mid + 76, by, 12, 18, 1, ink);
    fill(mid + 88, by - 9, 3, 19, ink, 255);

    if (message[0])
        fit_text(LEFT_W / 2, by + 42, message, LEFT_W - 20, 0xFF6A7A, FONT_SMALL, 1);

    /* Library (right). */
    int lx = LEFT_W + 28;

    text(lx, 24, "Library", theme.text, FONT_TITLE);
    str_number(buf, count);
    str_append(buf, count == 1 ? " song" : " songs", sizeof(buf));
    text_right(WIDTH - 28, 32, buf, theme.text_dim, FONT_UI);

    int rows = (HEIGHT - LIST_Y - 10) / ROW_H;

    for (int r = 0; r < rows && scroll + r < count; r++)
    {
        int i = scroll + r;
        int y = LIST_Y + r * ROW_H;
        int on = i == current;
        const struct entry *e = &list[i];

        if (on)
            round_rect(lx - 10, y, WIDTH - lx - 18, ROW_H - 6, 10, theme.accent, theme.light ? 40 : 70);
        else if (hover(lx - 10, y, WIDTH - lx - 18, ROW_H - 6))
            round_rect(lx - 10, y, WIDTH - lx - 18, ROW_H - 6, 10, theme.hover, 40);

        /* Small cover. */
        fill(lx, y + 7, 32, 32, e->color_top, 255);
        fill(lx, y + 23, 32, 16, e->color_bottom, 140);

        if (on && playing)
        {
            /* Little "equaliser" bars that move. */
            u32 now = ticks() / 10;
            for (int b = 0; b < 3; b++)
            {
                int h = 6 + (int)((now * (u32)(b + 2) + (u32)b * 5) % 14);
                fill(lx + 7 + b * 7, y + 35 - h, 4, h, 0xFFFFFF, 255);
            }
        }
        else if (e->kind != KIND_TUNE)
            text_centered(lx + 16, y + 15, e->kind == KIND_MP3 ? "mp3" : "wav", 0xFFFFFF, FONT_SMALL);

        fit_text(lx + 46, y + 6, e->title, WIDTH - lx - 130, on ? theme.accent : theme.text, FONT_UI_BOLD, 0);
        fit_text(lx + 46, y + 7 + font_height(FONT_UI_BOLD), e->artist, WIDTH - lx - 130,
                 theme.text_dim, FONT_SMALL, 0);

        if (e->length)
        {
            format_time(buf, e->length);
            text_right(WIDTH - 40, y + 15, buf, theme.text_dim, FONT_UI);
        }
    }

    /* A scroll bar when there's more than fits. */
    if (count > rows)
    {
        int track_h = rows * ROW_H - 6;
        int bar_h = track_h * rows / count;
        int bar_y = LIST_Y + track_h * scroll / count;
        round_rect(WIDTH - 12, bar_y, 4, bar_h, 2, theme.text_faint, 160);
    }

    if (!count || list[0].kind == KIND_TUNE)
        text(lx, HEIGHT - 26, "Add .mp3 or .wav files to Music or Downloads to play them here.",
             theme.text_faint, FONT_SMALL);

    present();
}


/* ---------- events ---------- */

static void click(int x, int y)
{
    int cover = 220, cy = 28;
    int py = cy + cover + 86, by = py + 62, mid = LEFT_W / 2;
    int px = 34, pw = LEFT_W - 68;

    if (inside(x, y, mid - 30, by - 30, 60, 60))
    {
        if (playing)
            pause();
        else
            play_from(paused_at >= list[current].length && list[current].length ? 0 : paused_at);
    }
    else if (inside(x, y, mid - 98, by - 22, 44, 44))
    {
        /* Back: to the start, or the track before if near the start. */
        int was = playing;
        if (position() < 300)
            select_entry(current - 1, was);
        else if (was)
            play_from(0);
        else
            paused_at = 0;
    }
    else if (inside(x, y, mid + 54, by - 22, 44, 44))
        select_entry(current + 1, playing);
    else if (inside(x, y, px - 8, py - 10, pw + 16, 26) && list[current].length)
    {
        /* Jump to a point in the song. */
        int to = x - px;
        if (to < 0) to = 0;
        if (to > pw) to = pw;

        int ov;
        u32 offset = (u32)mul_div_u64(list[current].length, (u64)to, (u64)pw, &ov);

        if (playing)
            play_from(offset);
        else
            paused_at = offset;
    }
    else if (x > LEFT_W && y >= LIST_Y)
    {
        int i = scroll + (y - LIST_Y) / ROW_H;

        if (i >= 0 && i < count)
            select_entry(i, 1);
    }
}

int main(void)
{
    window(WIDTH, HEIGHT, "Music");
    get_theme(&theme);
    pcm = mem_alloc(4096 * 2 * sizeof(short));

    build_list();

    /* Opened with a song (from Files or the Terminal): play it. */
    char arg[160];
    if (get_arg(arg, sizeof(arg)) > 0)
    {
        int slash = 0;
        for (int i = 0; arg[i]; i++)
            if (arg[i] == '/')
                slash = i;

        char folder[160];
        str_copy(folder, arg, slash + 1);
        int before = count;
        add_file(slash ? folder : "", arg + slash + 1);

        for (int i = 0; i < count; i++)
            if (str_eq(list[i].path, arg))
            {
                /* Newly added files go to the end: bring it to the top. */
                if (i == before && i > 0)
                {
                    struct entry t = list[i];
                    for (int k = i; k > 0; k--)
                        list[k] = list[k - 1];
                    list[0] = t;
                    i = 0;
                }
                select_entry(i, 1);
                break;
            }
    }
    else if (count && list[0].kind != KIND_TUNE)
        load(&list[0]);

    draw();

    for (;;)
    {
        struct app_event e;

        wait_event(&e);

        switch (e.type)
        {
        case EVENT_APP_REDRAW:
            get_theme(&theme);
            draw();
            break;

        case EVENT_APP_TIMER:
            if (playing && list[current].kind != KIND_TUNE)
            {
                feed();
                if (feeding_done && !pending && audio_left() == 0)
                {
                    select_entry(current + 1, 1);   /* next song */
                    draw();
                    break;
                }
            }
            else if (playing && position() >= list[current].length)
                select_entry(current + 1, 1);       /* next song */

            /* The screen doesn't need redrawing more than a few times a second. */
            {
                static u32 last_draw = 0;
                if (ticks() - last_draw >= 20)
                {
                    last_draw = ticks();
                    draw();
                }
            }
            break;

        case EVENT_APP_MOUSE_MOVE:
            mouse_x = e.x;
            mouse_y = e.y;
            draw();
            break;

        case EVENT_APP_WHEEL:
        {
            int rows = (HEIGHT - LIST_Y - 10) / ROW_H;
            scroll -= e.wheel;
            if (scroll > count - rows) scroll = count - rows;
            if (scroll < 0) scroll = 0;
            draw();
            break;
        }

        case EVENT_APP_MOUSE_DOWN:
            click(e.x, e.y);
            draw();
            break;

        case EVENT_APP_KEY:
            if (e.key == ' ')
                click(LEFT_W / 2, 28 + 220 + 86 + 62);
            else if (e.key == KEY_RIGHT)
                select_entry(current + 1, playing);
            else if (e.key == KEY_LEFT)
                select_entry(current - 1, playing);
            else if (e.key == KEY_DOWN || e.key == KEY_UP)
                select_entry(current + (e.key == KEY_DOWN ? 1 : -1), 0);
            else if (e.key == '\n')
                select_entry(current, 1);
            else
                break;
            draw();
            break;
        }
    }
}
