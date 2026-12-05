/*
 * MatrixOS Music
 *
 * A music player for tunes written as notes. Each track has a melody
 * and a bass line, played together by the sound driver (Sound Blaster
 * 16, or just the melody on the PC speaker).
 *
 * Tracks are classics that are free for everyone to use (their
 * composers lived long ago), plus the MatrixOS theme.
 *
 * Note format: "E5:2" = the E in octave 5 for 2 units, "R:2" = rest,
 * "T:12" = from here on, one unit lasts 12 ticks (100 ticks a second).
 */
#include "matrix.h"

APP("Music", APP_ICON_MUSIC);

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

static struct app_theme theme;
static int mouse_x = -1, mouse_y = -1;

static int current = 0;
static int playing = 0;
static u32 started = 0;         /* tick the track (virtually) started */
static u32 paused_at = 0;       /* position while paused */
static u32 lengths[TRACKS];     /* in ticks */

static struct app_note melody[MAX_NOTES], bass[MAX_NOTES];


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

static void play_from(u32 offset)
{
    u32 t;
    int nm = parse(tracks[current].melody, melody, MAX_NOTES, &t);
    int nb = parse(tracks[current].bass, bass, MAX_NOTES, &t);
    int sm = skip(melody, nm, offset);
    int sb = skip(bass, nb, offset);

    sound_play(0, melody + sm, nm - sm);
    sound_play(1, bass + sb, nb - sb);

    started = ticks() - offset;
    playing = 1;
    set_timer(10);
}

static u32 position(void)
{
    if (!playing)
        return paused_at;

    u32 p = ticks() - started;
    return p > lengths[current] ? lengths[current] : p;
}

static void pause(void)
{
    paused_at = position();
    playing = 0;
    sound_stop(0);
    sound_stop(1);
    set_timer(0);
}

static void select_track(int i, int start)
{
    current = (i + TRACKS) % TRACKS;
    paused_at = 0;

    if (start)
        play_from(0);
    else
        pause();
}


/* ---------- drawing ---------- */

static int hover(int x, int y, int w, int h)
{
    return inside(mouse_x, mouse_y, x, y, w, h);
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

static void draw_cover(int x, int y, int size, const struct track *t)
{
    /* A gradient tile in the track's colours with a big note on it. */
    for (int row = 0; row < size; row += 4)
        fill(x, y + row, size, 4, mix(t->color_top, t->color_bottom, row * 255 / size), 255);

    int s = size / 10;
    circle(x + size * 36 / 100, y + size * 68 / 100, s + 4, 0xFFFFFF, 235);
    circle(x + size * 66 / 100, y + size * 62 / 100, s + 4, 0xFFFFFF, 235);
    fill(x + size * 36 / 100 + s - 1, y + size * 26 / 100, s / 2 + 2, size * 42 / 100, 0xFFFFFF, 235);
    fill(x + size * 66 / 100 + s - 1, y + size * 20 / 100, s / 2 + 2, size * 42 / 100, 0xFFFFFF, 235);
    line(x + size * 36 / 100 + s, y + size * 27 / 100, x + size * 66 / 100 + s + s / 2,
         y + size * 21 / 100, s - 2, 0xFFFFFF, 235);
}

static void draw(void)
{
    char buf[16], buf2[16];
    const struct track *t = &tracks[current];

    fill(0, 0, WIDTH, HEIGHT, theme.window, 255);

    /* Now playing (left). */
    fill(0, 0, LEFT_W, HEIGHT, theme.light ? 0xF1F3F7 : mix(theme.window, 0x000000, 60), 255);
    fill(LEFT_W, 0, 1, HEIGHT, theme.divider, 255);

    int cover = 220, cx = (LEFT_W - cover) / 2, cy = 28;

    round_rect(cx, cy + 6, cover, cover, 18, 0x000000, 50);
    draw_cover(cx, cy, cover, t);

    text_centered(LEFT_W / 2, cy + cover + 18, t->title, theme.text, FONT_TITLE);
    text_centered(LEFT_W / 2, cy + cover + 22 + font_height(FONT_TITLE), t->artist, theme.text_dim, FONT_UI);

    /* Progress. */
    int px = 34, pw = LEFT_W - 68, py = cy + cover + 86;
    u32 pos = position(), len = lengths[current];
    int done = len ? (int)(pos * (u32)pw / len) : 0;

    round_rect(px, py, pw, 6, 3, theme.divider, 255);
    if (done > 0)
        round_rect(px, py, done, 6, 3, theme.accent, 255);
    circle(px + done, py + 3, 7, theme.text, 255);

    format_time(buf, pos);
    format_time(buf2, len);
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

    /* Library (right). */
    int lx = LEFT_W + 28;

    text(lx, 24, "Library", theme.text, FONT_TITLE);
    str_number(buf, TRACKS);
    str_append(buf, " songs", sizeof(buf));
    text_right(WIDTH - 28, 32, buf, theme.text_dim, FONT_UI);

    for (int i = 0; i < TRACKS; i++)
    {
        int y = 74 + i * ROW_H;
        int on = i == current;

        if (on)
            round_rect(lx - 10, y, WIDTH - lx - 18, ROW_H - 6, 10, theme.accent, theme.light ? 40 : 70);
        else if (hover(lx - 10, y, WIDTH - lx - 18, ROW_H - 6))
            round_rect(lx - 10, y, WIDTH - lx - 18, ROW_H - 6, 10, theme.hover, 40);

        /* Small cover. */
        fill(lx, y + 7, 32, 32, tracks[i].color_top, 255);
        fill(lx, y + 23, 32, 16, tracks[i].color_bottom, 140);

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

        text(lx + 46, y + 6, tracks[i].title, on ? theme.accent : theme.text, FONT_UI_BOLD);
        text(lx + 46, y + 7 + font_height(FONT_UI_BOLD), tracks[i].artist, theme.text_dim, FONT_SMALL);

        format_time(buf, lengths[i]);
        text_right(WIDTH - 40, y + 15, buf, theme.text_dim, FONT_UI);
    }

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
            play_from(paused_at >= lengths[current] ? 0 : paused_at);
    }
    else if (inside(x, y, mid - 98, by - 22, 44, 44))
    {
        /* Back: to the start, or the track before if near the start. */
        select_track(position() < 300 ? current - 1 : current, playing);
    }
    else if (inside(x, y, mid + 54, by - 22, 44, 44))
        select_track(current + 1, playing);
    else if (inside(x, y, px - 8, py - 10, pw + 16, 26))
    {
        /* Jump to a point in the song. */
        int at = x - px;
        if (at < 0) at = 0;
        if (at > pw) at = pw;

        u32 offset = lengths[current] * (u32)at / (u32)pw;

        if (playing)
            play_from(offset);
        else
            paused_at = offset;
    }
    else if (x > LEFT_W)
    {
        int i = (y - 74) / ROW_H;

        if (y >= 74 && i >= 0 && i < TRACKS)
            select_track(i, 1);
    }
}

int main(void)
{
    window(WIDTH, HEIGHT, "Music");
    get_theme(&theme);

    for (int i = 0; i < TRACKS; i++)
    {
        u32 a, b;
        parse(tracks[i].melody, melody, MAX_NOTES, &a);
        parse(tracks[i].bass, bass, MAX_NOTES, &b);
        lengths[i] = a > b ? a : b;
    }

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
            if (playing && position() >= lengths[current])
                select_track(current + 1, 1);     /* next song */
            draw();
            break;

        case EVENT_APP_MOUSE_MOVE:
            mouse_x = e.x;
            mouse_y = e.y;
            draw();
            break;

        case EVENT_APP_MOUSE_DOWN:
            click(e.x, e.y);
            draw();
            break;

        case EVENT_APP_KEY:
            if (e.key == ' ')
                click(LEFT_W / 2, 28 + 220 + 86 + 62);
            else if (e.key == KEY_RIGHT)
                select_track(current + 1, playing);
            else if (e.key == KEY_LEFT)
                select_track(current - 1, playing);
            else if (e.key == KEY_DOWN || e.key == KEY_UP)
                select_track(current + (e.key == KEY_DOWN ? 1 : -1), 0);
            else if (e.key == '\n')
                select_track(current, 1);
            else
                break;
            draw();
            break;
        }
    }
}
