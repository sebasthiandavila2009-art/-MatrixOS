/*
 * MatrixOS Snake
 *
 * Eat the apples, don't hit the walls or yourself. Each apple makes the
 * snake longer and the game a little faster.
 *
 * Keys: arrows (or W A S D) to steer, Space to pause, Enter to start again.
 * The best score is kept in /System/Snake high score.txt.
 */
#include "matrix.h"

APP("Snake", APP_ICON_SNAKE);

#define COLS    24
#define ROWS    18
#define CELL    22
#define TOP     56                          /* the score bar */
#define WIDTH   (COLS * CELL + 24)
#define HEIGHT  (TOP + ROWS * CELL + 12)
#define BOARD_X 12
#define BOARD_Y TOP
#define MAX_LEN (COLS * ROWS)

#define SCORE_FILE "/System/Snake high score.txt"

enum { READY, PLAYING, PAUSED, OVER };

static int snake_x[MAX_LEN], snake_y[MAX_LEN];  /* [0] = head */
static int length;
static int dir_x, dir_y;
static int queued_x[2], queued_y[2];            /* turns typed between steps */
static int queued;
static int apple_x, apple_y;
static int score, best;
static int state = READY;
static int step_ticks;
static unsigned int seed;
static struct app_theme theme;
static int new_best;

static unsigned int rnd(void)
{
    seed = seed * 1103515245u + 12345u;
    return (seed >> 16) & 0x7FFF;
}

static void load_best(void)
{
    char buf[16];
    int n = file_read(SCORE_FILE, buf, sizeof(buf) - 1);

    best = 0;
    if (n > 0)
    {
        buf[n] = 0;
        for (int i = 0; buf[i] >= '0' && buf[i] <= '9'; i++)
            best = best * 10 + (buf[i] - '0');
    }
}

static void save_best(void)
{
    char buf[16];
    str_number(buf, best);
    file_write(SCORE_FILE, buf, str_len(buf));
}

static int on_snake(int x, int y, int from)
{
    for (int i = from; i < length; i++)
        if (snake_x[i] == x && snake_y[i] == y)
            return 1;
    return 0;
}

static void place_apple(void)
{
    if (length >= MAX_LEN)
        return;

    do
    {
        apple_x = (int)(rnd() % COLS);
        apple_y = (int)(rnd() % ROWS);
    } while (on_snake(apple_x, apple_y, 0));
}

static void new_game(void)
{
    length = 4;
    for (int i = 0; i < length; i++)
    {
        snake_x[i] = COLS / 2 - 4 - i;
        snake_y[i] = ROWS / 2;
    }
    dir_x = 1;
    dir_y = 0;
    queued = 0;
    score = 0;
    new_best = 0;
    step_ticks = 12;
    place_apple();
}

/* ---------- sounds ---------- */

static void sound_eat(void)
{
    static const struct app_note n[] = { { 880, 3 }, { 1320, 4 } };
    sound_play(0, n, 2);
}

static void sound_over(void)
{
    static const struct app_note n[] = { { 523, 10 }, { 392, 10 }, { 311, 12 }, { 196, 24 } };
    sound_play(0, n, 4);
}

static void sound_start(void)
{
    static const struct app_note n[] = { { 523, 6 }, { 659, 6 }, { 784, 10 } };
    sound_play(0, n, 3);
}

/* ---------- drawing ---------- */

static void draw_cell_rect(int x, int y, int pad, int r, u32 rgb, int alpha)
{
    round_rect(BOARD_X + x * CELL + pad, BOARD_Y + y * CELL + pad,
               CELL - 2 * pad, CELL - 2 * pad, r, rgb, alpha);
}

static void draw(void)
{
    u32 board = theme.light ? 0xE9EEF5 : 0x0B1424;
    u32 grid = theme.light ? 0xDCE3EE : 0x101C32;

    fill(0, 0, WIDTH, HEIGHT, theme.window, 255);

    /* Score bar. */
    char label[48], num[12];
    str_copy(label, "Score  ", sizeof(label));
    str_number(num, score);
    str_append(label, num, sizeof(label));
    text(BOARD_X + 4, 16, label, theme.text, FONT_UI_BOLD);

    str_copy(label, "Best  ", sizeof(label));
    str_number(num, best);
    str_append(label, num, sizeof(label));
    text_right(WIDTH - BOARD_X - 4, 16, label, new_best ? 0x36C86A : theme.text_dim, FONT_UI);

    /* Board: a soft checkerboard. */
    round_rect(BOARD_X - 2, BOARD_Y - 2, COLS * CELL + 4, ROWS * CELL + 4, 12, board, 255);
    for (int y = 0; y < ROWS; y++)
        for (int x = (y & 1); x < COLS; x += 2)
            fill(BOARD_X + x * CELL, BOARD_Y + y * CELL, CELL, CELL, grid, 255);

    /* Apple: red, with a little leaf. */
    int ax = BOARD_X + apple_x * CELL + CELL / 2, ay = BOARD_Y + apple_y * CELL + CELL / 2 + 1;
    circle(ax, ay, CELL / 2 - 3, 0xE8364A, 255);
    circle(ax - 3, ay - 3, 3, 0xFF8A96, 160);
    line(ax, ay - CELL / 2 + 4, ax + 3, ay - CELL / 2 + 1, 2, 0x5A3A1A, 255);
    circle(ax + 5, ay - CELL / 2 + 3, 3, 0x36C86A, 255);

    /* Snake: tail fades a little toward the end. */
    for (int i = length - 1; i >= 0; i--)
    {
        int t = length > 1 ? i * 120 / (length - 1) : 0;
        u32 body = mix(0x3BE07A, 0x1E8F4C, t);

        if (i == 0)
        {
            draw_cell_rect(snake_x[i], snake_y[i], 1, 8, 0x46F08A, 255);

            /* Eyes, looking the way it's going. */
            int cx = BOARD_X + snake_x[0] * CELL + CELL / 2;
            int cy = BOARD_Y + snake_y[0] * CELL + CELL / 2;
            int ex = dir_y ? 4 : 0, ey = dir_x ? 4 : 0;
            int fx = dir_x * 3, fy = dir_y * 3;
            circle(cx + fx + ex, cy + fy + ey, 3, 0xFFFFFF, 255);
            circle(cx + fx - ex, cy + fy - ey, 3, 0xFFFFFF, 255);
            circle(cx + fx + ex + dir_x, cy + fy + ey + dir_y, 1, 0x0A1A10, 255);
            circle(cx + fx - ex + dir_x, cy + fy - ey + dir_y, 1, 0x0A1A10, 255);
        }
        else
            draw_cell_rect(snake_x[i], snake_y[i], 2, 6, body, 255);
    }

    /* Messages over the board. */
    if (state != PLAYING)
    {
        const char *big = state == READY ? "Snake" : state == PAUSED ? "Paused" : "Game over";
        const char *small = state == READY ? "Press Enter or click to start"
                          : state == PAUSED ? "Press Space to keep going"
                          : "Press Enter or click to play again";
        int cx = BOARD_X + COLS * CELL / 2, cy = BOARD_Y + ROWS * CELL / 2;

        round_rect(cx - 150, cy - 56, 300, 112, 18, theme.light ? 0xFFFFFF : 0x0A1222, 225);
        text_centered(cx, cy - 40, big, theme.text, FONT_TITLE);
        if (state == OVER && new_best)
            text_centered(cx, cy - 2, "New best score!", 0x36C86A, FONT_UI_BOLD);
        else if (state == READY)
            text_centered(cx, cy - 2, "Arrows to steer, Space to pause", theme.text_dim, FONT_SMALL);
        text_centered(cx, cy + 22, small, theme.text_dim, FONT_SMALL);
    }

    present();
}

/* ---------- the game ---------- */

static void turn(int x, int y)
{
    /* The direction it'll be going when this turn happens. */
    int last_x = queued ? queued_x[queued - 1] : dir_x;
    int last_y = queued ? queued_y[queued - 1] : dir_y;

    if ((x == -last_x && y == -last_y) || (x == last_x && y == last_y) || queued == 2)
        return;

    queued_x[queued] = x;
    queued_y[queued] = y;
    queued++;
}

static void step(void)
{
    if (queued)
    {
        dir_x = queued_x[0];
        dir_y = queued_y[0];
        queued_x[0] = queued_x[1];
        queued_y[0] = queued_y[1];
        queued--;
    }

    int nx = snake_x[0] + dir_x, ny = snake_y[0] + dir_y;
    int eating = nx == apple_x && ny == apple_y;

    /* Walls, or itself (the tail moves out of the way unless it's eating). */
    if (nx < 0 || ny < 0 || nx >= COLS || ny >= ROWS ||
        (on_snake(nx, ny, 0) && !(!eating && nx == snake_x[length - 1] && ny == snake_y[length - 1])))
    {
        state = OVER;
        sound_over();
        if (score > best)
        {
            best = score;
            new_best = 1;
            save_best();
        }
        set_timer(0);
        return;
    }

    if (eating && length < MAX_LEN)
        length++;

    for (int i = length - 1; i > 0; i--)
    {
        snake_x[i] = snake_x[i - 1];
        snake_y[i] = snake_y[i - 1];
    }
    snake_x[0] = nx;
    snake_y[0] = ny;

    if (eating)
    {
        score += 10;
        sound_eat();
        place_apple();

        /* A bit faster every few apples. */
        if (score % 30 == 0 && step_ticks > 5)
        {
            step_ticks--;
            set_timer(step_ticks);
        }
    }
}

static void start(void)
{
    new_game();
    state = PLAYING;
    sound_start();
    set_timer(step_ticks);
}

int main(void)
{
    window(WIDTH, HEIGHT, "Snake");
    get_theme(&theme);
    seed = ticks() * 2654435761u + 1;
    load_best();
    new_game();
    draw();

    for (;;)
    {
        struct app_event e;
        wait_event(&e);

        switch (e.type)
        {
        case EVENT_APP_REDRAW:
            get_theme(&theme);
            break;

        case EVENT_APP_TIMER:
            if (state == PLAYING)
                step();
            break;

        case EVENT_APP_MOUSE_DOWN:
            if (state == READY || state == OVER)
                start();
            break;

        case EVENT_APP_KEY:
        {
            int k = e.key;

            if (k == '\n' && (state == READY || state == OVER))
                start();
            else if (k == ' ' && state == PLAYING)
            {
                state = PAUSED;
                set_timer(0);
            }
            else if ((k == ' ' || k == '\n') && state == PAUSED)
            {
                state = PLAYING;
                set_timer(step_ticks);
            }
            else if (state == PLAYING)
            {
                if (k == KEY_UP || k == 'w' || k == 'W') turn(0, -1);
                else if (k == KEY_DOWN || k == 's' || k == 'S') turn(0, 1);
                else if (k == KEY_LEFT || k == 'a' || k == 'A') turn(-1, 0);
                else if (k == KEY_RIGHT || k == 'd' || k == 'D') turn(1, 0);
            }
            break;
        }

        default:
            continue;
        }

        draw();
    }
}
