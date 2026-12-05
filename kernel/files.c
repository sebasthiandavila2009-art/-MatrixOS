/*
 * MatrixOS Files app
 *
 * Browse MatrixFS folders, create / rename / delete files and folders,
 * and open text files to read and edit them.
 *
 *   click        select          double-click / Enter   open
 *   wheel        scroll          Backspace (in a list)  go up a folder
 */
#include "../include/ui.h"

#define ROW_H        36
#define TOOLBAR_H    34
#define EDIT_MAX     65535                  /* bigger files open read-only */
#define DOUBLE_CLICK (TIMER_HZ / 2)

static int current_dir = FS_ROOT;
static int entries[256];
static int entry_count = 0;
static int selected = -1;
static int scroll = 0;

static int viewing = -1;                    /* file open in the editor */
static char *edit_text = 0;                /* EDIT_MAX + 1, from the heap */
static int edit_dirty = 0;
static int edit_readonly = 0;

static int renaming = 0;
static struct text_field rename_field = { 0, 0, "", FS_NAME_MAX - 1, 0, 0, 0, 0, 0 };

static int confirm_delete = 0;
static unsigned int confirm_since = 0;

static int last_click_entry = -1;
static unsigned int last_click_time = 0;

static const char *status = 0;


void files_reset(void)
{
    current_dir = FS_ROOT;
    selected = -1;
    scroll = 0;
    viewing = -1;
    renaming = 0;
    confirm_delete = 0;
    status = 0;
}

void files_open_folder(int folder)
{
    files_reset();

    if (matrixfs_is_directory(folder))
        current_dir = folder;
}

static void refresh(void)
{
    int all[256];
    int n = matrixfs_list(current_dir, all, 256);

    entry_count = 0;

    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < n; i++)
            if (matrixfs_is_directory(all[i]) == (pass == 0))
                entries[entry_count++] = all[i];
}



/* ---------- layout ---------- */

struct layout
{
    int x, y, w, h;           /* content area */
    int tool_y;
    int back_x, path_x;
    int new_x, folder_x, rename_x, delete_x;
    int list_y, rows;
};

static void get_layout(struct window *win, struct layout *l)
{
    l->x = win->x + 16;
    l->y = win->y + TITLE_BAR;
    l->w = win->w - 32;
    l->h = win->h - TITLE_BAR;
    l->tool_y = l->y + 12;
    l->back_x = l->x;
    l->path_x = l->x + 44;
    l->delete_x = l->x + l->w - 76;
    l->rename_x = l->delete_x - 8 - 78;
    l->folder_x = l->rename_x - 8 - 98;
    l->new_x = l->folder_x - 8 - 86;
    l->list_y = l->tool_y + TOOLBAR_H + 14;
    l->rows = (win->y + win->h - 16 - l->list_y) / ROW_H;
}

static int at_top(void)
{
    return current_dir == FS_ROOT;
}


/* ---------- drawing ---------- */

static void draw_back_button(int x, int y, int enabled)
{
    int hover = enabled && mouse_in(x, y, 34, 34);

    ui_hover(x, y, 34, 34, 10, hover ? 40 : (enabled ? 20 : 8));
    gfx_mask(x + 10, y + 10, &glyph_left, TEXT, enabled ? 230 : 70);
}

static void draw_editor(struct window *win, struct layout *l)
{
    draw_back_button(l->back_x, l->tool_y, 1);
    gfx_text(&font_ui_bold, l->path_x, l->tool_y + 8, matrixfs_name(viewing), TEXT);

    ui_small_button(l->delete_x - 30, l->tool_y + 1, 106, 32,
                    edit_readonly ? "Read only" : edit_dirty ? "Save" : "Saved", edit_dirty);

    int bx = l->x, by = l->list_y, bw = l->w, bh = win->y + win->h - 16 - by;

    gfx_round_rect(bx, by, bw, bh, 12, theme.field, theme.light ? 255 : 120);
    gfx_round_outline(bx, by, bw, bh, 12, GLASS_EDGE, 40);

    /* Wrap the text into lines that fit, then show the last ones. */
    static int *line_start = 0;              /* 8192 entries, from the heap */

    if (!line_start && !(line_start = kmalloc(8192 * sizeof(int))))
        return;
    int lines = 0;
    int max_w = bw - 32;
    int width = 0;

    line_start[0] = 0;

    int last_space = -1;

    for (int i = 0; edit_text[i] && lines < 8190; i++)
    {
        char ch[2] = { edit_text[i], 0 };

        if (edit_text[i] == '\n')
        {
            line_start[++lines] = i + 1;
            width = 0;
            last_space = -1;
            continue;
        }

        int cw = gfx_text_width(&font_ui, ch);

        if (width + cw > max_w)
        {
            /* Break after the last space on this line if there is one. */
            int brk = last_space >= line_start[lines] ? last_space + 1 : i;

            line_start[++lines] = brk;
            width = 0;

            for (int k = brk; k < i; k++)
            {
                char c2[2] = { edit_text[k], 0 };
                width += gfx_text_width(&font_ui, c2);
            }

            last_space = -1;
        }

        if (edit_text[i] == ' ')
            last_space = i;

        width += cw;
    }

    lines++;

    int visible = (bh - 24) / 20;
    int first = lines > visible ? lines - visible : 0;
    int caret_x = bx + 16, caret_y = by + 14;

    for (int k = first; k < lines; k++)
    {
        char buf[256];
        int s = line_start[k];
        int e = k + 1 < lines ? line_start[k + 1] : str_len(edit_text);
        int n = 0;

        for (int c = s; c < e && n < 255; c++)
            if (edit_text[c] != '\n')
                buf[n++] = edit_text[c];
        buf[n] = 0;

        int y = by + 14 + (k - first) * 20;
        caret_x = gfx_text(&font_ui, bx + 16, y, buf, TEXT);
        caret_y = y;
    }

    if (window_is_focused(APP_FILES))
        gfx_fill(caret_x + 1, caret_y, 2, font_ui.height, ACCENT_GLOW);

    if (!edit_text[0])
        gfx_text(&font_ui, bx + 22, by + 14, "Start typing...", TEXT_FAINT);
}

static void draw_list(struct window *win, struct layout *l)
{
    draw_back_button(l->back_x, l->tool_y, !at_top());

    if (renaming)
    {
        rename_field.x = l->path_x;
        rename_field.y = l->tool_y;
        rename_field.w = l->new_x - 12 - l->path_x;
        rename_field.h = 34;
        field_draw(&rename_field, 1);
    }
    else
    {
        char path[256];

        matrixfs_path(current_dir, path, sizeof(path));

        /* Long paths: keep the end, which is the part that matters. */
        int max_w = l->new_x - 24 - l->path_x;
        const char *shown = path;

        while (shown[1] && gfx_text_width(&font_ui_bold, shown) > max_w)
            shown++;

        gfx_text(&font_ui_bold, l->path_x, l->tool_y + 8, at_top() ? "This MatrixBook" : shown, TEXT);
    }

    int has_sel = selected >= 0;

    ui_small_button(l->new_x, l->tool_y + 1, 86, 32, "New file", 1);
    ui_small_button(l->folder_x, l->tool_y + 1, 98, 32, "New folder", 1);
    ui_small_button(l->rename_x, l->tool_y + 1, 78, 32, "Rename", has_sel);

    if (confirm_delete && has_sel)
    {
        gfx_round_rect(l->delete_x, l->tool_y + 1, 76, 32, 8, DANGER, 220);
        gfx_text_centered(&font_small, l->delete_x + 38, l->tool_y + 17 - font_small.height / 2,
                          "Sure?", WHITE, 0);
    }
    else
    {
        ui_small_button(l->delete_x, l->tool_y + 1, 76, 32, "Delete", has_sel);
    }

    /* Column headings. */
    gfx_text(&font_small, l->x + 50, l->list_y - 4, "Name", TEXT_FAINT);
    gfx_text(&font_small, l->x + l->w - 110, l->list_y - 4, "Kind", TEXT_FAINT);

    int top = l->list_y + 16;
    int rows = (win->y + win->h - 12 - top) / ROW_H;

    if (scroll > entry_count - rows) scroll = entry_count - rows;
    if (scroll < 0) scroll = 0;

    for (int r = 0; r < rows && scroll + r < entry_count; r++)
    {
        int entry = entries[scroll + r];
        int y = top + r * ROW_H;
        int is_dir = matrixfs_is_directory(entry);

        if (entry == selected)
            gfx_round_rect(l->x, y, l->w, ROW_H - 4, 10, ACCENT, 170);
        else if (mouse_in(l->x, y, l->w, ROW_H - 4))
            ui_hover(l->x, y, l->w, ROW_H - 4, 10, 16);

        const struct image *icon = is_dir ? &icon_folder_small : &icon_file_small;
        gfx_image(l->x + 14, y + (ROW_H - 4 - icon->h) / 2, icon);
        gfx_text(&font_ui, l->x + 50, y + (ROW_H - 4 - font_ui.height) / 2,
                 matrixfs_name(entry), entry == selected ? WHITE : TEXT);

        char kind[24];

        if (is_dir)
            str_copy(kind, "Folder", sizeof(kind));
        else
        {
            str_number(kind, (unsigned int)matrixfs_size(entry));
            str_append(kind, " bytes", sizeof(kind));
        }

        gfx_text(&font_small, l->x + l->w - 110, y + (ROW_H - 4 - font_small.height) / 2,
                 kind, entry == selected ? WHITE : TEXT_DIM);
    }

    if (entry_count == 0)
        gfx_text_centered(&font_ui, l->x + l->w / 2, top + 40, "This folder is empty", TEXT_FAINT, 0);

    if (entry_count > rows)
    {
        /* Scroll bar. */
        int track_h = rows * ROW_H - 4;
        int bar_h = track_h * rows / entry_count;
        int bar_y = top + (track_h - bar_h) * scroll / (entry_count - rows);

        gfx_round_rect(l->x + l->w + 4, bar_y, 4, bar_h, 2, TEXT, 90);
    }

    if (status)
        gfx_text(&font_small, l->x + 2, win->y + win->h - 24, status, DANGER);
}

void files_draw(struct window *win)
{
    struct layout l;

    get_layout(win, &l);

    if (confirm_delete && timer_ticks() - confirm_since > TIMER_HZ * 3)
        confirm_delete = 0;

    if (viewing >= 0)
        draw_editor(win, &l);
    else
    {
        refresh();
        draw_list(win, &l);
    }
}


/* ---------- actions ---------- */

static void open_entry(int entry)
{
    if (matrixfs_is_directory(entry))
    {
        current_dir = entry;
        selected = -1;
        scroll = 0;
    }
    else
    {
        if (!edit_text)
            edit_text = kmalloc(EDIT_MAX + 1);

        if (!edit_text)
        {
            status = "Not enough memory to open that";
            return;
        }

        viewing = entry;
        str_copy(edit_text, matrixfs_read(entry), EDIT_MAX + 1);
        edit_readonly = matrixfs_size(entry) > EDIT_MAX;
        edit_dirty = 0;
    }

    renaming = 0;
    confirm_delete = 0;
    status = 0;
}

static void go_back(void)
{
    if (viewing >= 0)
    {
        if (edit_dirty)
            matrixfs_write(viewing, edit_text);     /* don't lose work */
        viewing = -1;
        return;
    }

    if (!at_top())
    {
        current_dir = matrixfs_parent(current_dir);
        selected = -1;
        scroll = 0;
    }
}

/* "Untitled.txt", "Untitled 2.txt", ... */
static void unique_name(char *out, const char *base, const char *ext)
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

        if (matrixfs_find(current_dir, out) < 0)
            return;
    }
}

static void start_rename(void)
{
    if (selected < 0)
        return;

    renaming = 1;
    field_set(&rename_field, matrixfs_name(selected));
}

static void finish_rename(void)
{
    renaming = 0;

    if (selected < 0 || !rename_field.text[0])
        return;

    if (str_eq(rename_field.text, matrixfs_name(selected)))
        return;

    if (!matrixfs_rename(selected, rename_field.text))
        status = "Couldn't rename: that name is taken or protected";
    else
        status = 0;
}

static void create(int folder)
{
    char name[FS_NAME_MAX];
    int index;

    unique_name(name, folder ? "New Folder" : "Untitled", folder ? "" : ".txt");
    index = folder ? matrixfs_create_directory(current_dir, name)
                   : matrixfs_create_file(current_dir, name, "");

    if (index < 0)
    {
        status = "Couldn't create it: the disk is full";
        return;
    }

    selected = index;
    status = 0;
    start_rename();         /* type a name straight away */
}

static void delete_selected(void)
{
    if (selected < 0)
        return;

    if (!confirm_delete)
    {
        confirm_delete = 1;
        confirm_since = timer_ticks();
        return;
    }

    confirm_delete = 0;

    if (matrixfs_delete(selected))
    {
        selected = -1;
        status = 0;
    }
    else
    {
        status = matrixfs_is_protected(selected) || matrixfs_is_directory(selected)
                     ? "Built-in folders (and folders holding them) can't be deleted"
                     : "Couldn't delete that";
    }
}


/* ---------- events ---------- */

void files_event(struct window *win, struct event *e)
{
    struct layout l;

    get_layout(win, &l);
    desktop_request_redraw();

    if (viewing >= 0)
    {
        if (e->type == EVENT_PRESS)
        {
            if (mouse_in(l.back_x, l.tool_y, 34, 34))
                go_back();
            else if (edit_dirty && mouse_in(l.delete_x - 30, l.tool_y, 106, 34))
            {
                if (matrixfs_write(viewing, edit_text))
                    edit_dirty = 0;
                else
                    status = "Couldn't save: the disk is full";
            }
        }
        else if (e->type == EVENT_KEY)
        {
            int n = str_len(edit_text);

            if (e->key == 27)
                go_back();
            else if (edit_readonly)
                ;                       /* too big to edit here */
            else if (e->key == '\b')
            {
                if (n > 0)
                {
                    edit_text[n - 1] = 0;
                    edit_dirty = 1;
                }
            }
            else if ((e->key == '\n' || (e->key >= ' ' && e->key <= '~')) && n < EDIT_MAX)
            {
                edit_text[n] = e->key;
                edit_text[n + 1] = 0;
                edit_dirty = 1;
            }
        }
        return;
    }

    if (e->type == EVENT_WHEEL)
    {
        scroll += e->wheel;
        return;
    }

    if (e->type == EVENT_KEY)
    {
        if (renaming)
        {
            if (e->key == 27)
                renaming = 0;
            else if (field_key(&rename_field, e->key))
                finish_rename();
        }
        else if (e->key == '\n' && selected >= 0)
            open_entry(selected);
        else if (e->key == '\b')
            go_back();
        return;
    }

    if (e->type != EVENT_PRESS)
        return;

    if (renaming && !mouse_in(rename_field.x, rename_field.y, rename_field.w, rename_field.h))
        finish_rename();

    if (mouse_in(l.back_x, l.tool_y, 34, 34)) { go_back(); return; }
    if (mouse_in(l.new_x, l.tool_y, 86, 34)) { create(0); return; }
    if (mouse_in(l.folder_x, l.tool_y, 98, 34)) { create(1); return; }
    if (mouse_in(l.rename_x, l.tool_y, 78, 34)) { start_rename(); return; }
    if (mouse_in(l.delete_x, l.tool_y, 76, 34)) { delete_selected(); return; }

    int top = l.list_y + 16;
    int rows = (win->y + win->h - 12 - top) / ROW_H;

    for (int r = 0; r < rows && scroll + r < entry_count; r++)
    {
        int y = top + r * ROW_H;

        if (!mouse_in(l.x, y, l.w, ROW_H - 4))
            continue;

        int entry = entries[scroll + r];
        unsigned int now = timer_ticks();

        if (entry == last_click_entry && now - last_click_time < DOUBLE_CLICK)
        {
            last_click_entry = -1;
            open_entry(entry);
        }
        else
        {
            selected = entry;
            confirm_delete = 0;
            last_click_entry = entry;
            last_click_time = now;
        }
        return;
    }

    /* Clicked empty space: deselect. */
    if (e->type == EVENT_PRESS && mouse_y > l.list_y)
    {
        selected = -1;
        confirm_delete = 0;
    }
}
