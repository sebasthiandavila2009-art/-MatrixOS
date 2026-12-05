/*
 * MatrixOS Clock
 *
 *   Clock      an analog clock face and the time and date
 *   Stopwatch  start / stop, laps, reset
 *   Timer      pick minutes and seconds, it rings when it reaches zero
 */
#include "matrix.h"

APP("Clock", APP_ICON_CLOCK);

#define WIDTH  560
#define HEIGHT 400
#define TABS_Y 16
#define TAB_W  120
#define TAB_H  34

enum { TAB_CLOCK, TAB_STOPWATCH, TAB_TIMER };
static const char *const tab_names[3] = { "Clock", "Stopwatch", "Timer" };

static struct app_theme theme;
static int tab = TAB_CLOCK;
static int mouse_x = -1, mouse_y = -1;
static int last_second = -1;

/* Stopwatch (times in ticks, 100 per second). */
static int sw_running = 0;
static u32 sw_started = 0;
static u32 sw_total = 0;
static u32 laps[64];
static int lap_count = 0;

/* Timer. */
static int tm_minutes = 5, tm_seconds = 0;
static int tm_running = 0, tm_paused = 0, tm_done = 0;
static u32 tm_end = 0;              /* tick it reaches zero */
static u32 tm_left = 0;             /* ticks left while paused */
static u32 tm_length = 0;

static const char *const months[12] = {
    "January", "February", "March", "April", "May", "June", "July",
    "August", "September", "October", "November", "December"
};
static const char *const weekdays[7] = {
    "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"
};

static int weekday(int y, int m, int d)
{
    static const int t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3)
        y--;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

static int hover(int x, int y, int w, int h)
{
    return inside(mouse_x, mouse_y, x, y, w, h);
}

/* "mm:ss" or "mm:ss.cc" from ticks. */
static void format_ticks(char *out, u32 t, int hundredths)
{
    char part[4];
    u32 seconds = t / 100;

    out[0] = 0;
    if (seconds >= 3600)
    {
        str_number(part, (int)(seconds / 3600));
        str_append(out, part, 16);
        str_append(out, ":", 16);
    }
    str_two(part, (int)(seconds / 60 % 60));
    str_append(out, part, 16);
    str_append(out, ":", 16);
    str_two(part, (int)(seconds % 60));
    str_append(out, part, 16);

    if (hundredths)
    {
        str_append(out, ".", 16);
        str_two(part, (int)(t % 100));
        str_append(out, part, 16);
    }
}

static u32 stopwatch_now(void)
{
    return sw_total + (sw_running ? ticks() - sw_started : 0);
}

static u32 timer_left(void)
{
    if (!tm_running)
        return (u32)(tm_minutes * 60 + tm_seconds) * 100;
    if (tm_paused)
        return tm_left;

    u32 now = ticks();
    return (int)(tm_end - now) > 0 ? tm_end - now : 0;
}


/* ---------- drawing ---------- */

static void draw_tabs(void)
{
    int x0 = (WIDTH - 3 * TAB_W) / 2;

    round_rect(x0 - 4, TABS_Y - 4, 3 * TAB_W + 8, TAB_H + 8, 14, theme.field, theme.light ? 255 : 150);

    for (int i = 0; i < 3; i++)
    {
        int x = x0 + i * TAB_W;

        if (i == tab)
            round_rect(x, TABS_Y, TAB_W, TAB_H, 11, theme.accent, 255);
        else if (hover(x, TABS_Y, TAB_W, TAB_H))
            round_rect(x, TABS_Y, TAB_W, TAB_H, 11, theme.hover, 60);

        text_centered(x + TAB_W / 2, TABS_Y + (TAB_H - font_height(FONT_UI_BOLD)) / 2,
                      tab_names[i], i == tab ? 0xFFFFFF : theme.text, i == tab ? FONT_UI_BOLD : FONT_UI);
    }
}

static void hand(int cx, int cy, int step, int length, int width, u32 color)
{
    line(cx - sin1000(step) * length / 6000, cy + cos1000(step) * length / 6000,
         cx + sin1000(step) * length / 1000, cy - cos1000(step) * length / 1000, width, color, 255);
}

static void draw_clock(void)
{
    struct app_time t;
    char buf[32], part[8];
    int cx = 160, cy = 228, r = 130;

    get_time(&t);

    /* Face. */
    u32 face = theme.light ? 0xFFFFFF : 0x11151E;
    u32 ink = theme.light ? 0x1E2533 : 0xE8ECF4;

    circle(cx, cy + 3, r + 6, 0x000000, 50);
    circle(cx, cy, r + 6, theme.light ? 0xC9D0DC : 0x2C3342, 255);
    circle(cx, cy, r, face, 255);

    for (int i = 0; i < 60; i++)
    {
        int big = i % 5 == 0;
        int inner = big ? r - 18 : r - 9;

        line(cx + sin1000(i) * inner / 1000, cy - cos1000(i) * inner / 1000,
             cx + sin1000(i) * (r - 5) / 1000, cy - cos1000(i) * (r - 5) / 1000,
             big ? 3 : 1, big ? ink : mix(ink, face, 140), 255);
    }

    static const char *const nums[4] = { "12", "3", "6", "9" };
    for (int i = 0; i < 4; i++)
    {
        int step = i * 15;
        int nx = cx + sin1000(step) * (r - 36) / 1000;
        int ny = cy - cos1000(step) * (r - 36) / 1000 - font_height(FONT_TITLE) / 2;
        text_centered(nx, ny, nums[i], ink, FONT_TITLE);
    }

    int hour_step = (t.hour % 12) * 5 + t.minute / 12;

    hand(cx, cy, hour_step, r * 52 / 100, 7, ink);
    hand(cx, cy, t.minute, r * 78 / 100, 5, ink);
    hand(cx, cy, t.second, r * 86 / 100, 2, 0xFF7A1E);
    circle(cx, cy, 7, 0xFF7A1E, 255);
    circle(cx, cy, 3, face, 255);

    /* Digital time and date. */
    int h = t.hour;
    const char *suffix = "";

    if (!theme.clock_24h)
    {
        suffix = h < 12 ? "AM" : "PM";
        h = h % 12 ? h % 12 : 12;
    }

    str_number(buf, h);
    str_append(buf, ":", sizeof(buf));
    str_two(part, t.minute);
    str_append(buf, part, sizeof(buf));

    int x = 330;
    int end = text(x, 120, buf, theme.text, FONT_DISPLAY);

    str_append(part, "", 1);
    str_copy(part, ":", sizeof(part));
    char sec[4];
    str_two(sec, t.second);
    str_append(part, sec, sizeof(part));
    text(end + 4, 120 + font_height(FONT_DISPLAY) - font_height(FONT_TITLE) - 8, part, theme.text_dim, FONT_TITLE);

    if (suffix[0])
        text(x + 2, 120 + font_height(FONT_DISPLAY) + 2, suffix, theme.accent, FONT_UI_BOLD);

    str_copy(buf, weekdays[weekday(t.year, t.month, t.day)], sizeof(buf));
    text(x, 238, buf, theme.text, FONT_TITLE);

    str_copy(buf, months[(t.month - 1) % 12], sizeof(buf));
    str_append(buf, " ", sizeof(buf));
    str_number(part, t.day);
    str_append(buf, part, sizeof(buf));
    str_append(buf, ", ", sizeof(buf));
    str_number(part, t.year);
    str_append(buf, part, sizeof(buf));
    text(x, 238 + font_height(FONT_TITLE) + 4, buf, theme.text_dim, FONT_UI);
}

static void draw_stopwatch(void)
{
    char buf[24];
    u32 now = stopwatch_now();

    format_ticks(buf, now, 1);
    text_centered(WIDTH / 2, 86, buf, theme.text, FONT_DISPLAY);

    int by = 168;
    u32 go = sw_running ? 0xE5484D : 0x2FB463;

    button(WIDTH / 2 - 150, by, 140, 44, sw_running ? "Stop" : "Start", go, 0xFFFFFF,
           hover(WIDTH / 2 - 150, by, 140, 44));
    button(WIDTH / 2 + 10, by, 140, 44, sw_running ? "Lap" : "Reset",
           theme.light ? 0xE3E7EE : 0x2A303C, (sw_running || now) ? theme.text : theme.text_faint,
           hover(WIDTH / 2 + 10, by, 140, 44));

    /* Laps, newest first. */
    int y = 236;
    for (int i = lap_count - 1; i >= 0 && y < HEIGHT - 28; i--)
    {
        char label[12], value[24];
        u32 split = laps[i] - (i ? laps[i - 1] : 0);

        str_copy(label, "Lap ", sizeof(label));
        str_number(value, i + 1);
        str_append(label, value, sizeof(label));
        format_ticks(value, split, 1);

        fill(120, y - 6, WIDTH - 240, 1, theme.divider, 255);
        text(130, y, label, theme.text_dim, FONT_UI);
        text_right(WIDTH - 130, y, value, theme.text, FONT_MONO);
        y += 30;
    }
}

static void draw_timer(void)
{
    char buf[24];
    u32 left = timer_left();
    int cx = WIDTH / 2, cy = 168, r = 92;

    /* Progress ring: 60 dots, lit for the part still to go. */
    int lit = tm_running && tm_length ? (int)((left * 60 + tm_length - 1) / tm_length) : 60;

    for (int i = 0; i < 60; i++)
    {
        int x = cx + sin1000(i) * r / 1000, y = cy - cos1000(i) * r / 1000;
        circle(x, y, 4, i < lit ? (tm_done ? 0xE5484D : theme.accent) : theme.divider, 255);
    }

    format_ticks(buf, left + 99, 0);
    text_centered(cx, cy - font_height(FONT_DISPLAY) / 2, buf,
                  tm_done ? 0xE5484D : theme.text, FONT_DISPLAY);

    if (tm_done)
        text_centered(cx, cy + 40, "Time's up!", 0xE5484D, FONT_UI_BOLD);

    if (!tm_running)
    {
        /* Minute / second adjusters and presets. */
        button(cx - 170, cy - 40, 40, 36, "+", theme.field, theme.text, hover(cx - 170, cy - 40, 40, 36));
        button(cx - 170, cy + 6, 40, 36, CHAR_MINUS, theme.field, theme.text, hover(cx - 170, cy + 6, 40, 36));
        text_centered(cx - 150, cy + 48, "min", theme.text_dim, FONT_SMALL);
        button(cx + 130, cy - 40, 40, 36, "+", theme.field, theme.text, hover(cx + 130, cy - 40, 40, 36));
        button(cx + 130, cy + 6, 40, 36, CHAR_MINUS, theme.field, theme.text, hover(cx + 130, cy + 6, 40, 36));
        text_centered(cx + 150, cy + 48, "sec", theme.text_dim, FONT_SMALL);

        static const int presets[5] = { 1, 3, 5, 10, 15 };
        for (int i = 0; i < 5; i++)
        {
            int x = cx - 5 * 66 / 2 + i * 66;
            char label[8];
            str_number(label, presets[i]);
            str_append(label, " min", sizeof(label));
            button(x, 286, 58, 30, label, theme.field, theme.text, hover(x, 286, 58, 30));
        }
    }

    int by = 334;
    int can_start = tm_running || tm_minutes || tm_seconds;
    u32 go = tm_running && !tm_paused ? 0xE8A93A : 0x2FB463;

    button(cx - 150, by, 140, 44, !tm_running ? "Start" : tm_paused ? "Resume" : "Pause",
           can_start ? go : theme.divider, 0xFFFFFF, hover(cx - 150, by, 140, 44));
    button(cx + 10, by, 140, 44, "Reset", theme.light ? 0xE3E7EE : 0x2A303C,
           tm_running ? theme.text : theme.text_faint, hover(cx + 10, by, 140, 44));
}

static void draw(void)
{
    fill(0, 0, WIDTH, HEIGHT, theme.window, 255);
    draw_tabs();

    if (tab == TAB_CLOCK)
        draw_clock();
    else if (tab == TAB_STOPWATCH)
        draw_stopwatch();
    else
        draw_timer();

    present();
}

/* Fast timer events only while something is counting. */
static void update_timer(void)
{
    if ((tab == TAB_STOPWATCH && sw_running) || (tab == TAB_TIMER && tm_running && !tm_paused))
        set_timer(5);
    else if (tm_running && !tm_paused)
        set_timer(20);                      /* keep watching for zero */
    else
        set_timer(25);                      /* the clock's second hand */
}


/* ---------- actions ---------- */

static void ring(void)
{
    static struct app_note alarm[40];
    int n = 0;

    for (int rep = 0; rep < 4; rep++)
    {
        for (int i = 0; i < 3; i++)
        {
            alarm[n].hz = 1568; alarm[n++].ticks = 10;
            alarm[n].hz = 0;    alarm[n++].ticks = 5;
        }
        alarm[n].hz = 0; alarm[n++].ticks = 30;
    }

    sound_play(0, alarm, n);
}

static void click(int x, int y)
{
    int x0 = (WIDTH - 3 * TAB_W) / 2;

    if (inside(x, y, x0, TABS_Y, 3 * TAB_W, TAB_H))
    {
        tab = (x - x0) / TAB_W;
        return;
    }

    if (tab == TAB_STOPWATCH)
    {
        if (inside(x, y, WIDTH / 2 - 150, 168, 140, 44))
        {
            if (sw_running)
                sw_total += ticks() - sw_started;
            else
                sw_started = ticks();
            sw_running = !sw_running;
        }
        else if (inside(x, y, WIDTH / 2 + 10, 168, 140, 44))
        {
            if (sw_running)
            {
                if (lap_count < 64)
                    laps[lap_count++] = stopwatch_now();
            }
            else
            {
                sw_total = 0;
                lap_count = 0;
            }
        }
    }
    else if (tab == TAB_TIMER)
    {
        int cx = WIDTH / 2, cy = 168;

        if (!tm_running)
        {
            if (inside(x, y, cx - 170, cy - 40, 40, 36) && tm_minutes < 99) tm_minutes++;
            if (inside(x, y, cx - 170, cy + 6, 40, 36) && tm_minutes > 0) tm_minutes--;
            if (inside(x, y, cx + 130, cy - 40, 40, 36)) tm_seconds = (tm_seconds + 5) % 60;
            if (inside(x, y, cx + 130, cy + 6, 40, 36)) tm_seconds = (tm_seconds + 55) % 60;

            static const int presets[5] = { 1, 3, 5, 10, 15 };
            for (int i = 0; i < 5; i++)
                if (inside(x, y, cx - 5 * 66 / 2 + i * 66, 286, 58, 30))
                {
                    tm_minutes = presets[i];
                    tm_seconds = 0;
                }

            tm_done = 0;
        }

        if (inside(x, y, cx - 150, 334, 140, 44))
        {
            if (!tm_running && (tm_minutes || tm_seconds))
            {
                tm_length = (u32)(tm_minutes * 60 + tm_seconds) * 100;
                tm_end = ticks() + tm_length;
                tm_running = 1;
                tm_paused = 0;
                tm_done = 0;
                sound_stop(0);
            }
            else if (tm_running && tm_paused)
            {
                tm_end = ticks() + tm_left;
                tm_paused = 0;
            }
            else if (tm_running)
            {
                tm_left = timer_left();
                tm_paused = 1;
            }
        }
        else if (inside(x, y, cx + 10, 334, 140, 44) && tm_running)
        {
            tm_running = 0;
            tm_paused = 0;
        }
    }
}

int main(void)
{
    window(WIDTH, HEIGHT, "Clock");
    get_theme(&theme);
    update_timer();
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
        {
            /* Timer reached zero? */
            if (tm_running && !tm_paused && timer_left() == 0)
            {
                tm_running = 0;
                tm_done = 1;
                tab = TAB_TIMER;
                ring();
                draw();
                update_timer();
                break;
            }

            struct app_time t;
            get_time(&t);

            if (tab != TAB_CLOCK || t.second != last_second)
            {
                last_second = t.second;
                draw();
            }
            break;
        }

        case EVENT_APP_MOUSE_MOVE:
            mouse_x = e.x;
            mouse_y = e.y;
            draw();
            break;

        case EVENT_APP_MOUSE_DOWN:
            mouse_x = e.x;
            mouse_y = e.y;
            click(e.x, e.y);
            update_timer();
            draw();
            break;

        case EVENT_APP_KEY:
            if (e.key == ' ' && tab == TAB_STOPWATCH)
            {
                click(WIDTH / 2 - 150 + 1, 169);
                update_timer();
                draw();
            }
            else if (e.key == '\t')
            {
                tab = (tab + 1) % 3;
                update_timer();
                draw();
            }
            break;
        }
    }
}
