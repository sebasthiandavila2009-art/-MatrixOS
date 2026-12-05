/*
 * MatrixOS Photos
 *
 * Shows your pictures (the wallpaper collection for now) as a grid.
 * Click one to see it big; arrows or the side buttons go through them,
 * and "Set as wallpaper" puts it on your desktop.
 */
#include "matrix.h"

APP("Photos", APP_ICON_PHOTOS);

#define WIDTH   880
#define HEIGHT  560
#define COLS    3
#define CARD_W  256
#define CARD_H  144
#define GAP     20
#define GRID_Y  78

static struct app_theme theme;
static int count = 0;
static int viewing = -1;                /* picture shown big, -1 = grid */
static int mouse_x = -1, mouse_y = -1;
static int scroll = 0;

static int hover(int x, int y, int w, int h)
{
    return inside(mouse_x, mouse_y, x, y, w, h);
}

static void card_pos(int i, int *x, int *y)
{
    int grid_w = COLS * CARD_W + (COLS - 1) * GAP;

    *x = (WIDTH - grid_w) / 2 + (i % COLS) * (CARD_W + GAP);
    *y = GRID_Y + (i / COLS) * (CARD_H + 44) - scroll;
}

static void chevron(int cx, int cy, int dir, u32 color)
{
    line(cx + 4 * dir, cy - 9, cx - 4 * dir, cy, 3, color, 255);
    line(cx - 4 * dir, cy, cx + 4 * dir, cy + 9, 3, color, 255);
}

static void draw_grid(void)
{
    char buf[48], num[8];

    for (int i = 0; i < count; i++)
    {
        int x, y;
        card_pos(i, &x, &y);

        if (y > HEIGHT || y + CARD_H + 30 < GRID_Y - 10)
            continue;

        int over = hover(x, y, CARD_W, CARD_H);

        if (over)
            round_rect(x - 5, y - 5, CARD_W + 10, CARD_H + 10, 14, theme.accent, 255);
        else
            round_rect(x - 1, y - 1, CARD_W + 2, CARD_H + 2, 11, theme.divider, 255);

        image_draw(i, x, y, CARD_W, CARD_H, 1);

        image_name(i, buf, sizeof(buf));
        text(x + 2, y + CARD_H + 10, buf, theme.text, FONT_UI_BOLD);

        if (i == current_wallpaper())
            text_right(x + CARD_W - 2, y + CARD_H + 12, "Wallpaper", theme.accent, FONT_SMALL);
    }

    /* Header over the grid. */
    fill(0, 0, WIDTH, GRID_Y - 16, theme.window, 255);
    text(32, 22, "All Photos", theme.text, FONT_TITLE);
    str_number(num, count);
    str_copy(buf, num, sizeof(buf));
    str_append(buf, count == 1 ? " picture" : " pictures", sizeof(buf));
    text_right(WIDTH - 32, 30, buf, theme.text_dim, FONT_UI);

    if (!count)
        text_centered(WIDTH / 2, HEIGHT / 2, "No pictures yet", theme.text_dim, FONT_TITLE);
}

/* The big picture fills this box, keeping its shape. */
static void viewer_box(int *x, int *y, int *w, int *h)
{
    u32 size = image_size(viewing);
    int iw = (int)(size & 0xFFFF), ih = (int)(size >> 16);
    int bw = WIDTH - 160, bh = HEIGHT - 150;

    if (!iw || !ih)
    {
        iw = 16;
        ih = 9;
    }

    *w = bw;
    *h = bw * ih / iw;

    if (*h > bh)
    {
        *h = bh;
        *w = bh * iw / ih;
    }

    *x = (WIDTH - *w) / 2;
    *y = 62 + (bh - *h) / 2;
}

static void draw_viewer(void)
{
    char buf[48], num[8];
    int x, y, w, h;

    /* Dark backdrop, like a photo viewer. */
    fill(0, 0, WIDTH, HEIGHT, theme.light ? 0xEEF1F6 : 0x05070C, 255);

    /* Top bar: back, name, position. */
    int back_over = hover(16, 14, 130, 34);
    round_rect(16, 14, 130, 34, 10, theme.field, back_over ? 255 : 160);
    chevron(34, 31, 1, theme.text);
    text(48, 14 + (34 - font_height(FONT_UI)) / 2, "All Photos", theme.text, FONT_UI);

    image_name(viewing, buf, sizeof(buf));
    text_centered(WIDTH / 2, 18, buf, theme.text, FONT_TITLE);

    str_number(num, viewing + 1);
    str_copy(buf, num, sizeof(buf));
    str_append(buf, " of ", sizeof(buf));
    str_number(num, count);
    str_append(buf, num, sizeof(buf));
    text_right(WIDTH - 24, 22, buf, theme.text_dim, FONT_UI);

    viewer_box(&x, &y, &w, &h);
    round_rect(x - 2, y + 4, w + 4, h + 4, 8, 0x000000, 60);
    image_draw(viewing, x, y, w, h, 0);

    /* Previous / next. */
    int mid = y + h / 2;
    if (count > 1)
    {
        round_rect(18, mid - 26, 52, 52, 26, theme.field, hover(18, mid - 26, 52, 52) ? 255 : 170);
        chevron(44, mid, 1, theme.text);
        round_rect(WIDTH - 70, mid - 26, 52, 52, 26, theme.field, hover(WIDTH - 70, mid - 26, 52, 52) ? 255 : 170);
        chevron(WIDTH - 44, mid, -1, theme.text);
    }

    /* Set as wallpaper. */
    int is_wall = viewing == current_wallpaper();
    int bx = WIDTH / 2 - 110, by = HEIGHT - 66;

    button(bx, by, 220, 42, is_wall ? "Your wallpaper" : "Set as wallpaper",
           is_wall ? theme.divider : theme.accent, is_wall ? theme.text_dim : 0xFFFFFF,
           !is_wall && hover(bx, by, 220, 42));
}

static void draw(void)
{
    fill(0, 0, WIDTH, HEIGHT, theme.window, 255);

    if (viewing >= 0)
        draw_viewer();
    else
        draw_grid();

    present();
}

static void step(int delta)
{
    if (count > 0)
        viewing = (viewing + delta + count) % count;
}

static void click(int x, int y)
{
    if (viewing < 0)
    {
        for (int i = 0; i < count; i++)
        {
            int cx, cy;
            card_pos(i, &cx, &cy);

            if (inside(x, y, cx, cy, CARD_W, CARD_H + 30) && cy + CARD_H > GRID_Y - 16)
            {
                viewing = i;
                return;
            }
        }
        return;
    }

    int bx, by, bw, bh;
    viewer_box(&bx, &by, &bw, &bh);
    int mid = by + bh / 2;

    if (inside(x, y, 16, 14, 130, 34))
        viewing = -1;
    else if (count > 1 && inside(x, y, 18, mid - 26, 52, 52))
        step(-1);
    else if (count > 1 && inside(x, y, WIDTH - 70, mid - 26, 52, 52))
        step(1);
    else if (inside(x, y, WIDTH / 2 - 110, HEIGHT - 66, 220, 42) && viewing != current_wallpaper())
    {
        /* Show the button pressed while the wallpaper loads. */
        button(WIDTH / 2 - 110, HEIGHT - 66, 220, 42, "Setting...", theme.divider, theme.text_dim, 0);
        present();
        set_wallpaper(viewing);
    }
}

int main(void)
{
    window(WIDTH, HEIGHT, "Photos");
    get_theme(&theme);
    count = image_count();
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

        case EVENT_APP_MOUSE_MOVE:
            mouse_x = e.x;
            mouse_y = e.y;
            draw();
            break;

        case EVENT_APP_MOUSE_DOWN:
            click(e.x, e.y);
            draw();
            break;

        case EVENT_APP_WHEEL:
        {
            int rows = (count + COLS - 1) / COLS;
            int max = rows * (CARD_H + 44) + GRID_Y - HEIGHT + 20;

            if (viewing >= 0)
            {
                step(e.wheel > 0 ? 1 : -1);
                draw();
                break;
            }

            scroll += e.wheel * 40;
            if (scroll > max) scroll = max;
            if (scroll < 0) scroll = 0;
            draw();
            break;
        }

        case EVENT_APP_KEY:
            if (viewing >= 0)
            {
                if (e.key == KEY_LEFT) step(-1);
                else if (e.key == KEY_RIGHT || e.key == ' ') step(1);
                else if (e.key == 27 || e.key == '\b') viewing = -1;
                else break;
                draw();
            }
            else if (e.key == '\n' && count)
            {
                viewing = 0;
                draw();
            }
            break;
        }
    }
}
