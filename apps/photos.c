/*
 * MatrixOS Photos
 *
 * Shows your pictures as a grid: the wallpaper collection, plus picture
 * files (PNG, JPEG, GIF, BMP) in Documents, Downloads and Pictures.
 * Click one to see it big; arrows or the side buttons go through them.
 * Wallpapers can be set as your desktop. Opening a picture file in Files
 * starts Photos showing it.
 */
#include "matrix.h"

APP_WITH_MEMORY("Photos", APP_ICON_PHOTOS, 24);

#define WIDTH     880
#define HEIGHT    560
#define COLS      3
#define CARD_W    256
#define CARD_H    144
#define GAP       20
#define GRID_Y    78
#define MAX_ITEMS 120
#define PATH_MAX  160

struct item
{
    int wallpaper;              /* wallpaper number, or -1 for a file */
    char path[PATH_MAX];
    char name[64];
    struct pic thumb;
    int state;                  /* 0 = not loaded yet, 1 = ready, 2 = couldn't open */
};

static struct app_theme theme;
static struct item items[MAX_ITEMS];
static int count = 0;
static int viewing = -1;                /* picture shown big, -1 = grid */
static int mouse_x = -1, mouse_y = -1;
static int scroll = 0;

/* The big picture (files only). Memory above `view_mark` is just for it. */
static struct pic big;
static int big_for = -1, big_failed = 0;
static u32 view_mark = 0;

static int hover(int x, int y, int w, int h)
{
    return inside(mouse_x, mouse_y, x, y, w, h);
}


/* ---------- finding pictures ---------- */

static void add_file(const char *path, const char *name)
{
    if (count >= MAX_ITEMS)
        return;

    for (int i = 0; i < count; i++)
        if (str_eq(items[i].path, path))
            return;

    struct item *it = &items[count++];
    it->wallpaper = -1;
    str_copy(it->path, path, PATH_MAX);
    str_copy(it->name, name, sizeof(it->name));
    it->state = 0;
}

static void scan(const char *folder, int depth)
{
    char name[64], path[PATH_MAX];

    for (int n = 0; count < MAX_ITEMS; n++)
    {
        int kind = file_list(folder, n, name);
        if (!kind)
            break;

        str_copy(path, folder, sizeof(path));
        str_append(path, "/", sizeof(path));
        str_append(path, name, sizeof(path));

        if (kind == 1 && pic_name(name))
            add_file(path, name);
        else if (kind == 2 && depth < 2)
            scan(path, depth + 1);
    }
}

static void find_pictures(const char *opened)
{
    /* The wallpapers first. */
    int walls = image_count();
    for (int i = 0; i < walls && count < MAX_ITEMS; i++)
    {
        items[count].wallpaper = i;
        image_name(i, items[count].name, sizeof(items[count].name));
        items[count].path[0] = 0;
        items[count].state = 1;
        count++;
    }

    /* The file Photos was opened with goes first among the files. */
    if (opened[0])
    {
        int slash = 0;
        for (int i = 0; opened[i]; i++)
            if (opened[i] == '/')
                slash = i + 1;
        add_file(opened, opened + slash);
    }

    scan("/Documents", 0);
    scan("/Downloads", 0);
    scan("/Pictures", 0);
}

/* Load one thumbnail that hasn't been loaded yet. 1 = did one. */
static int load_next_thumb(void)
{
    if (viewing >= 0)
        return 0;               /* the big picture's memory is in use */

    for (int i = 0; i < count; i++)
        if (items[i].state == 0)
        {
            items[i].state = pic_load(items[i].path, &items[i].thumb, CARD_W, CARD_H) ? 1 : 2;
            return 1;
        }
    return 0;
}


/* ---------- drawing ---------- */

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

/* Fit a w x h picture inside a box, keeping its shape. */
static void fit(int w, int h, int bx, int by, int bw, int bh, int *x, int *y, int *ow, int *oh)
{
    if (w <= 0 || h <= 0)
    {
        w = 16;
        h = 9;
    }

    *ow = bw;
    *oh = (int)((u32)bw * (u32)h / (u32)w);
    if (*oh > bh)
    {
        *oh = bh;
        *ow = (int)((u32)bh * (u32)w / (u32)h);
    }
    if (*ow < 1) *ow = 1;
    if (*oh < 1) *oh = 1;
    *x = bx + (bw - *ow) / 2;
    *y = by + (bh - *oh) / 2;
}

static void draw_grid(void)
{
    char buf[80], num[8];

    for (int i = 0; i < count; i++)
    {
        struct item *it = &items[i];
        int x, y;
        card_pos(i, &x, &y);

        if (y > HEIGHT || y + CARD_H + 30 < GRID_Y - 10)
            continue;

        int over = hover(x, y, CARD_W, CARD_H);

        if (over)
            round_rect(x - 5, y - 5, CARD_W + 10, CARD_H + 10, 14, theme.accent, 255);
        else
            round_rect(x - 1, y - 1, CARD_W + 2, CARD_H + 2, 11, theme.divider, 255);

        if (it->wallpaper >= 0)
            image_draw(it->wallpaper, x, y, CARD_W, CARD_H, 1);
        else
        {
            round_rect(x, y, CARD_W, CARD_H, 10, theme.light ? 0xE6EAF0 : 0x10141C, 255);
            if (it->state == 1)
            {
                int px, py, pw, ph;
                fit(it->thumb.w, it->thumb.h, x, y, CARD_W, CARD_H, &px, &py, &pw, &ph);
                picture(it->thumb.pixels, it->thumb.w, it->thumb.h, px, py, pw, ph);
            }
            else
                text_centered(x + CARD_W / 2, y + CARD_H / 2 - 8,
                              it->state == 2 ? "Can't open this picture" : "Loading...",
                              theme.text_dim, FONT_UI);
        }

        str_copy(buf, it->name, sizeof(buf));
        while (str_len(buf) > 4 && text_width(buf, FONT_UI_BOLD) > CARD_W - 80)
        {
            int n = str_len(buf);
            buf[n - 4] = '.';
            buf[n - 3] = '.';
            buf[n - 2] = '.';
            buf[n - 1] = 0;
        }
        text(x + 2, y + CARD_H + 10, buf, theme.text, FONT_UI_BOLD);

        if (it->wallpaper >= 0 && it->wallpaper == current_wallpaper())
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

/* Make sure the big version of the picture being viewed is loaded. */
static void load_big(void)
{
    if (viewing < 0 || big_for == viewing)
        return;

    mem_release(view_mark);
    big.pixels = 0;
    big_failed = 0;
    big_for = viewing;

    if (items[viewing].wallpaper < 0)
        big_failed = !pic_load(items[viewing].path, &big, 1600, 1000);
}

/* Where the big picture goes. */
static void viewer_box(int *x, int *y, int *w, int *h)
{
    struct item *it = &items[viewing];
    int iw = 16, ih = 9;

    if (it->wallpaper >= 0)
    {
        u32 size = image_size(it->wallpaper);
        iw = (int)(size & 0xFFFF);
        ih = (int)(size >> 16);
    }
    else if (big.pixels)
    {
        iw = big.w;
        ih = big.h;
    }

    int bw = WIDTH - 160, bh = HEIGHT - (it->wallpaper >= 0 ? 150 : 100);

    /* Small pictures stay their own size. */
    if (it->wallpaper < 0 && iw <= bw && ih <= bh)
    {
        *w = iw;
        *h = ih;
        *x = (WIDTH - iw) / 2;
        *y = 62 + (bh - ih) / 2;
        return;
    }

    fit(iw, ih, 80, 62, bw, bh, x, y, w, h);
}

static void draw_viewer(void)
{
    char buf[80], num[16];
    int x, y, w, h;
    struct item *it = &items[viewing];

    load_big();

    /* Dark backdrop, like a photo viewer. */
    fill(0, 0, WIDTH, HEIGHT, theme.light ? 0xEEF1F6 : 0x05070C, 255);

    /* Top bar: back, name, position. */
    int back_over = hover(16, 14, 130, 34);
    round_rect(16, 14, 130, 34, 10, theme.field, back_over ? 255 : 160);
    chevron(34, 31, 1, theme.text);
    text(48, 14 + (34 - font_height(FONT_UI)) / 2, "All Photos", theme.text, FONT_UI);

    str_copy(buf, it->name, sizeof(buf));
    while (str_len(buf) > 4 && text_width(buf, FONT_TITLE) > WIDTH - 380)
    {
        int n = str_len(buf);
        buf[n - 4] = '.'; buf[n - 3] = '.'; buf[n - 2] = '.'; buf[n - 1] = 0;
    }
    text_centered(WIDTH / 2, 18, buf, theme.text, FONT_TITLE);

    str_number(num, viewing + 1);
    str_copy(buf, num, sizeof(buf));
    str_append(buf, " of ", sizeof(buf));
    str_number(num, count);
    str_append(buf, num, sizeof(buf));
    text_right(WIDTH - 24, 22, buf, theme.text_dim, FONT_UI);

    viewer_box(&x, &y, &w, &h);

    if (it->wallpaper >= 0)
    {
        round_rect(x - 2, y + 4, w + 4, h + 4, 8, 0x000000, 60);
        image_draw(it->wallpaper, x, y, w, h, 0);
    }
    else if (big.pixels)
    {
        round_rect(x - 2, y + 4, w + 4, h + 4, 8, 0x000000, 60);
        /* A checkerboard behind see-through pictures. */
        for (int cy = y; cy < y + h; cy += 16)
            for (int cx = x; cx < x + w; cx += 16)
                fill(cx, cy, cx + 16 > x + w ? x + w - cx : 16, cy + 16 > y + h ? y + h - cy : 16,
                     ((cx - x) / 16 + (cy - y) / 16) % 2 ? 0xC8CCD2 : 0xF2F3F5, 255);
        picture(big.pixels, big.w, big.h, x, y, w, h);
    }
    else
        text_centered(WIDTH / 2, HEIGHT / 2 - 10,
                      big_failed ? "This picture can't be opened (it may be damaged or too big)"
                                 : "Loading...", theme.text_dim, FONT_UI);

    /* Previous / next. */
    int mid = 62 + (HEIGHT - 150) / 2;
    if (count > 1)
    {
        round_rect(18, mid - 26, 52, 52, 26, theme.field, hover(18, mid - 26, 52, 52) ? 255 : 170);
        chevron(44, mid, 1, theme.text);
        round_rect(WIDTH - 70, mid - 26, 52, 52, 26, theme.field, hover(WIDTH - 70, mid - 26, 52, 52) ? 255 : 170);
        chevron(WIDTH - 44, mid, -1, theme.text);
    }

    if (it->wallpaper >= 0)
    {
        /* Set as wallpaper. */
        int is_wall = it->wallpaper == current_wallpaper();
        int bx = WIDTH / 2 - 110, by = HEIGHT - 66;

        button(bx, by, 220, 42, is_wall ? "Your wallpaper" : "Set as wallpaper",
               is_wall ? theme.divider : theme.accent, is_wall ? theme.text_dim : 0xFFFFFF,
               !is_wall && hover(bx, by, 220, 42));
    }
    else
    {
        /* Where it is and how big. */
        str_copy(buf, it->path, sizeof(buf));
        if (big.pixels)
        {
            int size = file_info(it->path);
            str_append(buf, "   ", sizeof(buf));
            str_number(num, big_for == viewing && big.pixels ? big.w : 0);
            str_append(buf, num, sizeof(buf));
            str_append(buf, " x ", sizeof(buf));
            str_number(num, big.h);
            str_append(buf, num, sizeof(buf));
            str_append(buf, "   ", sizeof(buf));
            str_number(num, (size + 1023) / 1024);
            str_append(buf, num, sizeof(buf));
            str_append(buf, " KB", sizeof(buf));
        }
        text_centered(WIDTH / 2, HEIGHT - 30, buf, theme.text_dim, FONT_SMALL);
    }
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


/* ---------- events ---------- */

static void open_item(int i)
{
    view_mark = mem_mark();     /* everything after this is the big picture */
    big_for = -1;
    viewing = i;
}

static void close_viewer(void)
{
    mem_release(view_mark);
    big.pixels = 0;
    big_for = -1;
    viewing = -1;
    set_timer(2);               /* carry on loading thumbnails */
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
                open_item(i);
                return;
            }
        }
        return;
    }

    int mid = 62 + (HEIGHT - 150) / 2;

    if (inside(x, y, 16, 14, 130, 34))
        close_viewer();
    else if (count > 1 && inside(x, y, 18, mid - 26, 52, 52))
        step(-1);
    else if (count > 1 && inside(x, y, WIDTH - 70, mid - 26, 52, 52))
        step(1);
    else if (items[viewing].wallpaper >= 0 && inside(x, y, WIDTH / 2 - 110, HEIGHT - 66, 220, 42) &&
             items[viewing].wallpaper != current_wallpaper())
    {
        /* Show the button pressed while the wallpaper loads. */
        button(WIDTH / 2 - 110, HEIGHT - 66, 220, 42, "Setting...", theme.divider, theme.text_dim, 0);
        present();
        set_wallpaper(items[viewing].wallpaper);
    }
}

int main(void)
{
    char opened[PATH_MAX];

    window(WIDTH, HEIGHT, "Photos");
    get_theme(&theme);

    if (get_arg(opened, sizeof(opened)) <= 0 || !pic_name(opened))
        opened[0] = 0;
    find_pictures(opened);

    /* Opened with a picture: show it straight away. */
    if (opened[0])
        for (int i = 0; i < count; i++)
            if (str_eq(items[i].path, opened))
                open_item(i);

    draw();
    set_timer(2);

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
            /* Thumbnails, one at a time, so the window stays responsive. */
            if (load_next_thumb())
                draw();
            else
                set_timer(0);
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
                else if (e.key == 27 || e.key == '\b') close_viewer();
                else break;
                draw();
            }
            else if (e.key == '\n' && count)
            {
                open_item(0);
                draw();
            }
            break;
        }
    }
}
