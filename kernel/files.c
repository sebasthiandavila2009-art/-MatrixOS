/*
 * MatrixOS Files app
 *
 *   toolbar   back / forward, where you are, grid / list / columns, share,
 *             new (+), search
 *   sidebar   Favorites (Home, Recents, Favorites, This PC, Downloads,
 *             Pictures, Music, Videos), Locations (Trash), storage card
 *   middle    big folders, a list with columns, or columns of folders
 *   right     the selected item: Open, Share, Move, More, and its details
 *
 *   click        select          double-click / Enter   open
 *   Ctrl+C / X / V   copy, cut, paste      Delete   to the Trash
 *   Backspace        go up                 wheel    scroll
 *
 * Deleting moves things to /Trash; deleting them there removes them for good.
 * Favorites and Recents are lists of paths in /System.
 */
#include "../include/ui.h"

#define EDIT_MAX     65535                  /* bigger files open read-only */
#define DOUBLE_CLICK (TIMER_HZ / 2)
#define MAX_ENTRIES  256

#define TOOL_H   60
#define SIDE_W   214
#define INFO_W   258
#define TILE_W   132
#define TILE_H   150
#define ROW_H    40
#define COL_W    210

enum { VIEW_GRID, VIEW_LIST, VIEW_COLUMNS };
enum { PLACE_FOLDER, PLACE_RECENTS, PLACE_FAVORITES, PLACE_SEARCH };
enum { MENU_NONE, MENU_NEW, MENU_MORE, MENU_PLACES, MENU_SORT };
enum { SORT_NAME, SORT_KIND, SORT_SIZE };

/* Line icons, drawn at any size. */
enum { G_NONE, G_HOME, G_CLOCK, G_STAR, G_PC, G_DOWN, G_IMAGE, G_NOTE, G_PLAY, G_TRASH,
       G_DOC, G_BRIEF, G_CAP, G_BRUSH, G_PERSON, G_GEAR, G_SEARCH, G_GRID, G_LIST, G_COLS,
       G_SHARE, G_PLUS, G_LEFT, G_RIGHT, G_CHEVRON, G_OPEN, G_MOVE, G_MORE, G_FOLDER,
       G_DRIVE, G_PIN, G_LAPTOP, G_LAYERS, G_SHIRT, G_CODE, G_SORT };

static int current_dir = FS_ROOT;
static int place = PLACE_FOLDER;
static int view = VIEW_GRID;
static int sort_by = SORT_NAME;
static int entries[MAX_ENTRIES];
static int entry_count = 0;
static int selected = -1;
static int scroll = 0;                      /* pixels */

static int back_stack[32], back_count = 0;
static int forward_stack[32], forward_count = 0;

static int viewing = -1;                    /* file open in the editor */
static struct editor ed;

static int renaming = 0;
static struct text_field rename_field = { 0, 0, "", FS_NAME_MAX - 1, 0, 0, 0, 0, 0, 0, 0 };
static struct text_field search_field = { 0, "Search Files...", "", 60, 0, 0, 0, 0, 0, 0, 0 };
static int search_focus = 0;

static int confirm_delete = 0;
static unsigned int confirm_since = 0;

static int menu = MENU_NONE, menu_x, menu_y;

static int clip_entry = -1, clip_cut = 0;   /* Copy / Cut, then Paste */

static int last_click_entry = -1;
static unsigned int last_click_time = 0;

static const char *status = 0;
static int status_good = 0;

/* What the details panel shows (worked out once per selection). */
static int info_for = -2, info_items = 0;
static unsigned int info_bytes = 0;


/* ========================================
 * Colours (they follow Blue / Dark / Light)
 * ======================================== */

static color_t c_side(void)    { return theme.light ? 0xE9EEF5 : 0x07102A; }
static color_t c_main(void)    { return theme.light ? 0xF7F9FC : 0x050C22; }
static color_t c_bar(void)     { return theme.light ? 0xEEF2F8 : 0x0A1532; }
static color_t c_pill(void)    { return theme.light ? 0xFFFFFF : 0x111E42; }
static color_t c_edge(void)    { return theme.light ? 0xC9D2E0 : 0x22325E; }
static color_t c_line(void)    { return theme.light ? 0xD7DEE9 : 0x16244A; }


/* ========================================
 * Small helpers
 * ======================================== */

static int name_has(const char *name, const char *word)
{
    int n = str_len(name), k = str_len(word);

    for (int i = 0; i + k <= n; i++)
    {
        int j = 0;
        while (j < k)
        {
            char a = name[i + j], b = word[j];
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b)
                break;
            j++;
        }
        if (j == k)
            return 1;
    }
    return 0;
}

static const char *extension(const char *name)
{
    const char *dot = 0;

    for (const char *p = name; *p; p++)
        if (*p == '.')
            dot = p;
    return dot && dot != name ? dot + 1 : "";
}

static void size_text(char *out, unsigned int bytes)
{
    char num[12];
    unsigned int whole, tenth;
    const char *unit;

    if (bytes < 1024)
    {
        str_number(out, bytes);
        str_append(out, bytes == 1 ? " byte" : " bytes", 24);
        return;
    }
    if (bytes < 1024 * 1024)
    {
        whole = bytes / 1024; tenth = bytes % 1024 * 10 / 1024; unit = " KB";
    }
    else
    {
        whole = bytes / (1024 * 1024); tenth = bytes % (1024 * 1024) / (1024 * 1024 / 10); unit = " MB";
    }

    str_number(out, whole);
    if (whole < 100)
    {
        str_append(out, ".", 24);
        str_number(num, tenth);
        str_append(out, num, 24);
    }
    str_append(out, unit, 24);
}

static int count_items(int dir)
{
    int all[MAX_ENTRIES];
    return matrixfs_list(dir, all, MAX_ENTRIES);
}

static unsigned int folder_bytes(int dir, int depth)
{
    int all[MAX_ENTRIES];
    int n = matrixfs_list(dir, all, MAX_ENTRIES);
    unsigned int total = 0;

    for (int i = 0; i < n; i++)
        total += matrixfs_is_directory(all[i])
                     ? (depth < 8 ? folder_bytes(all[i], depth + 1) : 0)
                     : (unsigned int)matrixfs_size(all[i]);
    return total;
}

static const char *kind_of(int entry)
{
    if (matrixfs_is_directory(entry))
        return "Folder";

    static const struct { const char *ext, *kind; } kinds[] = {
        { "txt", "Text document" }, { "md", "Text document" }, { "html", "Web page" },
        { "htm", "Web page" }, { "png", "PNG image" }, { "jpg", "JPEG image" },
        { "jpeg", "JPEG image" }, { "bmp", "BMP image" }, { "gif", "GIF image" },
        { "mp3", "MP3 audio" }, { "wav", "WAV audio" }, { "mpg", "MPEG video" },
        { "mpeg", "MPEG video" }, { "mp4", "MP4 video" }, { "m4v", "MP4 video" },
        { "app", "Application" }, { "css", "Style sheet" }, { "js", "JavaScript" },
    };
    const char *ext = extension(matrixfs_name(entry));

    for (unsigned int i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++)
        if (str_eq_nocase(ext, kinds[i].ext))
            return kinds[i].kind;
    return "Document";
}

/* A picture for a folder, from its name. */
static int folder_glyph(int entry)
{
    static const struct { const char *word; int glyph; } kinds[] = {
        { "document", G_DOC }, { "download", G_DOWN }, { "picture", G_IMAGE },
        { "photo", G_IMAGE }, { "wallpaper", G_IMAGE }, { "screenshot", G_IMAGE },
        { "music", G_NOTE }, { "sound", G_NOTE }, { "video", G_PLAY }, { "movie", G_PLAY },
        { "media", G_PLAY }, { "system", G_GEAR }, { "project", G_BRIEF }, { "job", G_BRIEF },
        { "school", G_CAP }, { "class", G_CAP }, { "homework", G_CAP }, { "work", G_LAPTOP },
        { "design", G_BRUSH }, { "art", G_BRUSH }, { "personal", G_PERSON }, { "me", G_PERSON },
        { "trash", G_TRASH }, { "holding", G_LAYERS }, { "brand", G_SHIRT }, { "code", G_CODE },
        { "app", G_LAYERS }, { "desktop", G_PC },
    };
    const char *name = matrixfs_name(entry);

    for (unsigned int i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++)
        if (str_len(kinds[i].word) <= 2 ? str_eq_nocase(name, kinds[i].word) : name_has(name, kinds[i].word))
            return kinds[i].glyph;
    return G_NONE;
}

static int trash_folder(int make)
{
    int t = matrixfs_find(FS_ROOT, "Trash");

    if (t < 0 && make)
        t = matrixfs_create_directory(FS_ROOT, "Trash");
    return t;
}

static int in_trash(int entry)
{
    int t = trash_folder(0);

    for (int i = entry; t >= 0 && i > 0 && i != FS_ROOT; i = matrixfs_parent(i))
        if (matrixfs_parent(i) == t)
            return 1;
    return 0;
}

static int find_root_folder(const char *name, int make)
{
    int f = matrixfs_find(FS_ROOT, name);

    if (f < 0 && make)
        f = matrixfs_create_directory(FS_ROOT, name);
    return f;
}


/* ========================================
 * Lists of paths: /System/Favorites.txt, /System/Recents.txt
 * ======================================== */

static int list_file(const char *name, int make)
{
    int system = matrixfs_find(FS_ROOT, "System");
    int f;

    if (system < 0)
        return -1;
    f = matrixfs_find(system, name);
    if (f < 0 && make)
        f = matrixfs_create_file(system, name, "");
    return f;
}

/* Calls back with each path that still exists. */
static int list_read(const char *name, int *out, int max)
{
    int f = list_file(name, 0), n = 0;
    const char *text;
    char line[256];

    if (f < 0 || !(text = matrixfs_read(f)))
        return 0;

    while (*text && n < max)
    {
        int k = 0;
        while (*text && *text != '\n')
        {
            if (k < 255)
                line[k++] = *text;
            text++;
        }
        line[k] = 0;
        if (*text)
            text++;

        int e = k ? matrixfs_resolve(FS_ROOT, line) : -1;
        int dup = 0;
        for (int i = 0; i < n; i++)
            dup |= out[i] == e;
        if (e > 0 && !dup)
            out[n++] = e;
    }
    return n;
}

static void list_write(const char *name, const int *items, int n)
{
    static char text[4096];
    char path[256];
    int f = list_file(name, 1);

    if (f < 0)
        return;
    text[0] = 0;
    for (int i = 0; i < n; i++)
    {
        matrixfs_path(items[i], path, sizeof(path));
        if (str_len(text) + str_len(path) + 2 >= (int)sizeof(text))
            break;
        str_append(text, path, sizeof(text));
        str_append(text, "\n", sizeof(text));
    }
    matrixfs_write(f, text);
}

static int is_favorite(int entry)
{
    int fav[64];
    int n = list_read("Favorites.txt", fav, 64);

    for (int i = 0; i < n; i++)
        if (fav[i] == entry)
            return 1;
    return 0;
}

static void toggle_favorite(int entry)
{
    int fav[64], out[64], k = 0, found = 0;
    int n = list_read("Favorites.txt", fav, 64);

    for (int i = 0; i < n; i++)
    {
        if (fav[i] == entry)
            found = 1;
        else
            out[k++] = fav[i];
    }
    if (!found && k < 64)
        out[k++] = entry;
    list_write("Favorites.txt", out, k);
}

static void remember_recent(int entry)
{
    int rec[24], out[24], k = 0;
    int n = list_read("Recents.txt", rec, 24);

    out[k++] = entry;
    for (int i = 0; i < n && k < 20; i++)
        if (rec[i] != entry)
            out[k++] = rec[i];
    list_write("Recents.txt", out, k);
}


/* ========================================
 * What's shown
 * ======================================== */

static int compare(int a, int b)
{
    int da = matrixfs_is_directory(a), db = matrixfs_is_directory(b);

    if (da != db)
        return db - da;                     /* folders first */

    if (sort_by == SORT_SIZE && !da)
    {
        int sa = matrixfs_size(a), sb = matrixfs_size(b);
        if (sa != sb)
            return sa < sb ? 1 : -1;        /* biggest first */
    }
    if (sort_by == SORT_KIND && !da)
    {
        const char *ka = extension(matrixfs_name(a)), *kb = extension(matrixfs_name(b));
        for (int i = 0; ; i++)
        {
            char x = ka[i], y = kb[i];
            if (x >= 'A' && x <= 'Z') x += 32;
            if (y >= 'A' && y <= 'Z') y += 32;
            if (x != y) return x - y;
            if (!x) break;
        }
    }

    const char *na = matrixfs_name(a), *nb = matrixfs_name(b);
    for (int i = 0; ; i++)
    {
        char x = na[i], y = nb[i];
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return x - y;
        if (!x) return 0;
    }
}

static void sort_entries(int *list, int n)
{
    for (int i = 1; i < n; i++)
    {
        int v = list[i], j = i - 1;
        while (j >= 0 && compare(list[j], v) > 0)
        {
            list[j + 1] = list[j];
            j--;
        }
        list[j + 1] = v;
    }
}

static void search_in(int dir, int depth)
{
    int all[MAX_ENTRIES];
    int n = matrixfs_list(dir, all, MAX_ENTRIES);

    for (int i = 0; i < n && entry_count < MAX_ENTRIES; i++)
    {
        if (name_has(matrixfs_name(all[i]), search_field.text))
            entries[entry_count++] = all[i];
        if (matrixfs_is_directory(all[i]) && depth < 8)
            search_in(all[i], depth + 1);
    }
}

static void refresh(void)
{
    entry_count = 0;

    if (search_field.text[0])
        place = PLACE_SEARCH;
    else if (place == PLACE_SEARCH)
        place = PLACE_FOLDER;

    if (place == PLACE_SEARCH)
        search_in(current_dir, 0);
    else if (place == PLACE_RECENTS)
        entry_count = list_read("Recents.txt", entries, MAX_ENTRIES);
    else if (place == PLACE_FAVORITES)
        entry_count = list_read("Favorites.txt", entries, MAX_ENTRIES);
    else
    {
        if (!matrixfs_is_directory(current_dir))
            current_dir = FS_ROOT;
        entry_count = matrixfs_list(current_dir, entries, MAX_ENTRIES);
    }

    if (place != PLACE_RECENTS)
        sort_entries(entries, entry_count);

    int found = 0;
    for (int i = 0; i < entry_count; i++)
        found |= entries[i] == selected;
    if (!found)
        selected = -1;
}

static const char *place_title(void)
{
    switch (place)
    {
    case PLACE_RECENTS:   return "Recents";
    case PLACE_FAVORITES: return "Favorites";
    case PLACE_SEARCH:    return "Search results";
    }
    if (current_dir == FS_ROOT)
        return "This PC";
    return matrixfs_name(current_dir);
}


/* ========================================
 * Navigation
 * ======================================== */

static void reset_view(void)
{
    selected = -1;
    scroll = 0;
    renaming = 0;
    confirm_delete = 0;
    menu = MENU_NONE;
    status = 0;
}

static void go_to(int dir, int new_place)
{
    if ((dir == current_dir && new_place == place) || (new_place == PLACE_FOLDER && !matrixfs_is_directory(dir)))
        return;

    if (back_count == 32)
    {
        for (int i = 1; i < 32; i++)
            back_stack[i - 1] = back_stack[i];
        back_count--;
    }
    back_stack[back_count++] = place == PLACE_FOLDER ? current_dir : -1 - place;
    forward_count = 0;

    current_dir = dir;
    place = new_place;
    field_clear(&search_field);
    reset_view();
}

static void restore(int where)
{
    if (where < 0)
        place = -1 - where;
    else
    {
        place = PLACE_FOLDER;
        current_dir = matrixfs_is_directory(where) ? where : FS_ROOT;
    }
    field_clear(&search_field);
    reset_view();
}

static void go_back(void)
{
    if (back_count == 0)
        return;
    forward_stack[forward_count++] = place == PLACE_FOLDER ? current_dir : -1 - place;
    restore(back_stack[--back_count]);
}

static void go_forward(void)
{
    if (forward_count == 0)
        return;
    back_stack[back_count++] = place == PLACE_FOLDER ? current_dir : -1 - place;
    restore(forward_stack[--forward_count]);
}

static void go_up(void)
{
    if (place != PLACE_FOLDER)
        go_to(current_dir, PLACE_FOLDER);
    else if (current_dir != FS_ROOT)
        go_to(matrixfs_parent(current_dir), PLACE_FOLDER);
}

void files_reset(void)
{
    current_dir = FS_ROOT;
    place = PLACE_FOLDER;
    back_count = forward_count = 0;
    viewing = -1;
    field_clear(&search_field);
    search_focus = 0;
    reset_view();
}

void files_open_folder(int folder)
{
    files_reset();

    if (matrixfs_is_directory(folder))
        current_dir = folder;
}


/* ========================================
 * Layout
 * ======================================== */

struct layout
{
    int x, y, w, h;             /* content area (below the title bar) */
    int side_w, info_w;
    int mx, my, mw, mh;         /* the middle: items */
    int head_h;                 /* "This PC / 8 items" heading */
    int nav_x, loc_x, loc_w, view_x, share_x, plus_x, search_x, search_w;
};

static void get_layout(struct window *win, struct layout *l)
{
    l->x = win->x;
    l->y = win->y + TITLE_BAR;
    l->w = win->w;
    l->h = win->h - TITLE_BAR;
    l->side_w = win->w >= 760 ? SIDE_W : 0;
    l->info_w = win->w >= 1000 ? INFO_W : 0;

    l->nav_x = l->x + 14;
    l->loc_x = l->nav_x + 96;
    l->search_w = win->w >= 900 ? 230 : 150;
    l->search_x = l->x + l->w - 14 - l->search_w;
    l->plus_x = l->search_x - 16 - 40;
    l->share_x = l->plus_x - 42;
    l->view_x = l->share_x - 14 - 132;
    l->loc_w = l->view_x - 14 - l->loc_x;
    if (l->loc_w > 300) l->loc_w = 300;

    l->head_h = 86;
    l->mx = l->x + l->side_w;
    l->my = l->y + TOOL_H;
    l->mw = l->w - l->side_w - l->info_w;
    l->mh = l->h - TOOL_H;
}


/* ========================================
 * Drawing: icons
 * ======================================== */

static void ring(int cx, int cy, int r, int t, color_t c, int a)
{
    for (int i = 0; i < t; i++)
        gfx_round_outline(cx - r + i, cy - r + i, 2 * (r - i), 2 * (r - i), r - i, c, a);
}

static void box(int x, int y, int w, int h, int r, int t, color_t c, int a)
{
    for (int i = 0; i < t; i++)
        gfx_round_outline(x + i, y + i, w - 2 * i, h - 2 * i, r > i ? r - i : 0, c, a);
}

/* One line icon centred on (cx, cy), about s pixels across. */
static void glyph(int kind, int cx, int cy, int s, color_t c, int a)
{
    int t = s >= 40 ? s / 16 : 2;           /* stroke */
    int h = s / 2;
    int x0 = cx - h, y0 = cy - h;

    switch (kind)
    {
    case G_HOME:
        gfx_line(x0 + s / 10, cy - s / 16, cx, y0 + s / 10, t, c, a);
        gfx_line(cx, y0 + s / 10, x0 + s - s / 10, cy - s / 16, t, c, a);
        box(x0 + s / 5, cy - s / 8, s * 3 / 5, s * 5 / 8, 2, t, c, a);
        break;
    case G_CLOCK:
        ring(cx, cy, h - 1, t, c, a);
        gfx_line(cx, cy, cx, cy - s / 4, t, c, a);
        gfx_line(cx, cy, cx + s / 5, cy + s / 8, t, c, a);
        break;
    case G_STAR:
    {
        static const int px[10] = { 0, 22, 95, 36, 59, 0, -59, -36, -95, -22 };
        static const int py[10] = { -100, -31, -31, 12, 81, 38, 81, 12, -31, -31 };
        for (int i = 0; i < 10; i++)
        {
            int j = (i + 1) % 10;
            gfx_line(cx + px[i] * h / 100, cy + 2 + py[i] * h / 100,
                     cx + px[j] * h / 100, cy + 2 + py[j] * h / 100, t, c, a);
        }
        break;
    }
    case G_PC:
        box(x0, y0 + s / 10, s, s * 6 / 10, 3, t, c, a);
        gfx_line(cx, y0 + s * 7 / 10, cx, y0 + s * 85 / 100, t, c, a);
        gfx_line(cx - s / 4, y0 + s * 88 / 100, cx + s / 4, y0 + s * 88 / 100, t, c, a);
        break;
    case G_LAPTOP:
        box(x0 + s / 8, y0 + s / 6, s * 3 / 4, s / 2, 3, t, c, a);
        gfx_line(x0, y0 + s * 3 / 4, x0 + s, y0 + s * 3 / 4, t + 1, c, a);
        break;
    case G_DOWN:
        gfx_line(cx, y0 + s / 10, cx, cy + s / 6, t, c, a);
        gfx_line(cx - s / 4, cy - s / 12, cx, cy + s / 6, t, c, a);
        gfx_line(cx + s / 4, cy - s / 12, cx, cy + s / 6, t, c, a);
        gfx_line(x0 + s / 8, y0 + s * 9 / 10, x0 + s * 7 / 8, y0 + s * 9 / 10, t, c, a);
        break;
    case G_IMAGE:
        box(x0, y0 + s / 8, s, s * 3 / 4, 3, t, c, a);
        gfx_circle(cx + s / 5, cy - s / 8, s / 12 + 1, c, a);
        gfx_line(x0 + s / 8, y0 + s * 3 / 4, cx - s / 10, cy, t, c, a);
        gfx_line(cx - s / 10, cy, cx + s / 6, y0 + s * 3 / 4, t, c, a);
        break;
    case G_NOTE:
        gfx_line(cx - s / 8, y0 + s * 3 / 4, cx - s / 8, y0 + s / 6, t, c, a);
        gfx_line(cx - s / 8, y0 + s / 6, cx + s / 3, y0 + s / 10, t, c, a);
        gfx_line(cx + s / 3, y0 + s / 10, cx + s / 3, y0 + s * 2 / 3, t, c, a);
        gfx_circle(cx - s / 4, y0 + s * 3 / 4, s / 7, c, a);
        gfx_circle(cx + s / 5, y0 + s * 2 / 3, s / 7, c, a);
        break;
    case G_PLAY:
        box(x0, y0 + s / 8, s, s * 3 / 4, s / 8, t, c, a);
        for (int i = 0; i < s / 3; i++)
            gfx_line(cx - s / 8 + i * 3 / 4, cy - s / 6 + i / 2, cx - s / 8 + i * 3 / 4, cy + s / 6 - i / 2, 1, c, a);
        break;
    case G_TRASH:
        gfx_line(x0 + s / 8, y0 + s / 4, x0 + s * 7 / 8, y0 + s / 4, t, c, a);
        gfx_line(cx - s / 8, y0 + s / 10, cx + s / 8, y0 + s / 10, t, c, a);
        box(x0 + s / 4, y0 + s / 4, s / 2, s * 2 / 3, 2, t, c, a);
        break;
    case G_DOC:
        box(x0 + s / 6, y0, s * 2 / 3, s, s / 10, t, c, a);
        for (int i = 0; i < 3; i++)
            gfx_line(x0 + s / 3, y0 + s / 3 + i * s / 6, x0 + s * 2 / 3, y0 + s / 3 + i * s / 6, t, c, a);
        break;
    case G_BRIEF:
        box(x0, y0 + s / 4, s, s * 2 / 3, s / 8, t, c, a);
        box(cx - s / 6, y0 + s / 10, s / 3, s / 6 + t, 2, t, c, a);
        gfx_line(x0, cy + s / 10, x0 + s, cy + s / 10, t, c, a);
        gfx_line(cx - s / 12, cy + s / 10, cx + s / 12, cy + s / 10, t + 2, c, a);
        break;
    case G_CAP:
        gfx_line(x0, cy - s / 8, cx, y0 + s / 8, t, c, a);
        gfx_line(cx, y0 + s / 8, x0 + s, cy - s / 8, t, c, a);
        gfx_line(x0, cy - s / 8, cx, cy + s / 8, t, c, a);
        gfx_line(cx, cy + s / 8, x0 + s, cy - s / 8, t, c, a);
        gfx_line(cx - s / 4, cy, cx - s / 4, cy + s / 4, t, c, a);
        gfx_line(cx + s / 4, cy, cx + s / 4, cy + s / 4, t, c, a);
        gfx_line(cx - s / 4, cy + s / 4, cx + s / 4, cy + s / 4, t, c, a);
        gfx_line(x0 + s * 9 / 10, cy - s / 8, x0 + s * 9 / 10, cy + s / 4, t, c, a);
        break;
    case G_BRUSH:
        gfx_line(x0 + s * 85 / 100, y0 + s / 8, cx - s / 12, cy + s / 12, t + 2, c, a);
        gfx_circle(cx - s / 5, cy + s / 5, s / 6, c, a);
        break;
    case G_PERSON:
        ring(cx, y0 + s / 3, s / 5, t, c, a);
        gfx_round_outline(x0 + s / 8, cy + s / 8, s * 3 / 4, s / 2, s / 4, c, a);
        for (int i = 1; i < t; i++)
            gfx_round_outline(x0 + s / 8 + i, cy + s / 8 + i, s * 3 / 4 - 2 * i, s / 2 - i, s / 4 - i, c, a);
        break;
    case G_GEAR:
        ring(cx, cy, s * 3 / 10, t, c, a);
        for (int i = 0; i < 8; i++)
        {
            static const int dx[8] = { 0, 70, 100, 70, 0, -70, -100, -70 };
            static const int dy[8] = { -100, -70, 0, 70, 100, 70, 0, -70 };
            gfx_line(cx + dx[i] * s * 3 / 1000, cy + dy[i] * s * 3 / 1000,
                     cx + dx[i] * h / 100, cy + dy[i] * h / 100, t + 1, c, a);
        }
        break;
    case G_SEARCH:
        ring(cx - s / 10, cy - s / 10, s / 3, t, c, a);
        gfx_line(cx + s / 6, cy + s / 6, cx + h - 1, cy + h - 1, t, c, a);
        break;
    case G_GRID:
        for (int i = 0; i < 4; i++)
            box(x0 + (i % 2) * s * 55 / 100, y0 + (i / 2) * s * 55 / 100, s * 45 / 100, s * 45 / 100, 2, t, c, a);
        break;
    case G_LIST:
        for (int i = 0; i < 3; i++)
        {
            gfx_circle(x0 + 2, y0 + s / 6 + i * s / 3, 2, c, a);
            gfx_line(x0 + s / 4, y0 + s / 6 + i * s / 3, x0 + s, y0 + s / 6 + i * s / 3, t, c, a);
        }
        break;
    case G_COLS:
        box(x0, y0 + s / 10, s, s * 8 / 10, 3, t, c, a);
        gfx_line(cx, y0 + s / 10, cx, y0 + s * 9 / 10, t, c, a);
        break;
    case G_SHARE:
        gfx_line(cx, y0, cx, cy + s / 8, t, c, a);
        gfx_line(cx - s / 5, y0 + s / 5, cx, y0, t, c, a);
        gfx_line(cx + s / 5, y0 + s / 5, cx, y0, t, c, a);
        gfx_line(x0 + s / 6, cy - s / 10, x0 + s / 6, y0 + s, t, c, a);
        gfx_line(x0 + s / 6, y0 + s, x0 + s * 5 / 6, y0 + s, t, c, a);
        gfx_line(x0 + s * 5 / 6, y0 + s, x0 + s * 5 / 6, cy - s / 10, t, c, a);
        break;
    case G_PLUS:
        gfx_line(cx, y0 + s / 8, cx, y0 + s * 7 / 8, t, c, a);
        gfx_line(x0 + s / 8, cy, x0 + s * 7 / 8, cy, t, c, a);
        break;
    case G_LEFT:
        gfx_line(x0 + s / 8, cy, x0 + s * 7 / 8, cy, t, c, a);
        gfx_line(x0 + s / 8, cy, cx - s / 8, cy - s * 3 / 8, t, c, a);
        gfx_line(x0 + s / 8, cy, cx - s / 8, cy + s * 3 / 8, t, c, a);
        break;
    case G_RIGHT:
        gfx_line(x0 + s / 8, cy, x0 + s * 7 / 8, cy, t, c, a);
        gfx_line(x0 + s * 7 / 8, cy, cx + s / 8, cy - s * 3 / 8, t, c, a);
        gfx_line(x0 + s * 7 / 8, cy, cx + s / 8, cy + s * 3 / 8, t, c, a);
        break;
    case G_CHEVRON:
        gfx_line(cx - s / 3, cy - s / 6, cx, cy + s / 6, t, c, a);
        gfx_line(cx, cy + s / 6, cx + s / 3, cy - s / 6, t, c, a);
        break;
    case G_OPEN:
        box(x0, y0 + s / 6, s * 5 / 6, s * 5 / 6, 3, t, c, a);
        gfx_line(cx, cy, x0 + s, y0, t, c, a);
        gfx_line(x0 + s * 6 / 10, y0, x0 + s, y0, t, c, a);
        gfx_line(x0 + s, y0, x0 + s, y0 + s * 4 / 10, t, c, a);
        break;
    case G_FOLDER:
    case G_MOVE:
        box(x0, y0 + s / 5, s, s * 7 / 10, 3, t, c, a);
        gfx_line(x0 + 2, y0 + s / 5, x0 + s * 4 / 10, y0 + s / 5, t + 1, c, a);
        gfx_line(x0, y0 + s * 35 / 100, x0 + s, y0 + s * 35 / 100, t, c, a);
        if (kind == G_MOVE)
        {
            gfx_line(cx - s / 6, cy + s / 6, cx + s / 4, cy + s / 6, t, c, a);
            gfx_line(cx + s / 4, cy + s / 6, cx + s / 10, cy + s / 20, t, c, a);
        }
        break;
    case G_MORE:
        for (int i = -1; i <= 1; i++)
            gfx_circle(cx + i * s / 3, cy, s / 10 + 1, c, a);
        break;
    case G_DRIVE:
        box(x0, cy - s / 5, s, s * 2 / 5, 3, t, c, a);
        gfx_circle(x0 + s * 3 / 4, cy, 2, c, a);
        break;
    case G_PIN:
        ring(cx, cy - s / 6, s / 4, t, c, a);
        gfx_line(cx - s / 4, cy - s / 8, cx, y0 + s, t, c, a);
        gfx_line(cx + s / 4, cy - s / 8, cx, y0 + s, t, c, a);
        break;
    case G_LAYERS:
        for (int i = 0; i < 3; i++)
        {
            int yy = y0 + s / 5 + i * s / 4;
            gfx_line(x0, yy, cx, yy - s / 6, t, c, a);
            gfx_line(cx, yy - s / 6, x0 + s, yy, t, c, a);
            gfx_line(x0, yy, cx, yy + s / 6, t, c, a);
            gfx_line(cx, yy + s / 6, x0 + s, yy, t, c, a);
        }
        break;
    case G_SHIRT:
        gfx_line(x0 + s / 4, y0 + s / 8, x0, y0 + s / 3, t, c, a);
        gfx_line(x0, y0 + s / 3, x0 + s / 6, y0 + s / 2, t, c, a);
        gfx_line(x0 + s * 3 / 4, y0 + s / 8, x0 + s, y0 + s / 3, t, c, a);
        gfx_line(x0 + s, y0 + s / 3, x0 + s * 5 / 6, y0 + s / 2, t, c, a);
        box(x0 + s / 4, y0 + s / 8, s / 2, s * 7 / 8, 3, t, c, a);
        break;
    case G_CODE:
        gfx_line(x0 + s / 3, cy - s / 4, x0 + s / 12, cy, t, c, a);
        gfx_line(x0 + s / 12, cy, x0 + s / 3, cy + s / 4, t, c, a);
        gfx_line(x0 + s * 2 / 3, cy - s / 4, x0 + s * 11 / 12, cy, t, c, a);
        gfx_line(x0 + s * 11 / 12, cy, x0 + s * 2 / 3, cy + s / 4, t, c, a);
        break;
    case G_SORT:
        gfx_line(x0 + s / 4, y0 + s / 8, x0 + s / 4, y0 + s * 7 / 8, t, c, a);
        gfx_line(x0 + s / 4, y0 + s / 8, x0 + s / 12, y0 + s / 3, t, c, a);
        gfx_line(x0 + s * 3 / 4, y0 + s / 8, x0 + s * 3 / 4, y0 + s * 7 / 8, t, c, a);
        gfx_line(x0 + s * 3 / 4, y0 + s * 7 / 8, x0 + s * 11 / 12, y0 + s * 2 / 3, t, c, a);
        break;
    }
}

/* The big blue folder: a back with a tab, a lighter front, a picture on it. */
static void draw_folder(int x, int y, int w, int h, int kind, int dim)
{
    int r = w / 9, tab_w = w * 4 / 10, tab_h = h / 7;
    int a = dim ? 120 : 255;

    gfx_round_rect(x + 2, y + h - h / 6, w - 4, h / 6 + 3, r, 0x000000, theme.light ? 24 : 70);
    gfx_round_rect(x, y, tab_w, tab_h * 2, r / 2 + 2, 0x1E63D6, a);
    gfx_round_gradient(x, y + tab_h, w, h - tab_h, r, 0x2A78F0, 0x1A57C8, a);
    gfx_round_gradient(x, y + tab_h + h / 7, w, h - tab_h - h / 7, r, 0x4DA2FF, 0x1F6FEA, a);
    gfx_line(x + r, y + tab_h + h / 7 + 1, x + w - r, y + tab_h + h / 7 + 1, 1, 0xA8D2FF, dim ? 60 : 150);

    if (kind != G_NONE)
    {
        int s = h * 36 / 100;
        glyph(kind, x + w / 2, y + tab_h + h / 7 + (h - tab_h - h / 7) / 2, s, 0xEAF4FF, dim ? 120 : 235);
    }
}

/* A page with a folded corner and a coloured badge for its kind. */
static void draw_file(int x, int y, int w, int h, int entry)
{
    const char *ext = extension(matrixfs_name(entry));
    const char *kind = kind_of(entry);
    color_t badge = 0x6B7A99;
    int fold = w / 4;

    if (name_has(kind, "image")) badge = 0x2EB67D;
    else if (name_has(kind, "audio")) badge = 0xE5486B;
    else if (name_has(kind, "video")) badge = 0x8B5CF6;
    else if (name_has(kind, "web") || name_has(kind, "script")) badge = 0xF59E0B;
    else if (name_has(kind, "text")) badge = 0x3B82F6;

    if (h < 50)
    {
        /* Small: a page with a coloured band. */
        gfx_round_rect(x, y, w, h, 3, 0xF2F5FA, 255);
        gfx_fill(x + w - 6, y, 6, 6, c_main());
        gfx_line(x + w - 6, y, x + w, y + 6, 1, 0xB4C0D3, 255);
        gfx_round_rect(x, y + h - 9, w, 9, 3, badge, 255);
        return;
    }

    gfx_round_rect(x + 2, y + 4, w, h, 8, 0x000000, theme.light ? 22 : 60);
    gfx_round_gradient(x, y, w, h, 8, 0xFFFFFF, 0xE6ECF5, 255);
    gfx_fill(x + w - fold, y, fold, fold, c_main());
    for (int i = 0; i < fold; i++)
        gfx_fill(x + w - fold, y + i, i + 1, 1, 0xC9D4E5);
    gfx_line(x + w - fold, y, x + w, y + fold, 1, 0xB4C0D3, 255);

    char label[8];
    int k = 0;
    while (ext[k] && k < 4)
    {
        char ch = ext[k];
        label[k++] = ch >= 'a' && ch <= 'z' ? ch - 32 : ch;
    }
    label[k] = 0;
    if (k)
    {
        int bw = gfx_text_width(&font_small, label) + 14;
        if (bw > w - 8) bw = w - 8;
        gfx_round_rect(x + (w - bw) / 2, y + h - 28, bw, 20, 6, badge, 255);
        gfx_text_centered(&font_small, x + w / 2, y + h - 28 + (20 - font_small.height) / 2, label, WHITE, 0);
    }
    else
        glyph(G_DOC, x + w / 2, y + h / 2 + 4, h / 3, 0x8A97AD, 200);
}

static void draw_item_icon(int entry, int x, int y, int w, int h)
{
    if (matrixfs_is_directory(entry))
        draw_folder(x, y, w, h, folder_glyph(entry), clip_cut && entry == clip_entry);
    else
    {
        int fw = h * 3 / 4;
        draw_file(x + (w - fw) / 2, y, fw, h, entry);
    }
}

/* A label that fits: cut with "..." */
static void fit_text(char *out, const char *s, int max_w, const struct font *f)
{
    int n = str_len(s);

    str_copy(out, s, FS_NAME_MAX + 4);
    while (n > 1 && gfx_text_width(f, out) > max_w)
    {
        n--;
        str_copy(out, s, n + 1);
        str_append(out, "...", FS_NAME_MAX + 4);
    }
}


/* ========================================
 * Drawing: parts
 * ======================================== */

static void icon_button(int x, int y, int w, int h, int kind, int active, int enabled)
{
    int hover = enabled && mouse_in(x, y, w, h);

    if (active)
        gfx_round_rect(x, y, w, h, 10, ACCENT, 255);
    else if (hover)
        gfx_round_rect(x, y, w, h, 10, theme.light ? 0x000000 : 0xFFFFFF, 24);
    glyph(kind, x + w / 2, y + h / 2, 20, active ? WHITE : TEXT, enabled ? 235 : 70);
}

static void draw_toolbar(struct layout *l)
{
    int y = l->y + 11, h = 38;

    gfx_fill(l->x, l->y, l->w, TOOL_H, c_bar());
    gfx_fill(l->x, l->y + TOOL_H - 1, l->w, 1, c_line());

    /* Back / forward. */
    gfx_round_rect(l->nav_x, y, 86, h, h / 2, c_pill(), 255);
    gfx_round_outline(l->nav_x, y, 86, h, h / 2, c_edge(), 255);
    icon_button(l->nav_x + 4, y + 2, 38, 34, G_LEFT, 0, back_count > 0 || (place == PLACE_FOLDER && current_dir != FS_ROOT));
    icon_button(l->nav_x + 44, y + 2, 38, 34, G_RIGHT, 0, forward_count > 0);

    /* Where: icon, name, chevron (a menu of places). */
    int lx = l->loc_x, lw = l->loc_w;
    char shown[FS_NAME_MAX + 4];

    gfx_round_rect(lx, y, lw, h, h / 2, c_pill(), 255);
    gfx_round_outline(lx, y, lw, h, h / 2, menu == MENU_PLACES ? ACCENT : c_edge(), 255);
    glyph(place == PLACE_FOLDER && current_dir == FS_ROOT ? G_PC :
          place == PLACE_RECENTS ? G_CLOCK : place == PLACE_FAVORITES ? G_STAR :
          place == PLACE_SEARCH ? G_SEARCH : G_FOLDER, lx + 24, y + h / 2, 20, TEXT, 220);
    fit_text(shown, place_title(), lw - 90, &font_ui);
    gfx_text(&font_ui, lx + 46, y + (h - font_ui.height) / 2, shown, TEXT);
    glyph(G_CHEVRON, lx + lw - 24, y + h / 2, 16, TEXT_DIM, 230);

    /* Views. */
    gfx_round_rect(l->view_x, y, 132, h, 12, c_pill(), 255);
    gfx_round_outline(l->view_x, y, 132, h, 12, c_edge(), 255);
    icon_button(l->view_x + 3, y + 3, 42, 32, G_GRID, view == VIEW_GRID, 1);
    icon_button(l->view_x + 45, y + 3, 42, 32, G_LIST, view == VIEW_LIST, 1);
    icon_button(l->view_x + 87, y + 3, 42, 32, G_COLS, view == VIEW_COLUMNS, 1);

    icon_button(l->share_x, y, 38, h, G_SHARE, 0, selected >= 0);
    icon_button(l->plus_x, y, 38, h, G_PLUS, menu == MENU_NEW, place == PLACE_FOLDER);

    /* Search. */
    search_field.x = l->search_x;
    search_field.y = y;
    search_field.w = l->search_w;
    search_field.h = h;
    gfx_round_rect(l->search_x, y, l->search_w, h, h / 2, c_pill(), 255);
    gfx_round_outline(l->search_x, y, l->search_w, h, h / 2, search_focus ? ACCENT : c_edge(), 255);
    glyph(G_SEARCH, l->search_x + 22, y + h / 2, 18, TEXT_DIM, 230);
    if (search_field.text[0] || search_focus)
    {
        char t[64];
        fit_text(t, search_field.text, l->search_w - 70, &font_ui);
        int tw = gfx_text(&font_ui, l->search_x + 42, y + (h - font_ui.height) / 2, t, TEXT);
        if (search_focus && (timer_ticks() / (TIMER_HZ / 2)) % 2 == 0)
            gfx_fill(l->search_x + 42 + tw + 1, y + 10, 2, h - 20, ACCENT);
    }
    else
        gfx_text(&font_ui, l->search_x + 42, y + (h - font_ui.height) / 2, "Search Files...", TEXT_FAINT);
}

struct side_item { const char *label; int glyph; };
static const struct side_item side_items[] = {
    { "Home", G_HOME }, { "Recents", G_CLOCK }, { "Favorites", G_STAR }, { "This PC", G_PC },
    { "Downloads", G_DOWN }, { "Pictures", G_IMAGE }, { "Music", G_NOTE }, { "Videos", G_PLAY },
    { "Trash", G_TRASH },
};
#define SIDE_ITEMS 9
#define SIDE_FAV   8                        /* items 0..7 are Favorites, 8 is Locations */

static int side_item_y(struct layout *l, int i)
{
    int y = l->my + 40 + i * 35;
    return i >= SIDE_FAV ? y + 44 : y;
}

static int side_active(int i)
{
    switch (i)
    {
    case 1: return place == PLACE_RECENTS;
    case 2: return place == PLACE_FAVORITES;
    }
    if (place != PLACE_FOLDER)
        return 0;
    if (i == 0)
        return current_dir == matrixfs_find(FS_ROOT, "Documents");
    if (i == 3)
        return current_dir == FS_ROOT;
    int f = matrixfs_find(FS_ROOT, side_items[i].label);
    return f >= 0 && current_dir == f;
}

static void draw_sidebar(struct layout *l)
{
    int x = l->x, w = l->side_w;

    gfx_fill(x, l->my, w, l->mh, c_side());
    gfx_fill(x + w - 1, l->my, 1, l->mh, c_line());

    gfx_text(&font_ui, x + 22, l->my + 12, "Favorites", TEXT_DIM);

    for (int i = 0; i < SIDE_ITEMS; i++)
    {
        int y = side_item_y(l, i);

        if (y + 33 > l->my + l->mh - 92)
            break;
        if (i == SIDE_FAV)
        {
            gfx_fill(x + 18, y - 38, w - 36, 1, c_line());
            gfx_text(&font_ui, x + 22, y - 30, "Locations", TEXT_DIM);
        }

        int active = side_active(i);
        if (active)
        {
            gfx_round_gradient(x + 10, y, w - 20, 33, 10, gfx_mix(ACCENT, WHITE, 30), ACCENT, 255);
            gfx_round_outline(x + 10, y, w - 20, 33, 10, ACCENT_GLOW, 160);
        }
        else if (mouse_in(x + 10, y, w - 20, 33))
            gfx_round_rect(x + 10, y, w - 20, 33, 10, theme.light ? 0x000000 : 0xFFFFFF, 18);

        glyph(side_items[i].glyph, x + 38, y + 16, 20, active ? WHITE : TEXT, 235);
        gfx_text(&font_ui, x + 64, y + (33 - font_ui.height) / 2, side_items[i].label, active ? WHITE : TEXT);
    }

    /* Storage card. */
    int used, max_entries;
    unsigned int bytes_used, bytes_total;
    char line[48], num[24];
    int cy = l->my + l->mh - 86;

    matrixfs_stats(&used, &max_entries, &bytes_used, &bytes_total);
    gfx_round_rect(x + 12, cy, w - 24, 72, 14, theme.light ? 0xFFFFFF : 0x0E1A3C, 255);
    gfx_round_outline(x + 12, cy, w - 24, 72, 14, c_edge(), 255);
    glyph(G_PC, x + 38, cy + 26, 24, TEXT, 230);
    gfx_text(&font_ui_bold, x + 60, cy + 10, "This PC", TEXT);
    size_text(line, bytes_used);
    str_append(line, " of ", sizeof(line));
    size_text(num, bytes_total);
    str_append(line, num, sizeof(line));
    str_append(line, " used", sizeof(line));
    gfx_text(&font_small, x + 60, cy + 32, line, TEXT_DIM);

    int bw = w - 52, fill = bytes_total ? (int)((unsigned long long)bw * bytes_used / bytes_total) : 0;
    if (fill < 6) fill = 6;
    gfx_round_rect(x + 26, cy + 54, bw, 7, 3, theme.light ? 0xD5DCE8 : 0x1C2A52, 255);
    gfx_round_gradient(x + 26, cy + 54, fill, 7, 3, 0x5CC8FF, 0x1E7BFF, 255);
}

static void draw_heading(struct layout *l)
{
    int x = l->mx + 28, y = l->my + 20;
    char line[64], num[24];
    int used, max_entries;
    unsigned int bytes_used, bytes_total;

    if (place == PLACE_FOLDER && current_dir != FS_ROOT)
        draw_folder(x, y + 4, 44, 36, G_NONE, 0);
    else
        glyph(place == PLACE_RECENTS ? G_CLOCK : place == PLACE_FAVORITES ? G_STAR :
              place == PLACE_SEARCH ? G_SEARCH : G_PC, x + 22, y + 22, 40, TEXT, 230);

    gfx_text(&font_title, x + 64, y - 2, place_title(), TEXT);

    matrixfs_stats(&used, &max_entries, &bytes_used, &bytes_total);
    str_number(line, (unsigned int)entry_count);
    str_append(line, entry_count == 1 ? " item" : " items", sizeof(line));
    if (place == PLACE_FOLDER || place == PLACE_SEARCH)
    {
        str_append(line, "  -  ", sizeof(line));
        size_text(num, bytes_total - bytes_used);
        str_append(line, num, sizeof(line));
        str_append(line, " available", sizeof(line));
    }
    gfx_text(&font_ui, x + 64, y + 34, line, TEXT_DIM);

    if (status)
        gfx_text(&font_small, l->mx + l->mw - 24 - gfx_text_width(&font_small, status), y + 38,
                 status, status_good ? 0x34C77B : DANGER);
}

static void item_label(int entry, char *out)
{
    if (matrixfs_is_directory(entry))
    {
        int n = count_items(entry);
        str_number(out, (unsigned int)n);
        str_append(out, n == 1 ? " item" : " items", 24);
    }
    else
        size_text(out, (unsigned int)matrixfs_size(entry));
}

static int grid_columns(struct layout *l)
{
    int c = (l->mw - 40) / TILE_W;
    return c < 1 ? 1 : c;
}

static void grid_cell(struct layout *l, int i, int *x, int *y)
{
    int cols = grid_columns(l);
    int pad = (l->mw - 40 - cols * TILE_W) / 2;

    *x = l->mx + 20 + pad + (i % cols) * TILE_W;
    *y = l->my + l->head_h + 10 + (i / cols) * TILE_H - scroll;
}

static int content_height(struct layout *l)
{
    if (view == VIEW_GRID)
        return (entry_count + grid_columns(l) - 1) / grid_columns(l) * TILE_H + 20;
    return entry_count * ROW_H + 50;
}

static void draw_grid(struct layout *l)
{
    for (int i = 0; i < entry_count; i++)
    {
        int x, y, e = entries[i];
        char name[FS_NAME_MAX + 4], label[24];

        grid_cell(l, i, &x, &y);
        if (y + TILE_H < l->my + l->head_h || y > l->my + l->mh)
            continue;

        if (e == selected)
        {
            gfx_round_rect(x + 4, y, TILE_W - 8, TILE_H - 8, 16, ACCENT, 60);
            gfx_round_outline(x + 4, y, TILE_W - 8, TILE_H - 8, 16, ACCENT, 200);
        }
        else if (mouse_in(x + 4, y, TILE_W - 8, TILE_H - 8))
            gfx_round_rect(x + 4, y, TILE_W - 8, TILE_H - 8, 16, theme.light ? 0x000000 : 0xFFFFFF, 14);

        draw_item_icon(e, x + 18, y + 10, TILE_W - 36, 80);

        fit_text(name, matrixfs_name(e), TILE_W - 14, &font_ui_bold);
        gfx_text_centered(&font_ui_bold, x + TILE_W / 2, y + 98, name, TEXT, 0);
        item_label(e, label);
        gfx_text_centered(&font_small, x + TILE_W / 2, y + 120, label, TEXT_DIM, 0);
        if (is_favorite(e))
            glyph(G_STAR, x + TILE_W - 22, y + 16, 14, 0xFFC542, 255);
    }
}

static void draw_row(int x, int y, int w, int e, int columns)
{
    char name[FS_NAME_MAX + 4], label[24];

    if (e == selected)
        gfx_round_rect(x, y, w, ROW_H - 4, 10, ACCENT, 200);
    else if (mouse_in(x, y, w, ROW_H - 4))
        gfx_round_rect(x, y, w, ROW_H - 4, 10, theme.light ? 0x000000 : 0xFFFFFF, 16);

    if (matrixfs_is_directory(e))
        draw_folder(x + 12, y + 7, 28, 22, G_NONE, clip_cut && e == clip_entry);
    else
        draw_file(x + 17, y + 5, 19, 26, e);

    color_t ink = e == selected ? WHITE : TEXT, dim = e == selected ? 0xE6EEFF : TEXT_DIM;
    int name_w = columns ? w - 280 : w - 60;
    fit_text(name, matrixfs_name(e), name_w, &font_ui);
    gfx_text(&font_ui, x + 52, y + (ROW_H - 4 - font_ui.height) / 2, name, ink);

    if (columns)
    {
        gfx_text(&font_small, x + w - 220, y + (ROW_H - 4 - font_small.height) / 2, kind_of(e), dim);
        item_label(e, label);
        gfx_text(&font_small, x + w - 90, y + (ROW_H - 4 - font_small.height) / 2, label, dim);
    }
    else if (matrixfs_is_directory(e))
        glyph(G_RIGHT, x + w - 18, y + ROW_H / 2 - 2, 10, dim, 200);
}

static void draw_list(struct layout *l)
{
    int x = l->mx + 20, w = l->mw - 40;
    int top = l->my + l->head_h + 30;
    static const char *const heads[3] = { "Name", "Kind", "Size" };
    int hx[3] = { x + 52, x + w - 220, x + w - 90 };

    for (int i = 0; i < 3; i++)
    {
        gfx_text(&font_small, hx[i], top - 24, heads[i], sort_by == i ? ACCENT : TEXT_FAINT);
    }
    gfx_fill(x, top - 4, w, 1, c_line());

    for (int i = 0; i < entry_count; i++)
    {
        int y = top + i * ROW_H - scroll;
        if (y + ROW_H < top || y > l->my + l->mh)
            continue;
        draw_row(x, y, w, entries[i], 1);
    }
}

/* Columns: the folders leading here, each a list, the current one last. */
static int column_chain(int *chain)
{
    int n = 0, tmp[16];

    for (int d = current_dir; n < 16; d = matrixfs_parent(d))
    {
        tmp[n++] = d;
        if (d == FS_ROOT)
            break;
    }
    for (int i = 0; i < n; i++)
        chain[i] = tmp[n - 1 - i];
    return n;
}

static void draw_columns(struct layout *l)
{
    int chain[16], n = column_chain(chain);
    int fit = l->mw / COL_W;
    int first = n > fit ? n - fit : 0;
    int top = l->my + l->head_h + 6;

    if (place != PLACE_FOLDER)
    {
        draw_list(l);
        return;
    }

    for (int c = first; c < n; c++)
    {
        int x = l->mx + (c - first) * COL_W;
        int list[MAX_ENTRIES], count = c == n - 1 ? entry_count : matrixfs_list(chain[c], list, MAX_ENTRIES);

        if (c == n - 1)
            for (int i = 0; i < count; i++)
                list[i] = entries[i];
        else
            sort_entries(list, count);

        gfx_fill(x + COL_W - 1, top, 1, l->my + l->mh - top, c_line());
        for (int i = 0; i < count; i++)
        {
            int y = top + 6 + i * ROW_H - (c == n - 1 ? scroll : 0);
            if (y > l->my + l->mh || y + ROW_H < top)
                continue;
            int on_path = c + 1 < n && list[i] == chain[c + 1];
            if (on_path)
                gfx_round_rect(x + 8, y, COL_W - 16, ROW_H - 4, 10, ACCENT, 90);
            draw_row(x + 8, y, COL_W - 16, list[i], 0);
        }
    }
}

static void draw_menu(void)
{
    static const char *const new_items[2] = { "New folder", "New text file" };
    static const char *const more_items[6] = { "Rename", "Copy", "Cut", "Paste", "Add to Favorites", "Move to Trash" };
    static const char *const sort_items[3] = { "Sort by name", "Sort by kind", "Sort by size" };
    static const char *const place_items[5] = { "This PC", "Recents", "Favorites", "Documents", "Downloads" };
    const char *const *items = 0;
    int n = 0;
    char fav_label[24];

    switch (menu)
    {
    case MENU_NEW: items = new_items; n = 2; break;
    case MENU_MORE: items = more_items; n = 6; break;
    case MENU_SORT: items = sort_items; n = 3; break;
    case MENU_PLACES: items = place_items; n = 5; break;
    default: return;
    }

    int w = 210, h = n * 36 + 12;

    gfx_round_rect(menu_x + 2, menu_y + 6, w, h, 14, 0x000000, 80);
    gfx_round_rect(menu_x, menu_y, w, h, 14, theme.light ? 0xFFFFFF : 0x0E1A3C, 252);
    gfx_round_outline(menu_x, menu_y, w, h, 14, c_edge(), 255);

    for (int i = 0; i < n; i++)
    {
        int y = menu_y + 6 + i * 36;
        const char *label = items[i];
        int enabled = 1;

        if (menu == MENU_MORE)
        {
            if (i == 4 && selected >= 0 && is_favorite(selected))
            {
                str_copy(fav_label, "Remove from Favorites", sizeof(fav_label));
                label = fav_label;
            }
            if (i == 5 && selected >= 0 && in_trash(selected))
                label = "Delete for good";
            enabled = i == 3 ? clip_entry >= 0 && place == PLACE_FOLDER : selected >= 0;
        }
        if (enabled && mouse_in(menu_x + 6, y, w - 12, 34))
            gfx_round_rect(menu_x + 6, y, w - 12, 34, 8, ACCENT, 200);
        gfx_text(&font_ui, menu_x + 18, y + (34 - font_ui.height) / 2, label,
                 !enabled ? TEXT_FAINT : (menu == MENU_MORE && i == 5) ? DANGER : TEXT);
    }
}

static void info_row(int x, int y, int w, int kind, const char *label, const char *value)
{
    char v[48];

    glyph(kind, x + 12, y + 14, 18, TEXT_DIM, 230);
    gfx_text(&font_ui, x + 34, y + (28 - font_ui.height) / 2, label, TEXT);
    fit_text(v, value, w - 34 - gfx_text_width(&font_ui, label) - 14, &font_ui);
    gfx_text(&font_ui, x + w - gfx_text_width(&font_ui, v), y + (28 - font_ui.height) / 2, v, TEXT);
    gfx_fill(x, y + 36, w, 1, c_line());
}

static void draw_info(struct layout *l, struct window *win)
{
    int x = l->x + l->w - l->info_w, y = l->my;
    int w = l->info_w, pad = 22;
    int e = selected >= 0 ? selected : (place == PLACE_FOLDER ? current_dir : -1);
    char num[24], path[256];

    gfx_fill(x, y, w, l->mh, c_side());
    gfx_fill(x, y, 1, l->mh, c_line());

    if (e < 0)
    {
        gfx_text_centered(&font_ui, x + w / 2, y + 120, "Select something to", TEXT_FAINT, 0);
        gfx_text_centered(&font_ui, x + w / 2, y + 142, "see its details", TEXT_FAINT, 0);
        return;
    }

    if (info_for != e)
    {
        info_for = e;
        if (matrixfs_is_directory(e))
        {
            info_items = count_items(e);
            info_bytes = folder_bytes(e, 0);
        }
        else
        {
            info_items = -1;
            info_bytes = (unsigned int)matrixfs_size(e);
        }
    }

    /* Big picture. */
    if (matrixfs_is_directory(e))
    {
        if (e == FS_ROOT)
            glyph(G_PC, x + w / 2, y + 90, 110, TEXT, 220);
        else
            draw_folder(x + (w - 168) / 2, y + 34, 168, 132, folder_glyph(e), 0);
    }
    else
        draw_file(x + (w - 108) / 2, y + 26, 108, 144, e);

    int ty = y + 188;
    if (renaming)
    {
        rename_field.x = x + pad;
        rename_field.y = ty;
        rename_field.w = w - 2 * pad;
        rename_field.h = 38;
        field_draw(&rename_field, 1);
    }
    else
    {
        char name[FS_NAME_MAX + 4];
        fit_text(name, e == FS_ROOT ? "This PC" : matrixfs_name(e), w - 2 * pad, &font_title);
        gfx_text(&font_title, x + pad, ty, name, TEXT);
    }
    gfx_text(&font_ui, x + pad, ty + 42, kind_of(e), TEXT_DIM);

    /* Open, Share, Move, More. */
    static const int kinds[4] = { G_OPEN, G_SHARE, G_MOVE, G_MORE };
    static const char *const labels[4] = { "Open", "Share", "Move", "More" };
    int bw = (w - 2 * pad) / 4;
    int by = ty + 76;

    for (int i = 0; i < 4; i++)
    {
        int bx = x + pad + i * bw + (bw - 46) / 2;
        int enabled = selected >= 0 || i == 3;
        int hover = enabled && mouse_in(bx, by, 46, 46);
        int active = (i == 3 && menu == MENU_MORE) || (i == 2 && clip_cut && clip_entry == e);

        gfx_round_rect(bx, by, 46, 46, 13, active ? ACCENT : theme.light ? 0xFFFFFF : 0x13224A, hover ? 255 : 220);
        gfx_round_outline(bx, by, 46, 46, 13, c_edge(), 255);
        glyph(kinds[i], bx + 23, by + 23, 20, active ? WHITE : TEXT, enabled ? 235 : 80);
        gfx_text_centered(&font_small, bx + 23, by + 52, labels[i], enabled ? TEXT : TEXT_FAINT, 0);
    }

    int ry = by + 86;
    int rw = w - 2 * pad;

    if (info_items >= 0)
    {
        str_number(num, (unsigned int)info_items);
        info_row(x + pad, ry, rw, G_FOLDER, "Items", num);
        ry += 46;
    }
    size_text(num, info_bytes);
    info_row(x + pad, ry, rw, G_DRIVE, "Size", num);
    ry += 46;

    if (!matrixfs_is_directory(e))
    {
        info_row(x + pad, ry, rw, G_DOC, "Kind", kind_of(e));
        ry += 46;
    }

    matrixfs_path(e == FS_ROOT ? e : matrixfs_parent(e), path, sizeof(path));
    {
        /* "This PC > Documents" */
        char where[128];
        str_copy(where, "This PC", sizeof(where));
        const char *p = path;
        while (*p == '/') p++;
        if (e != FS_ROOT && *p)
        {
            str_append(where, " > ", sizeof(where));
            str_append(where, p, sizeof(where));
        }
        if (ry + 36 < y + l->mh)
            info_row(x + pad, ry, rw, G_PIN, "Location", where);
    }
    (void)win;
}

void files_draw(struct window *win)
{
    struct layout l;

    get_layout(win, &l);

    if (confirm_delete && timer_ticks() - confirm_since > TIMER_HZ * 3)
        confirm_delete = 0;

    if (viewing >= 0)
    {
        /* The text editor. */
        int y = l.y + 11;

        gfx_fill(l.x, l.y, l.w, TOOL_H, c_bar());
        gfx_fill(l.x, l.y + TOOL_H - 1, l.w, 1, c_line());
        gfx_round_rect(l.nav_x, y, 46, 38, 19, c_pill(), 255);
        gfx_round_outline(l.nav_x, y, 46, 38, 19, c_edge(), 255);
        icon_button(l.nav_x + 4, y + 2, 38, 34, G_LEFT, 0, 1);
        draw_file(l.nav_x + 62, y + 4, 22, 30, viewing);
        gfx_text(&font_ui_bold, l.nav_x + 96, y + (38 - font_ui_bold.height) / 2, matrixfs_name(viewing), TEXT);
        ui_small_button(l.x + l.w - 14 - 106, y + 3, 106, 32,
                        ed.readonly ? "Read only" : ed.dirty ? "Save" : "Saved", ed.dirty);
        if (status)
            gfx_text(&font_small, l.x + l.w - 140 - gfx_text_width(&font_small, status), y + 12, status, DANGER);

        gfx_fill(l.x, l.my, l.w, l.mh, c_main());
        editor_draw(&ed, l.x + 16, l.my + 10, l.w - 32, l.mh - 20, window_is_focused(APP_FILES));
        return;
    }

    refresh();

    int max_scroll = content_height(&l) - (l.mh - l.head_h);
    if (scroll > max_scroll) scroll = max_scroll;
    if (scroll < 0) scroll = 0;

    gfx_fill(l.mx, l.my, l.mw, l.mh, c_main());

    gfx_set_clip(l.mx, l.my + l.head_h, l.mw, l.mh - l.head_h);
    if (view == VIEW_GRID)
        draw_grid(&l);
    else if (view == VIEW_LIST)
        draw_list(&l);
    else
        draw_columns(&l);
    gfx_reset_clip();

    if (entry_count == 0)
        gfx_text_centered(&font_ui, l.mx + l.mw / 2, l.my + l.head_h + 60,
                          place == PLACE_SEARCH ? "Nothing found" :
                          place == PLACE_RECENTS ? "Files you open show up here" :
                          place == PLACE_FAVORITES ? "Star things with More > Add to Favorites" :
                          "This folder is empty", TEXT_FAINT, 0);

    /* Scroll bar. */
    int total = content_height(&l), visible = l.mh - l.head_h;
    if (total > visible && view != VIEW_COLUMNS)
    {
        int bar_h = visible * visible / total;
        int bar_y = l.my + l.head_h + (visible - bar_h) * scroll / (total - visible);
        gfx_round_rect(l.mx + l.mw - 8, bar_y, 4, bar_h, 2, TEXT, 90);
    }

    gfx_fill(l.mx, l.my, l.mw, l.head_h, c_main());
    draw_heading(&l);

    if (l.side_w)
        draw_sidebar(&l);
    if (l.info_w)
        draw_info(&l, win);
    draw_toolbar(&l);
    draw_menu();

    if (renaming && !l.info_w)
    {
        rename_field.x = l.mx + 92;
        rename_field.y = l.my + 18;
        rename_field.w = l.mw - 120;
        rename_field.h = 38;
        gfx_fill(l.mx + 90, l.my + 14, l.mw - 110, 60, c_main());
        field_draw(&rename_field, 1);
    }
}


/* ========================================
 * Actions
 * ======================================== */

static void say(const char *text, int good)
{
    status = text;
    status_good = good;
}

static void save_file(void)
{
    if (matrixfs_write(viewing, ed.text))
    {
        ed.dirty = 0;
        status = 0;
    }
    else
        say("Couldn't save: the disk is full", 0);
}

/* Which app opens a file, by its ending. */
const char *app_for_file(const char *name)
{
    static const struct { const char *ext, *app; } kinds[] = {
        { ".html", "Web" }, { ".htm", "Web" },
        { ".png", "Photos" }, { ".jpg", "Photos" }, { ".jpeg", "Photos" }, { ".bmp", "Photos" },
        { ".gif", "Photos" },
        { ".txt", "Notes" }, { ".md", "Notes" },
        { ".mp3", "Music" }, { ".wav", "Music" },
        { ".mpg", "Videos" }, { ".mpeg", "Videos" }, { ".mp4", "Videos" }, { ".m4v", "Videos" },
    };
    int n = str_len(name);

    for (unsigned int i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++)
    {
        int k = str_len(kinds[i].ext);

        if (n > k && str_eq_nocase(name + n - k, kinds[i].ext))
            return app_find(kinds[i].app) >= 0 ? kinds[i].app : 0;
    }

    return 0;
}

/* Open a file (by its full path) in the app made for it. 0 = done. */
int open_path(const char *path)
{
    int index = matrixfs_resolve(FS_ROOT, path);

    if (index < 0 || matrixfs_is_directory(index))
        return -1;

    const char *app = app_for_file(matrixfs_name(index));
    char full[256];

    if (!app)
        return -1;

    matrixfs_path(index, full, sizeof(full));
    if (proc_launch_arg(app_find(app), full) < 0)
        return -1;
    remember_recent(index);
    return 0;
}

static void open_entry(int entry)
{
    menu = MENU_NONE;

    if (matrixfs_is_directory(entry))
    {
        go_to(entry, PLACE_FOLDER);
        return;
    }

    if (app_for_file(matrixfs_name(entry)))
    {
        char full[256];

        matrixfs_path(entry, full, sizeof(full));
        if (open_path(full) != 0)
            say("Couldn't open that (too many apps open?)", 0);
        return;
    }

    if (!editor_open(&ed, matrixfs_read(entry), EDIT_MAX, matrixfs_size(entry) > EDIT_MAX))
    {
        say("Not enough memory to open that", 0);
        return;
    }

    remember_recent(entry);
    viewing = entry;
    renaming = 0;
    confirm_delete = 0;
    status = 0;
}

static void close_editor(void)
{
    if (ed.dirty)
        matrixfs_write(viewing, ed.text);       /* don't lose work */
    viewing = -1;
}

/* "Untitled.txt", "Untitled 2.txt", "Photo copy.png" ... in a folder. */
static void unique_name_in(int dir, char *out, const char *base, const char *ext)
{
    for (int n = 1; n < 100; n++)
    {
        str_copy(out, base, FS_NAME_MAX);

        if (n > 1)
        {
            char num[4];
            str_append(out, " ", FS_NAME_MAX);
            str_number(num, (unsigned int)n);
            str_append(out, num, FS_NAME_MAX);
        }

        str_append(out, ext, FS_NAME_MAX);

        if (matrixfs_find(dir, out) < 0)
            return;
    }
}

/* "Report.txt" -> base "Report", ext ".txt" */
static void split_name(const char *name, char *base, char *ext, int is_dir)
{
    const char *e = is_dir ? "" : extension(name);
    int n = str_len(name) - (e[0] ? str_len(e) + 1 : 0);

    str_copy(base, name, n + 1 < FS_NAME_MAX ? n + 1 : FS_NAME_MAX);
    ext[0] = 0;
    if (e[0])
    {
        str_copy(ext, ".", 8);
        str_append(ext, e, 8);
    }
}

static void start_rename(void)
{
    if (selected < 0)
        return;

    menu = MENU_NONE;
    renaming = 1;
    field_set(&rename_field, matrixfs_name(selected));
    rename_field.all = 1;               /* typing replaces the whole name */
}

static void finish_rename(void)
{
    renaming = 0;

    if (selected < 0 || !rename_field.text[0])
        return;

    if (str_eq(rename_field.text, matrixfs_name(selected)))
        return;

    if (!matrixfs_rename(selected, rename_field.text))
        say("Couldn't rename: that name is taken or protected", 0);
    else
        status = 0;
}

static void create(int folder)
{
    char name[FS_NAME_MAX];
    int index;

    menu = MENU_NONE;
    if (place != PLACE_FOLDER)
        return;
    unique_name_in(current_dir, name, folder ? "New Folder" : "Untitled", folder ? "" : ".txt");
    index = folder ? matrixfs_create_directory(current_dir, name)
                   : matrixfs_create_file(current_dir, name, "");

    if (index < 0)
    {
        say("Couldn't create it: the disk is full", 0);
        return;
    }

    selected = index;
    status = 0;
    start_rename();         /* type a name straight away */
}

/* Move into a folder, renaming if that name is taken there. */
static int move_into(int entry, int folder)
{
    char base[FS_NAME_MAX], ext[8], name[FS_NAME_MAX];

    if (matrixfs_parent(entry) == folder)
        return 1;
    if (matrixfs_find(folder, matrixfs_name(entry)) >= 0)
    {
        split_name(matrixfs_name(entry), base, ext, matrixfs_is_directory(entry));
        unique_name_in(folder, name, base, ext);
        if (matrixfs_find(matrixfs_parent(entry), name) >= 0 || !matrixfs_rename(entry, name))
            return 0;
    }
    return matrixfs_move(entry, folder);
}

static int copy_into(int entry, int folder, int depth)
{
    char base[FS_NAME_MAX], ext[8], name[FS_NAME_MAX];

    split_name(matrixfs_name(entry), base, ext, matrixfs_is_directory(entry));
    if (matrixfs_find(folder, matrixfs_name(entry)) >= 0)
        str_append(base, " copy", FS_NAME_MAX);
    unique_name_in(folder, name, base, ext);

    if (matrixfs_is_directory(entry))
    {
        int all[MAX_ENTRIES];
        int n = matrixfs_list(entry, all, MAX_ENTRIES);
        int made = matrixfs_create_directory(folder, name);

        if (made < 0 || depth > 8)
            return 0;
        for (int i = 0; i < n; i++)
            if (all[i] != made && !copy_into(all[i], made, depth + 1))
                return 0;
        return 1;
    }

    unsigned int size = (unsigned int)matrixfs_size(entry);
    if (size > 24 * 1024 * 1024)
        return 0;
    int made = matrixfs_create_file(folder, name, "");
    if (made < 0)
        return 0;
    if (size == 0)
        return 1;

    unsigned char *data = kmalloc(size);
    if (!data)
    {
        matrixfs_delete(made);
        return 0;
    }
    int ok = matrixfs_read_at(entry, 0, data, size) == (int)size && matrixfs_write_bytes(made, data, size);
    kfree(data);
    if (!ok)
        matrixfs_delete(made);
    return ok;
}

static void copy_selected(int cut)
{
    menu = MENU_NONE;
    if (selected < 0)
        return;
    if (cut && matrixfs_is_protected(selected))
    {
        say("Built-in folders can't be moved", 0);
        return;
    }
    clip_entry = selected;
    clip_cut = cut;
    say(cut ? "Now open a folder and Paste (Ctrl+V)" : "Copied: open a folder and Paste", 1);
}

static void paste(void)
{
    menu = MENU_NONE;
    if (clip_entry < 0 || place != PLACE_FOLDER)
        return;

    /* A folder can't go inside itself. */
    for (int d = current_dir; ; d = matrixfs_parent(d))
    {
        if (d == clip_entry)
        {
            say("A folder can't go inside itself", 0);
            return;
        }
        if (d == FS_ROOT)
            break;
    }

    if (clip_cut)
    {
        if (move_into(clip_entry, current_dir))
        {
            selected = clip_entry;
            clip_entry = -1;
            say("Moved", 1);
        }
        else
            say("Couldn't move that here", 0);
    }
    else if (copy_into(clip_entry, current_dir, 0))
        say("Copied", 1);
    else
        say("Couldn't copy that (disk full or too big?)", 0);
}

static void share_selected(void)
{
    char full[256];

    if (selected < 0)
        return;
    matrixfs_path(selected, full, sizeof(full));
    clipboard_set(full, str_len(full));
    say("Its path is copied: paste it anywhere", 1);
}

static void delete_selected(void)
{
    menu = MENU_NONE;
    if (selected < 0)
        return;

    if (matrixfs_is_protected(selected))
    {
        say("Built-in folders can't be deleted", 0);
        return;
    }

    /* First to the Trash; from the Trash, for good (after "Sure?"). */
    if (!in_trash(selected) && selected != trash_folder(0))
    {
        int trash = trash_folder(1);
        if (trash >= 0 && move_into(selected, trash))
        {
            if (clip_entry == selected)
                clip_entry = -1;
            selected = -1;
            say("Moved to the Trash", 1);
        }
        else
            say("Couldn't move that to the Trash", 0);
        return;
    }

    if (!confirm_delete)
    {
        confirm_delete = 1;
        confirm_since = timer_ticks();
        say("Delete for good? Press Delete again", 0);
        return;
    }

    confirm_delete = 0;
    if (matrixfs_delete(selected))
    {
        selected = -1;
        say("Deleted", 1);
    }
    else
        say("Couldn't delete that", 0);
}

static void menu_choose(int i)
{
    int m = menu;

    menu = MENU_NONE;
    switch (m)
    {
    case MENU_NEW:
        create(i == 0);
        break;
    case MENU_MORE:
        if (i == 3) { paste(); break; }
        if (selected < 0) break;
        if (i == 0) start_rename();
        else if (i == 1) copy_selected(0);
        else if (i == 2) copy_selected(1);
        else if (i == 4) { toggle_favorite(selected); say(is_favorite(selected) ? "Added to Favorites" : "Removed from Favorites", 1); }
        else if (i == 5) { confirm_delete = in_trash(selected); confirm_since = timer_ticks(); delete_selected(); }
        break;
    case MENU_SORT:
        sort_by = i;
        break;
    case MENU_PLACES:
        if (i == 0) go_to(FS_ROOT, PLACE_FOLDER);
        else if (i == 1) go_to(current_dir, PLACE_RECENTS);
        else if (i == 2) go_to(current_dir, PLACE_FAVORITES);
        else go_to(find_root_folder(i == 3 ? "Documents" : "Downloads", 1), PLACE_FOLDER);
        break;
    }
}

static int menu_count(void)
{
    return menu == MENU_NEW ? 2 : menu == MENU_MORE ? 6 : menu == MENU_SORT ? 3 : menu == MENU_PLACES ? 5 : 0;
}

static void open_menu(int which, int x, int y, struct window *win)
{
    if (menu == which)
    {
        menu = MENU_NONE;
        return;
    }
    menu = which;
    menu_x = x;
    menu_y = y;
    if (menu_x + 210 > win->x + win->w - 8)
        menu_x = win->x + win->w - 218;
}

static void side_click(int i)
{
    switch (i)
    {
    case 0: go_to(find_root_folder("Documents", 1), PLACE_FOLDER); break;
    case 1: go_to(current_dir, PLACE_RECENTS); break;
    case 2: go_to(current_dir, PLACE_FAVORITES); break;
    case 3: go_to(FS_ROOT, PLACE_FOLDER); break;
    default:
    {
        int f = find_root_folder(side_items[i].label, 1);
        if (f >= 0)
            go_to(f, PLACE_FOLDER);
    }
    }
}

/* Which item is under the mouse (in the middle), or -1. */
static int item_at(struct layout *l)
{
    if (!mouse_in(l->mx, l->my + l->head_h, l->mw, l->mh - l->head_h))
        return -1;

    if (view == VIEW_GRID)
    {
        for (int i = 0; i < entry_count; i++)
        {
            int x, y;
            grid_cell(l, i, &x, &y);
            if (mouse_in(x + 4, y, TILE_W - 8, TILE_H - 8))
                return entries[i];
        }
        return -1;
    }

    if (view == VIEW_LIST || place != PLACE_FOLDER)
    {
        int top = l->my + l->head_h + 30;
        for (int i = 0; i < entry_count; i++)
            if (mouse_in(l->mx + 20, top + i * ROW_H - scroll, l->mw - 40, ROW_H - 4))
                return entries[i];
        return -1;
    }

    /* Columns. */
    int chain[16], n = column_chain(chain);
    int fit = l->mw / COL_W, first = n > fit ? n - fit : 0;
    int top = l->my + l->head_h + 6;
    int c = first + (mouse_x - l->mx) / COL_W;

    if (c >= n)
        return -1;
    int list[MAX_ENTRIES], count;
    if (c == n - 1)
    {
        count = entry_count;
        for (int i = 0; i < count; i++)
            list[i] = entries[i];
    }
    else
    {
        count = matrixfs_list(chain[c], list, MAX_ENTRIES);
        sort_entries(list, count);
    }
    for (int i = 0; i < count; i++)
        if (mouse_in(l->mx + (c - first) * COL_W + 8, top + 6 + i * ROW_H - (c == n - 1 ? scroll : 0), COL_W - 16, ROW_H - 4))
        {
            if (c < n - 1)
            {
                /* A folder further up: show it (and select the item). */
                if (matrixfs_is_directory(list[i]))
                    return -2 - list[i];
                current_dir = chain[c];
                return list[i];
            }
            return list[i];
        }
    return -1;
}


/* What the mouse is over (a button, an item...): the picture only changes when this does. */
int files_hover_key(struct window *win)
{
    struct layout l;
    int ty;

    if (viewing >= 0)
        return mouse_in(win->x, win->y, win->w, TITLE_BAR + TOOL_H) ? mouse_x / 8 + mouse_y * 1000 : -1;
    get_layout(win, &l);
    ty = l.y + 11;
    if (menu)
    {
        int n = menu_count();
        if (mouse_in(menu_x, menu_y, 210, n * 36 + 12))
            return 80 + (mouse_y - menu_y - 6) / 36;
    }
    if (mouse_y < l.y)
        return 1 + mouse_x / 20;                    /* the title bar: its buttons */
    if (mouse_in(l.nav_x, ty, 44, 38)) return 2001;
    if (mouse_in(l.nav_x + 44, ty, 44, 38)) return 2002;
    if (mouse_in(l.view_x, ty, 132, 38)) return 2010 + (mouse_x - l.view_x) / 44;
    if (mouse_in(l.share_x, ty, 38, 38)) return 2020;
    if (mouse_in(l.plus_x, ty, 38, 38)) return 2021;
    if (mouse_y < l.my)
        return 2000;
    if (l.side_w && mouse_x < l.x + l.side_w)
    {
        for (int i = 0; i < SIDE_ITEMS; i++)
            if (mouse_in(l.x + 10, side_item_y(&l, i), l.side_w - 20, 33))
                return 3000 + i;
        return 3999;
    }
    if (l.info_w && mouse_x >= l.x + l.w - l.info_w)
    {
        int x = l.x + l.w - l.info_w, pad = 22;
        int bw = (l.info_w - 2 * pad) / 4, by = l.my + 188 + 76;
        for (int i = 0; i < 4; i++)
            if (mouse_in(x + pad + i * bw + (bw - 46) / 2, by, 46, 46))
                return 4000 + i;
        return 4999;
    }
    int hit = item_at(&l);
    return hit >= 0 ? 10000 + hit : hit <= -2 ? 20000 - hit : 5000;
}

/* ========================================
 * Events
 * ======================================== */

void files_event(struct window *win, struct event *e)
{
    struct layout l;

    get_layout(win, &l);
    desktop_window_changed(APP_FILES);

    if (viewing >= 0)
    {
        int in_text = mouse_in(l.x, l.my, l.w, l.mh);
        int save_x = l.x + l.w - 14 - 106;

        switch (e->type)
        {
        case EVENT_PRESS:
            if (mouse_in(l.nav_x, l.y + 11, 46, 38))
                close_editor();
            else if (ed.dirty && mouse_in(save_x, l.y + 11, 106, 38))
                save_file();
            else if (in_text)
                editor_press(&ed, mouse_x, mouse_y);
            break;

        case EVENT_MOVE:
            if (mouse_down)
                editor_drag(&ed, mouse_x, mouse_y);
            break;

        case EVENT_RELEASE:
            editor_release(&ed);
            break;

        case EVENT_WHEEL:
            editor_wheel(&ed, e->wheel);
            break;

        case EVENT_KEY:
            if (e->key == 27)
                close_editor();
            else if (e->key == KEY_SAVE)
            {
                if (ed.dirty)
                    save_file();
            }
            else
            {
                status = 0;
                editor_key(&ed, e->key);
            }
            break;
        }
        return;
    }

    if (e->type == EVENT_WHEEL)
    {
        scroll += e->wheel * 48;
        return;
    }

    if (e->type == EVENT_KEY)
    {
        int k = e->key;

        if (renaming)
        {
            if (k == 27)
                renaming = 0;
            else if (field_key(&rename_field, k))
                finish_rename();
            return;
        }
        if (search_focus)
        {
            if (k == 27)
            {
                field_clear(&search_field);
                search_focus = 0;
            }
            else
            {
                field_key(&search_field, k);
                selected = -1;
                scroll = 0;
            }
            return;
        }
        if (menu && k == 27) { menu = MENU_NONE; return; }

        if (k == '\n' && selected >= 0) open_entry(selected);
        else if (k == '\b') go_up();
        else if (k == KEY_COPY) copy_selected(0);
        else if (k == KEY_CUT) copy_selected(1);
        else if (k == KEY_PASTE) paste();
        else if (k == KEY_DELETE) delete_selected();
        else if (k == KEY_LEFT || k == KEY_RIGHT || k == KEY_UP || k == KEY_DOWN)
        {
            int at = -1, step = view == VIEW_GRID && (k == KEY_UP || k == KEY_DOWN) ? grid_columns(&l) : 1;
            for (int i = 0; i < entry_count; i++)
                if (entries[i] == selected)
                    at = i;
            if (view != VIEW_GRID && (k == KEY_LEFT || k == KEY_RIGHT))
                step = 0;
            at += (k == KEY_LEFT || k == KEY_UP) ? -step : step;
            if (at < 0) at = 0;
            if (at >= entry_count) at = entry_count - 1;
            if (at >= 0 && step)
                selected = entries[at];
        }
        else if (k > ' ' && k < 127)
        {
            /* Typing starts a search. */
            search_focus = 1;
            field_key(&search_field, k);
        }
        return;
    }

    if (e->type != EVENT_PRESS)
        return;

    /* An open menu takes the click. */
    if (menu)
    {
        int n = menu_count();
        if (mouse_in(menu_x, menu_y, 210, n * 36 + 12))
        {
            int i = (mouse_y - menu_y - 6) / 36;
            if (i >= 0 && i < n)
                menu_choose(i);
            return;
        }
        menu = MENU_NONE;
    }

    if (renaming && !mouse_in(rename_field.x, rename_field.y, rename_field.w, rename_field.h))
        finish_rename();

    int was_search = search_focus;
    search_focus = mouse_in(search_field.x, search_field.y, search_field.w, search_field.h);
    if (search_focus || was_search)
        if (search_focus)
            return;

    /* Toolbar. */
    int ty = l.y + 11;
    if (mouse_in(l.nav_x, ty, 44, 38))
    {
        if (back_count) go_back(); else go_up();
        return;
    }
    if (mouse_in(l.nav_x + 44, ty, 44, 38)) { go_forward(); return; }
    if (mouse_in(l.loc_x, ty, l.loc_w, 38)) { open_menu(MENU_PLACES, l.loc_x, ty + 44, win); return; }
    if (mouse_in(l.view_x, ty, 132, 38))
    {
        view = (mouse_x - l.view_x) / 44;
        if (view > 2) view = 2;
        scroll = 0;
        return;
    }
    if (mouse_in(l.share_x, ty, 38, 38)) { share_selected(); return; }
    if (mouse_in(l.plus_x, ty, 38, 38)) { open_menu(MENU_NEW, l.plus_x, ty + 44, win); return; }

    /* Sidebar. */
    if (l.side_w && mouse_in(l.x, l.my, l.side_w, l.mh))
    {
        for (int i = 0; i < SIDE_ITEMS; i++)
        {
            int y = side_item_y(&l, i);
            if (y + 33 > l.my + l.mh - 92)
                break;
            if (mouse_in(l.x + 10, y, l.side_w - 20, 33))
            {
                side_click(i);
                return;
            }
        }
        return;
    }

    /* Details panel buttons. */
    if (l.info_w && mouse_in(l.x + l.w - l.info_w, l.my, l.info_w, l.mh))
    {
        int x = l.x + l.w - l.info_w, pad = 22;
        int bw = (l.info_w - 2 * pad) / 4, by = l.my + 188 + 76;

        for (int i = 0; i < 4; i++)
        {
            int bx = x + pad + i * bw + (bw - 46) / 2;
            if (!mouse_in(bx, by, 46, 46))
                continue;
            if (i == 0 && selected >= 0) open_entry(selected);
            else if (i == 1) share_selected();
            else if (i == 2) copy_selected(1);
            else if (i == 3) open_menu(MENU_MORE, bx - 160, by + 54, win);
        }
        return;
    }

    /* List headings sort. */
    if (view == VIEW_LIST && mouse_in(l.mx, l.my + l.head_h, l.mw, 26))
    {
        int x = l.mx + 20, w = l.mw - 40;
        sort_by = mouse_x >= x + w - 90 ? SORT_SIZE : mouse_x >= x + w - 220 ? SORT_KIND : SORT_NAME;
        return;
    }

    /* Items. */
    int hit = item_at(&l);
    if (hit <= -2)
    {
        /* A folder in an earlier column. */
        int folder = -2 - hit;
        go_to(folder, PLACE_FOLDER);
        return;
    }
    if (hit >= 0)
    {
        unsigned int now = timer_ticks();

        if (hit == last_click_entry && now - last_click_time < DOUBLE_CLICK)
        {
            last_click_entry = -1;
            open_entry(hit);
        }
        else
        {
            if (selected != hit)
                info_for = -2;
            selected = hit;
            confirm_delete = 0;
            status = 0;
            last_click_entry = hit;
            last_click_time = now;
            if (view == VIEW_COLUMNS && matrixfs_is_directory(hit) && place == PLACE_FOLDER)
            {
                last_click_entry = -1;
                go_to(hit, PLACE_FOLDER);
            }
        }
        return;
    }

    /* Empty space: deselect. */
    if (mouse_in(l.mx, l.my + l.head_h, l.mw, l.mh - l.head_h))
    {
        selected = -1;
        confirm_delete = 0;
    }
}
