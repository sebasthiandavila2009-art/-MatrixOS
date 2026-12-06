/*
 * MatrixOS Notes
 *
 * Your notes live as text files in /Documents/Notes. The list on the
 * left shows them (by their first line); the right side edits the one
 * you picked, and saves by itself a moment after you stop typing.
 *
 * Opened with a file (double-click a .txt in Files, or "open" in the
 * Terminal), Notes edits that file too.
 */
#include "matrix.h"

APP("Notes", APP_ICON_NOTES);

#define WIDTH     860
#define HEIGHT    540
#define SIDE_W    250
#define ROW_H     58
#define BAR_H     52
#define MAX_ITEMS 200
#define TEXT_MAX  (256 * 1024)
#define FOLDER    "/Documents/Notes"

struct note
{
    char path[160];
    char title[64];
    char preview[80];
};

static struct app_theme theme;
static struct note notes[MAX_ITEMS];
static int count = 0;
static int current = -1;
static int list_scroll = 0;
static int mouse_x = -1, mouse_y = -1, pressed = 0;
static int unsaved = 0;
static int confirm_delete = 0;
static char extra[160];                 /* a file we were opened with */

static char text_buf[TEXT_MAX + 1];
static int line_buf[TEXT_MAX + 2];
static struct textedit ed;


/* ---------- the list ---------- */

static int ends_with(const char *s, const char *end)
{
    int n = str_len(s), k = str_len(end);
    return n >= k && str_eq(s + n - k, end);
}

/* First line as the title, the next bit as a preview. */
static void describe(struct note *n, const char *data, int length)
{
    int i = 0, t = 0, p = 0;

    while (i < length && (data[i] == '\n' || data[i] == ' '))
        i++;
    while (i < length && data[i] != '\n' && t < 40)
        n->title[t++] = data[i++];
    n->title[t] = 0;

    while (i < length && data[i] != '\n')
        i++;
    while (i < length && p < 60)
    {
        char c = data[i++];
        if (c == '\n')
        {
            if (p && n->preview[p - 1] != ' ')
                n->preview[p++] = ' ';
            continue;
        }
        n->preview[p++] = c;
    }
    n->preview[p] = 0;

    if (!t)
        str_copy(n->title, "New note", sizeof(n->title));
}

static void load_list(void)
{
    char name[64];
    static char head[400];

    count = 0;

    if (extra[0])
    {
        str_copy(notes[0].path, extra, sizeof(notes[0].path));
        int n = file_read(extra, head, sizeof(head));
        describe(&notes[0], head, n > 0 ? n : 0);
        count = 1;
    }

    for (int i = 0; count < MAX_ITEMS; i++)
    {
        int kind = file_list(FOLDER, i, name);

        if (kind == 0)
            break;
        if (kind != 1 || !ends_with(name, ".txt"))
            continue;

        struct note *n = &notes[count];
        str_copy(n->path, FOLDER "/", sizeof(n->path));
        str_append(n->path, name, sizeof(n->path));

        if (extra[0] && str_eq(n->path, extra))
            continue;

        int len = file_read(n->path, head, sizeof(head));
        describe(n, head, len > 0 ? len : 0);
        count++;
    }
}

static void save(void)
{
    if (current < 0 || !unsaved)
        return;

    file_write(notes[current].path, ed.text, ed.length);
    describe(&notes[current], ed.text, ed.length);
    unsaved = 0;
}

static void open_note(int i)
{
    static char data[TEXT_MAX + 1];

    save();
    current = i;
    confirm_delete = 0;

    if (i < 0)
        return;

    int n = file_read(notes[i].path, data, TEXT_MAX);
    te_set(&ed, data, n > 0 ? n : 0);
}

static void new_note(void)
{
    char path[160], num[8];

    save();

    for (int k = 1; k < 1000; k++)
    {
        str_copy(path, FOLDER "/Note ", sizeof(path));
        str_number(num, k);
        str_append(path, num, sizeof(path));
        str_append(path, ".txt", sizeof(path));

        if (file_info(path) == -1)
            break;
    }

    if (file_write(path, "", 0) != 0)
        return;

    load_list();

    for (int i = 0; i < count; i++)
        if (str_eq(notes[i].path, path))
            open_note(i);
}

static void delete_current(void)
{
    if (current < 0)
        return;

    unsaved = 0;

    if (extra[0] && current == 0)
        extra[0] = 0;                   /* just stop showing it */
    else
        file_delete(notes[current].path);

    load_list();
    current = -1;
    open_note(count ? 0 : -1);
}


/* ---------- drawing ---------- */

static int hover(int x, int y, int w, int h)
{
    return inside(mouse_x, mouse_y, x, y, w, h);
}

static void draw_trash(int x, int y, u32 c)
{
    fill(x, y + 3, 14, 2, c, 255);
    fill(x + 5, y, 4, 2, c, 255);
    line(x + 2, y + 6, x + 3, y + 16, 2, c, 255);
    line(x + 12, y + 6, x + 11, y + 16, 2, c, 255);
    fill(x + 3, y + 16, 9, 2, c, 255);
}

static void draw(void)
{
    fill(0, 0, WIDTH, HEIGHT, theme.window, 255);

    /* Sidebar. */
    u32 side = theme.light ? 0xF1F3F7 : mix(theme.window, 0x000000, 50);

    fill(0, 0, SIDE_W, HEIGHT, side, 255);
    fill(SIDE_W, 0, 1, HEIGHT, theme.divider, 255);

    int list_y = 70;

    for (int i = 0; i < count; i++)
    {
        int y = list_y + i * ROW_H - list_scroll;

        if (y + ROW_H < list_y || y > HEIGHT)
            continue;

        if (i == current)
            round_rect(10, y + 2, SIDE_W - 20, ROW_H - 4, 10, theme.accent, theme.light ? 45 : 70);
        else if (hover(10, y + 2, SIDE_W - 20, ROW_H - 4))
            round_rect(10, y + 2, SIDE_W - 20, ROW_H - 4, 10, theme.hover, 40);

        char title[44], preview[44];
        str_copy(title, notes[i].title, 26);
        str_copy(preview, notes[i].preview[0] ? notes[i].preview : (extra[0] && i == 0 ? notes[i].path : "No more text"), 30);

        text(24, y + 10, title, theme.text, FONT_UI_BOLD);
        text(24, y + 12 + font_height(FONT_UI_BOLD), preview, theme.text_dim, FONT_SMALL);
    }

    /* Sidebar header on top of the list. */
    fill(0, 0, SIDE_W, list_y - 4, side, 255);
    text(24, 22, "Notes", theme.text, FONT_TITLE);
    button(SIDE_W - 88, 20, 68, 32, "+ New", theme.accent, 0xFFFFFF, hover(SIDE_W - 88, 20, 68, 32));

    /* Editor. */
    int ex = SIDE_W + 1, ew = WIDTH - SIDE_W - 1;

    if (current < 0)
    {
        text_centered(ex + ew / 2, HEIGHT / 2 - 20, "No notes yet", theme.text_dim, FONT_TITLE);
        text_centered(ex + ew / 2, HEIGHT / 2 + 14, "Press + New to write one", theme.text_faint, FONT_UI);
        present();
        return;
    }

    fill(ex, BAR_H - 1, ew, 1, theme.divider, 255);

    char name[64];
    const char *p = notes[current].path, *slash = p;
    for (; *p; p++)
        if (*p == '/')
            slash = p + 1;
    str_copy(name, slash, sizeof(name));
    text(ex + 20, (BAR_H - font_height(FONT_UI_BOLD)) / 2, name, theme.text_dim, FONT_UI_BOLD);

    text_right(WIDTH - 70, (BAR_H - font_height(FONT_SMALL)) / 2, unsaved ? "Editing..." : "Saved",
               unsaved ? theme.text_faint : 0x2FB463, FONT_SMALL);

    if (confirm_delete)
        button(WIDTH - 130, 10, 116, 32, "Delete it?", 0xE5484D, 0xFFFFFF, hover(WIDTH - 130, 10, 116, 32));
    else
    {
        if (hover(WIDTH - 50, 10, 36, 32))
            round_rect(WIDTH - 50, 10, 36, 32, 9, theme.hover, 60);
        draw_trash(WIDTH - 39, 17, theme.text_dim);
    }

    te_draw(&ed, ex, BAR_H, ew, HEIGHT - BAR_H, 1, &theme);

    if (!ed.length)
        text(ex + 24, BAR_H + 14, "Start typing... (the first line becomes the title)", theme.text_faint, FONT_UI);

    present();
}


/* ---------- events ---------- */

static void click(int x, int y)
{
    int list_y = 70;

    if (inside(x, y, SIDE_W - 88, 20, 68, 32))
    {
        new_note();
        return;
    }

    if (x < SIDE_W && y >= list_y)
    {
        int i = (y - list_y + list_scroll) / ROW_H;
        if (i >= 0 && i < count && i != current)
            open_note(i);
        return;
    }

    if (current < 0)
        return;

    if (confirm_delete && inside(x, y, WIDTH - 130, 10, 116, 32))
    {
        delete_current();
        return;
    }

    if (!confirm_delete && inside(x, y, WIDTH - 50, 10, 36, 32))
    {
        confirm_delete = 1;
        return;
    }

    confirm_delete = 0;

    if (x > SIDE_W && y > BAR_H)
    {
        te_press(&ed, x, y);
        pressed = 1;
    }
}

static void changed(void)
{
    unsaved = 1;
    set_timer(80);                      /* save after a short pause */
}

int main(void)
{
    window(WIDTH, HEIGHT, "Notes");
    get_theme(&theme);
    te_init(&ed, text_buf, TEXT_MAX, line_buf);

    folder_create(FOLDER);

    /* Opened with a file? One in the Notes folder is just picked;
       one from anywhere else is added to the top of the list. */
    char wanted[160];

    if (get_arg(extra, sizeof(extra)) <= 0)
        extra[0] = 0;

    str_copy(wanted, extra, sizeof(wanted));

    int in_folder = 1;
    for (int i = 0; FOLDER[i]; i++)
        if (extra[i] != FOLDER[i])
            in_folder = 0;
    if (in_folder && extra[str_len(FOLDER)] == '/')
        extra[0] = 0;

    load_list();

    if (!count)
        new_note();
    else
    {
        int pick = 0;
        for (int i = 0; i < count; i++)
            if (wanted[0] && str_eq(notes[i].path, wanted))
                pick = i;
        open_note(pick);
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

        case EVENT_APP_MOUSE_MOVE:
            mouse_x = e.x;
            mouse_y = e.y;
            if (pressed)
                te_drag(&ed, e.x, e.y);
            draw();
            break;

        case EVENT_APP_MOUSE_DOWN:
            mouse_x = e.x;
            mouse_y = e.y;
            click(e.x, e.y);
            draw();
            break;

        case EVENT_APP_MOUSE_UP:
            pressed = 0;
            te_release(&ed);
            break;

        case EVENT_APP_WHEEL:
            if (mouse_x < SIDE_W)
            {
                int max = count * ROW_H - (HEIGHT - 70);
                list_scroll += e.wheel * 40;
                if (list_scroll > max) list_scroll = max;
                if (list_scroll < 0) list_scroll = 0;
            }
            else
                te_wheel(&ed, e.wheel);
            draw();
            break;

        case EVENT_APP_TIMER:
            set_timer(0);
            save();
            draw();
            break;

        case EVENT_APP_KEY:
            if (current < 0)
                break;
            if (e.key == KEY_SAVE)
            {
                save();
                set_timer(0);
            }
            else if (te_key(&ed, e.key))
                changed();
            draw();
            break;
        }
    }
}
