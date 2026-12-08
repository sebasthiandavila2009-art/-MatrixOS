/*
 * MatrixOS Videos
 *
 * Plays video files: MPEG-1 (.mpg / .mpeg) with sound, decoded by
 * pl_mpeg (apps/lib/video.c). Lists the videos in Videos, Downloads and
 * Documents; opens one from Files, the Terminal or Web.
 *
 * The sound card keeps time: each picture is shown when the sound has
 * reached it (without sound, the timer does).
 *
 * Keys: Space play / pause, Left / Right 10 seconds back / on, Esc back to
 * the list. The window can be resized and snapped; the picture keeps its shape.
 */
#include "matrix.h"
#include "lib/video.h"

APP_WITH_MEMORY("Videos", APP_ICON_VIDEOS, 32);

static int W = 860, H = 560;
#define BAR_H    64
#define ROW_H    56
#define MAX_LIST 100

static struct app_theme theme;
static int mouse_x = -1, mouse_y = -1;
static u32 last_mouse_move = 0;

/* ---------- the list ---------- */

struct entry
{
    char path[160];
    char name[64];
    int size;
};

static struct entry list[MAX_LIST];
static int count, scroll;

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

static int is_video(const char *name)
{
    return ends_with(name, ".mpg") || ends_with(name, ".mpeg") || ends_with(name, ".mp4") ||
           ends_with(name, ".m4v");
}

static void add(const char *folder, const char *name)
{
    if (count >= MAX_LIST || !is_video(name))
        return;
    struct entry *e = &list[count];
    str_copy(e->path, folder, sizeof(e->path));
    if (folder[str_len(folder) - 1] != '/')
        str_append(e->path, "/", sizeof(e->path));
    str_append(e->path, name, sizeof(e->path));
    for (int i = 0; i < count; i++)
        if (str_eq(list[i].path, e->path))
            return;
    str_copy(e->name, name, sizeof(e->name));
    e->size = file_info(e->path);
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
            add(folder, name);
        else if (depth < 2)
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
    folder_create("/Videos");
    scan("/Videos", 0);
    scan("/Downloads", 1);
    scan("/Documents", 1);
}

/* ---------- playing ---------- */

enum { MODE_LIST, MODE_PLAY };
static int mode = MODE_LIST;
static char title[64];
static char message[96];

static u32 *pix = 0;                /* the picture being shown */
static int vw, vh;                  /* its size */
static int duration;                /* ms */
static int playing, ended;
static int have_audio, sound_ok;
static int rate;

static int start_ms;                /* the time where playing (re)started */
static u32 started_tick;            /* (without sound) */
static u32 fed;                     /* sound frames handed over since then */
static short abuf[1152 * 2];
static int apend, audio_done, first_audio;
static int next_ms, have_next, video_done;
static int paused_at;

static u32 frames_to_ms(u32 frames, u32 hz)
{
    return hz ? frames / hz * 1000 + frames % hz * 1000 / hz : 0;
}

/* Where the video is now, in ms. */
static int clock_ms(void)
{
    if (!playing)
        return paused_at;
    if (have_audio && sound_ok && !first_audio)
    {
        int played = (int)frames_to_ms(fed, (u32)rate) - (int)frames_to_ms((u32)audio_left(), 44100);
        return start_ms + (played > 0 ? played : 0);
    }
    return start_ms + (int)(ticks() - started_tick) * 10;
}

static void restart_at(int ms)
{
    audio_stop();
    if (ms > 0)
        vid_seek_ms(ms);
    start_ms = ms;
    started_tick = ticks();
    fed = 0;
    apend = 0;
    audio_done = 0;
    first_audio = 1;
    have_next = 0;
    video_done = 0;
    ended = 0;
}

static void close_video(void)
{
    audio_stop();
    set_timer(0);
    vid_close();
    playing = 0;
    mode = MODE_LIST;
    window(W, H, "Videos");
}

static void open_video(const char *path, const char *name)
{
    message[0] = 0;

    if (ends_with(name, ".mp4") || ends_with(name, ".m4v"))
    {
        str_copy(message, "MP4 videos can't play yet: convert it to .mpg (see below).", sizeof(message));
        system_sound("error");
        return;
    }

    if (!vid_open(path))
    {
        str_copy(message, "That file couldn't be opened as a video.", sizeof(message));
        system_sound("error");
        return;
    }

    vw = vid_width();
    vh = vid_height();
    if (vw <= 0 || vh <= 0 || vw > 1920 || vh > 1088)
    {
        vid_close();
        str_copy(message, "That video is too big to play.", sizeof(message));
        return;
    }

    free(pix);
    pix = malloc((unsigned long)vw * (unsigned long)vh * 4);
    if (!pix)
    {
        vid_close();
        str_copy(message, "Not enough memory for that video.", sizeof(message));
        return;
    }
    for (int i = 0; i < vw * vh; i++)
        pix[i] = 0xFF000000;            /* the decoder fills in the colour, not the alpha */

    duration = vid_duration_ms();
    have_audio = vid_has_audio();
    rate = vid_samplerate();
    sound_ok = 1;
    str_copy(title, name, sizeof(title));
    window(W, H, title);

    mode = MODE_PLAY;
    playing = 1;
    paused_at = 0;
    restart_at(0);
    set_timer(1);
}

static void pause_play(void)
{
    if (playing)
    {
        paused_at = clock_ms();
        playing = 0;
        audio_stop();
    }
    else
    {
        if (ended)
            paused_at = 0;
        playing = 1;
        restart_at(paused_at);
    }
}

static void seek_to(int ms)
{
    if (ms < 0) ms = 0;
    if (duration && ms > duration - 500) ms = duration - 500;
    if (ms < 0) ms = 0;
    paused_at = ms;
    if (playing)
        restart_at(ms);
    else
    {
        restart_at(ms);
        /* Show the picture there. */
        int t;
        vid_next_frame(pix, &t, 1);
        have_next = 0;
    }
}

/* Keep sound going and show the next picture when it's time. 1 = the picture changed. */
static int tick(void)
{
    if (!playing)
        return 0;

    /* About half a second of sound waiting at the card. */
    for (int guard = 0; have_audio && sound_ok && !audio_done && guard < 30 && audio_left() < 22050; guard++)
    {
        int ms;
        if (!apend)
        {
            if (!vid_next_audio(abuf, &ms))
            {
                audio_done = 1;
                break;
            }
            if (first_audio)
            {
                start_ms = ms;
                first_audio = 0;
            }
            apend = 1;
        }
        int r = audio_play(abuf, 1152, rate, 2);
        if (r == 0)
            break;
        if (r < 0)
        {
            sound_ok = 0;                   /* no sound card: the timer keeps time */
            started_tick = ticks();
            break;
        }
        fed += 1152;
        apend = 0;
    }

    int now = clock_ms(), changed = 0;

    for (int guard = 0; guard < 8 && !video_done; guard++)
    {
        if (!have_next)
        {
            /* Far behind: decode without drawing to catch up. */
            int draw = !(have_next == 0 && next_ms + 250 < now);
            have_next = vid_next_frame(pix, &next_ms, draw);
            if (!have_next)
            {
                video_done = 1;
                break;
            }
            changed = draw;
        }
        if (next_ms > now)
            break;
        have_next = 0;                      /* shown: on to the next */
    }

    if (video_done && (!have_audio || !sound_ok || audio_done) && audio_left() == 0)
    {
        playing = 0;
        ended = 1;
        paused_at = duration;
        changed = 1;
    }

    return changed;
}

/* ---------- drawing ---------- */

static void time_text(char *out, int ms)
{
    char part[4];
    int s = ms / 1000;
    str_number(out, s / 60);
    str_append(out, ":", 12);
    str_two(part, s % 60);
    str_append(out, part, 12);
}

static void triangle(int x, int cy, int w, int h, u32 color)
{
    for (int c = 0; c < w; c++)
    {
        int half = h * (w - c) / (2 * w);
        fill(x + c, cy - half, 1, half * 2 + 1, color, 255);
    }
}

static int controls_shown(void)
{
    return !playing || ticks() - last_mouse_move < 250 || mouse_y > H - BAR_H - 20;
}

static void draw_player(void)
{
    fill(0, 0, W, H, 0x000000, 255);

    /* The picture, as big as fits, keeping its shape. */
    int aw = W, ah = H;
    int dw = aw, dh = aw * vh / vw;
    if (dh > ah)
    {
        dh = ah;
        dw = ah * vw / vh;
    }
    picture(pix, vw, vh, (aw - dw) / 2, (ah - dh) / 2, dw, dh);

    if (ended)
    {
        round_rect(W / 2 - 46, H / 2 - 46, 92, 92, 46, 0x000000, 150);
        triangle(W / 2 - 14, H / 2, 36, 40, 0xFFFFFF);
    }

    if (!controls_shown())
    {
        present();
        return;
    }

    /* Controls along the bottom. */
    int y = H - BAR_H;
    fill(0, y, W, BAR_H, 0x000000, 170);

    int cx = 36, cy = y + BAR_H / 2;
    if (inside(mouse_x, mouse_y, cx - 20, cy - 20, 40, 40))
        circle(cx, cy, 20, 0xFFFFFF, 40);
    if (playing)
    {
        fill(cx - 8, cy - 10, 6, 20, 0xFFFFFF, 255);
        fill(cx + 2, cy - 10, 6, 20, 0xFFFFFF, 255);
    }
    else
        triangle(cx - 6, cy, 18, 22, 0xFFFFFF);

    char a[16], b[16], t[40];
    int now = clock_ms();
    time_text(a, now);
    time_text(b, duration);
    str_copy(t, a, sizeof(t));
    str_append(t, " / ", sizeof(t));
    str_append(t, b, sizeof(t));
    int tx = 72;
    text(tx, cy - font_height(FONT_SMALL) / 2, t, 0xFFFFFF, FONT_SMALL);

    /* Seek bar. */
    int sx = tx + text_width("00:00 / 00:00", FONT_SMALL) + 20, sw = W - sx - 120;
    round_rect(sx, cy - 3, sw, 6, 3, 0xFFFFFF, 60);
    int done = duration ? (int)((u32)(now > duration ? duration : now) / 100 * (u32)sw / (u32)(duration / 100 ? duration / 100 : 1)) : 0;
    if (done > sw) done = sw;
    if (done > 0)
        round_rect(sx, cy - 3, done, 6, 3, theme.accent, 255);
    circle(sx + done, cy, 7, 0xFFFFFF, 255);

    /* Back to the list. */
    button(W - 104, cy - 16, 90, 32, "All videos", 0xFFFFFF, 0xFFFFFF, inside(mouse_x, mouse_y, W - 104, cy - 16, 90, 32));

    if (!sound_ok && have_audio)
        text(16, 14, "No sound card: playing without sound", 0xFFB020, FONT_SMALL);

    present();
}

static void draw_list(void)
{
    fill(0, 0, W, H, theme.window, 255);
    text(28, 22, "Videos", theme.text, FONT_TITLE);

    char num[16];
    str_number(num, count);
    str_append(num, count == 1 ? " video" : " videos", sizeof(num));
    text_right(W - 28, 30, num, theme.text_dim, FONT_UI);

    int y0 = 72;
    int rows = (H - y0 - 90) / ROW_H;

    for (int r = 0; r < rows && scroll + r < count; r++)
    {
        struct entry *e = &list[scroll + r];
        int y = y0 + r * ROW_H;
        int hov = inside(mouse_x, mouse_y, 18, y, W - 36, ROW_H - 6);

        if (hov)
            round_rect(18, y, W - 36, ROW_H - 6, 12, theme.hover, 45);

        /* A little film tile with a play mark. */
        round_rect(30, y + 7, 56, 36, 8, theme.light ? 0x2A3242 : 0x1C2740, 255);
        triangle(52, y + 25, 14, 16, 0xFFFFFF);

        text(102, y + 8, e->name, theme.text, FONT_UI_BOLD);
        char info[64];
        str_copy(info, e->path, sizeof(info));
        text(102, y + 10 + font_height(FONT_UI_BOLD), info, theme.text_dim, FONT_SMALL);

        if (e->size > 0)
        {
            str_number(num, e->size / (1024 * 1024));
            str_append(num, e->size >= 1024 * 1024 ? " MB" : "", sizeof(num));
            if (e->size < 1024 * 1024)
            {
                str_number(num, e->size / 1024 + 1);
                str_append(num, " KB", sizeof(num));
            }
            text_right(W - 36, y + 17, num, theme.text_dim, FONT_UI);
        }
    }

    if (!count)
    {
        text(28, y0 + 10, "No videos yet.", theme.text, FONT_UI_BOLD);
        text(28, y0 + 36, "Put .mpg videos in the Videos or Downloads folder, or download one in Web.",
             theme.text_dim, FONT_UI);
    }

    if (message[0])
        text(28, H - 78, message, 0xFF6A7A, FONT_UI);

    text(28, H - 52, "To turn any video into one MatrixOS plays, on your PC run:", theme.text_faint, FONT_SMALL);
    text(28, H - 32, "ffmpeg -i video.mp4 -c:v mpeg1video -q:v 4 -c:a mp2 -b:a 192k video.mpg",
         theme.text_dim, FONT_MONO);
    present();
}

static void draw(void)
{
    if (mode == MODE_PLAY)
        draw_player();
    else
        draw_list();
}

/* ---------- events ---------- */

static void click(int x, int y)
{
    if (mode == MODE_LIST)
    {
        int y0 = 72;
        if (y >= y0)
        {
            int i = scroll + (y - y0) / ROW_H;
            if (i < count && (y - y0) / ROW_H < (H - y0 - 90) / ROW_H)
                open_video(list[i].path, list[i].name);
        }
        return;
    }

    int cy = H - BAR_H / 2;
    if (y < H - BAR_H)
    {
        pause_play();                       /* click the picture: play / pause */
        return;
    }
    if (inside(x, y, 16, cy - 20, 40, 40))
        pause_play();
    else if (inside(x, y, W - 104, cy - 16, 90, 32))
    {
        close_video();
        build_list();
    }
    else
    {
        int tx = 72;
        int sx = tx + text_width("00:00 / 00:00", FONT_SMALL) + 20, sw = W - sx - 120;
        if (x >= sx - 6 && x <= sx + sw + 6 && duration)
        {
            int at = x - sx;
            if (at < 0) at = 0;
            if (at > sw) at = sw;
            seek_to((int)((u32)duration / 100 * (u32)at / (u32)sw * 100));
        }
    }
}

int main(void)
{
    window(W, H, "Videos");
    window_resizable(480, 320);
    get_theme(&theme);

    u32 heap = 24u * 1024 * 1024;
    void *mem = mem_alloc(heap);
    if (!mem)
    {
        heap = mem_free() - 256 * 1024;
        mem = mem_alloc(heap);
    }
    heap_init(mem, heap);

    build_list();

    char arg[160];
    if (get_arg(arg, sizeof(arg)) > 0)
    {
        const char *name = arg;
        for (const char *p = arg; *p; p++)
            if (*p == '/')
                name = p + 1;
        open_video(arg, name);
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

        case EVENT_APP_RESIZE:
            W = e.x;
            H = e.y;
            window(W, H, mode == MODE_PLAY ? title : "Videos");
            draw();
            break;

        case EVENT_APP_TIMER:
        {
            static u32 last_draw = 0;
            int changed = tick();
            /* The time and seek bar move along a few times a second. */
            if (changed || (controls_shown() && ticks() - last_draw >= 25))
            {
                last_draw = ticks();
                draw();
            }
            if (!playing && mode == MODE_PLAY)
                set_timer(ended ? 0 : 1);
            break;
        }

        case EVENT_APP_MOUSE_MOVE:
            mouse_x = e.x;
            mouse_y = e.y;
            last_mouse_move = ticks();
            if (mode == MODE_LIST || !playing)
                draw();
            break;

        case EVENT_APP_MOUSE_DOWN:
            click(e.x, e.y);
            if (mode == MODE_PLAY)
                set_timer(1);
            draw();
            break;

        case EVENT_APP_WHEEL:
            if (mode == MODE_LIST)
            {
                scroll -= e.wheel;
                if (scroll > count - 1) scroll = count - 1;
                if (scroll < 0) scroll = 0;
                draw();
            }
            break;

        case EVENT_APP_KEY:
            if (mode == MODE_PLAY)
            {
                if (e.key == ' ')
                    pause_play();
                else if (e.key == KEY_RIGHT)
                    seek_to(clock_ms() + 10000);
                else if (e.key == KEY_LEFT)
                    seek_to(clock_ms() - 10000);
                else if (e.key == 27)
                {
                    close_video();
                    build_list();
                }
                set_timer(1);
                draw();
            }
            break;
        }
    }
}
