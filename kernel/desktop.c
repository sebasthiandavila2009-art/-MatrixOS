/*
 * MatrixOS desktop
 *
 * Draws the desktop (wallpaper, top bar, sidebar, widgets, desktop
 * icons, dock) and runs the window manager: opening, focusing,
 * dragging (by the title bar), minimizing (to the dock) and closing
 * app windows, and sending mouse and keyboard events to the right place.
 */
#include "../include/ui.h"

struct window windows[WIN_COUNT] = {
    [APP_FILES]    = { 0, 0, 0, 660, 440, "Files", 0 },
    [APP_TERMINAL] = { 0, 0, 0, 680, 420, "Terminal", 0 },
    [APP_SETTINGS] = { 0, 0, 0, 780, 520, "Settings", 0 },
    [APP_HUB]      = { 0, 0, 0, 440, 360, "Matrix Hub", 0 },
};

/* Bottom to top. */
static int z_order[WIN_COUNT];

/* Message shown at the top of the screen for a few seconds. */
static char banner[96];
static unsigned int banner_until = 0;
static int theme_seen = -1;
static int z_count = 0;

static int needs_redraw = 1;
static int logout_requested = 0;

static int dragging = -1;
static int drag_dx, drag_dy;

static struct text_field search = { 0, "Search MATRIX...", "", 30, 0, 0, 0, 0, 0, 0, 0 };
static int search_focused = 0;

static int calendar_year, calendar_month;
static int today_year, today_month, today_day;
static int clock_minute_shown = -1;

/* Layout, worked out from the screen size in layout(). */
static int sidebar_x, sidebar_y, sidebar_w, sidebar_h;
static int widgets_x, widgets_w;
static int welcome_y, calendar_y, wallpaper_card_y;
static int dock_x, dock_y, dock_w, dock_h;
static int hub_btn_x, search_x, search_w, apps_x;
static int icons_x;

static void layout(void);
static void render(void);

#define SIDEBAR_ITEMS 5
#define SIDEBAR_STEP  58
#define DOCK_ICON     52
#define DOCK_GAP      12
#define DOCK_BUILTIN  3
#define DOCK_MAX      (DOCK_BUILTIN + MAX_APPS)
#define INSTALLED(i)  (100 + (i))        /* dock id for installed app i */
#define DESKTOP_ICONS 5

static const int dock_builtin[DOCK_BUILTIN] = { APP_FILES, APP_TERMINAL, APP_SETTINGS };

/* What's in the dock: built-in apps, then the apps installed on disk. */
static int dock_count(void)
{
    int n = DOCK_BUILTIN + app_count();
    return n > DOCK_MAX ? DOCK_MAX : n;
}

static int dock_item(int i)
{
    return i < DOCK_BUILTIN ? dock_builtin[i] : INSTALLED(i - DOCK_BUILTIN);
}

static int icon_kind(int item)
{
    if (item >= 100)
        return icon_for_app(item - 100);

    return item == APP_FILES ? ICON_FILES
         : item == APP_TERMINAL ? ICON_TERMINAL
         : item == APP_SETTINGS ? ICON_SETTINGS
         : ICON_HUB;
}

/* Close every window, minimized ones too. */
static void close_all(void)
{
    for (int i = 0; i < WIN_COUNT; i++)
        if (windows[i].open)
            window_close(i);
}

/* Is a dock item's window open? */
static int item_open(int item)
{
    if (item >= 100)
        return proc_for_app(item - 100) >= 0;

    return windows[item].open;
}

static int item_minimized(int item)
{
    if (item >= 100)
    {
        int pid = proc_for_app(item - 100);
        return pid >= 0 && windows[WIN_PROC(pid)].minimized;
    }

    return windows[item].minimized;
}

/* Open a built-in app, or launch / focus an installed one. */
void launch_item(int item)
{
    if (item < 100)
    {
        if (item == APP_FILES && !windows[APP_FILES].open)
            files_open_folder(FS_ROOT);
        window_open(item);
        return;
    }

    int pid = proc_for_app(item - 100);

    if (pid >= 0)
    {
        if (windows[WIN_PROC(pid)].open)
            window_open(WIN_PROC(pid));
        return;
    }

    if (proc_launch(item - 100) < 0)
    {
        str_copy(banner, "Couldn't start the app (not enough memory or too many apps open)", sizeof(banner));
        banner_until = timer_ticks() + TIMER_HZ * 4;
    }
}


/* The resolution changed: lay everything out again and keep windows on screen. */
void desktop_screen_changed(void)
{
    layout();

    for (int i = 0; i < WIN_COUNT; i++)
    {
        struct window *w = &windows[i];

        if (w->x + w->w > screen_width - 10) w->x = screen_width - 10 - w->w;
        if (w->y + w->h > screen_height - 10) w->y = screen_height - 10 - w->h;
        if (w->x < 10) w->x = 10;
        if (w->y < 10) w->y = 10;
    }

    if (mouse_x >= screen_width) mouse_x = screen_width - 1;
    if (mouse_y >= screen_height) mouse_y = screen_height - 1;

    needs_redraw = 1;
}

/* Draw everything right now (for long jobs like ping, between steps). */
void desktop_render_now(void)
{
    render();
}

void desktop_request_redraw(void)
{
    needs_redraw = 1;
}

void desktop_logout(void)
{
    logout_requested = 1;
}


/* ========================================
   Windows
   ======================================== */

static void z_remove(int app)
{
    int j = 0;

    for (int i = 0; i < z_count; i++)
    {
        if (z_order[i] != app)
            z_order[j++] = z_order[i];
    }

    z_count = j;
}

static void z_raise(int app)
{
    z_remove(app);
    z_order[z_count++] = app;
}

static int top_window(void)
{
    return z_count ? z_order[z_count - 1] : -1;
}

int window_is_focused(int app)
{
    return top_window() == app && !search_focused;
}

void window_open(int app)
{
    struct window *w = &windows[app];

    w->minimized = 0;

    if (!w->open)
    {
        /* Cascade new windows a little so they don't sit exactly on top. */
        int offset = z_count * 28;

        w->x = (screen_width - w->w) / 2 + 40 + offset;
        w->y = (screen_height - w->h) / 2 - 40 + offset;

        if (w->x + w->w > screen_width - 10) w->x = screen_width - 10 - w->w;
        if (w->y + w->h > screen_height - 10) w->y = screen_height - 10 - w->h;
        if (w->y < 10) w->y = 10;

        w->open = 1;

        if (app == APP_TERMINAL)
            terminal_reset();
    }

    z_raise(app);
    search_focused = 0;
    needs_redraw = 1;
}

void window_close(int app)
{
    /* Closing an app's window ends the app. */
    if (app >= APP_COUNT)
        proc_kill(app - APP_COUNT);

    windows[app].open = 0;
    windows[app].minimized = 0;
    z_remove(app);

    if (dragging == app)
        dragging = -1;

    needs_redraw = 1;
}

void window_minimize(int app)
{
    if (!windows[app].open)
        return;

    windows[app].minimized = 1;
    z_remove(app);

    if (dragging == app)
        dragging = -1;

    needs_redraw = 1;
}

static int minimize_button_hit(struct window *w)
{
    int cx = w->x + w->w - 52;
    int cy = w->y + TITLE_BAR / 2;
    int dx = mouse_x - cx, dy = mouse_y - cy;

    return dx * dx + dy * dy <= 11 * 11;
}

static int close_button_hit(struct window *w)
{
    int cx = w->x + w->w - 26;
    int cy = w->y + TITLE_BAR / 2;
    int dx = mouse_x - cx, dy = mouse_y - cy;

    return dx * dx + dy * dy <= 11 * 11;
}

static void draw_window(int app)
{
    struct window *w = &windows[app];
    int focused = window_is_focused(app);

    ui_glass_strong(w->x, w->y, w->w, w->h, 16);

    /* Title bar. */
    gfx_gradient_v(w->x + 16, w->y + 1, w->w - 32, TITLE_BAR - 1,
                   theme.title_top, theme.title_bottom, 140);
    gfx_fill(w->x + 1, w->y + TITLE_BAR, w->w - 2, 1, theme.divider);

    int title_x = w->x + 18;
    int icon_y = w->y + (TITLE_BAR - 22) / 2;

    if (app >= APP_COUNT)
        gfx_image(title_x, icon_y, app_small_art(app_icon(proc_app(app - APP_COUNT))));
    else if (app == APP_FILES)
        gfx_image(title_x, icon_y, &icon_folder_small);
    else if (app == APP_TERMINAL)
        gfx_mask(title_x, icon_y, &glyph_terminal, 0x7CF0A8, 255);
    else if (app == APP_SETTINGS)
        gfx_mask(title_x, icon_y, &glyph_gear, TEXT_DIM, 255);
    else
        gfx_image(title_x, w->y + (TITLE_BAR - logo_tiny.h) / 2, &logo_tiny);

    title_x += 32;

    gfx_text(&font_ui_bold, title_x, w->y + (TITLE_BAR - font_ui_bold.height) / 2,
             w->title, focused ? TEXT : TEXT_DIM);

    /* Close button. */
    int cx = w->x + w->w - 26, cy = w->y + TITLE_BAR / 2;
    int hover = close_button_hit(w);

    gfx_circle(cx, cy, 8, hover ? 0xFF4D5E : (focused ? 0xE0475A : TEXT_FAINT), 255);
    if (hover)
        gfx_mask(cx - glyph_close.w / 2, cy - glyph_close.h / 2, &glyph_close, WHITE, 230);

    /* Minimize button: tucks the window into the dock. */
    int mx = w->x + w->w - 52;
    int mhover = minimize_button_hit(w);

    gfx_circle(mx, cy, 8, mhover ? 0xFFC23D : (focused ? 0xE8A93A : TEXT_FAINT), 255);
    if (mhover)
        gfx_fill(mx - 4, cy - 1, 8, 2, 0x5A3A00);

    /* Contents, clipped to the window body. */
    gfx_set_clip(w->x + 1, w->y + TITLE_BAR + 1, w->w - 2, w->h - TITLE_BAR - 2);

    if (app >= APP_COUNT)
    {
        /* An app's window: copy what it drew. */
        int cw, ch;
        const char *title;
        const unsigned int *pixels;

        if (proc_window(app - APP_COUNT, &cw, &ch, &title, &pixels))
            gfx_blit(w->x + 1, w->y + TITLE_BAR + 1, cw, ch, pixels);
    }
    else
    {
        switch (app)
        {
        case APP_FILES:    files_draw(w); break;
        case APP_TERMINAL: terminal_draw(w); break;
        case APP_SETTINGS: settings_draw(w); break;
        case APP_HUB:      hub_draw(w); break;
        }
    }

    gfx_reset_clip();
}

static void app_event(int app, struct event *e)
{
    struct window *w = &windows[app];

    if (app >= APP_COUNT)
    {
        /* Translate to the app's own coordinates and queue it. */
        struct app_event ev = { 0, mouse_x - w->x - 1, mouse_y - w->y - TITLE_BAR - 1, 0, 0 };

        switch (e->type)
        {
        case EVENT_PRESS:   ev.type = EVENT_APP_MOUSE_DOWN; break;
        case EVENT_RELEASE: ev.type = EVENT_APP_MOUSE_UP; break;
        case EVENT_MOVE:    ev.type = EVENT_APP_MOUSE_MOVE; break;
        case EVENT_WHEEL:   ev.type = EVENT_APP_WHEEL; ev.wheel = e->wheel; break;
        case EVENT_KEY:     ev.type = EVENT_APP_KEY; ev.key = (unsigned char)e->key; break;
        default: return;
        }

        proc_send_event(app - APP_COUNT, &ev);
        return;
    }

    switch (app)
    {
    case APP_FILES:    files_event(w, e); break;
    case APP_TERMINAL: terminal_event(w, e); break;
    case APP_SETTINGS: settings_event(w, e); break;
    case APP_HUB:      hub_event(w, e); break;
    }
}


/* ========================================
   Layout
   ======================================== */

static void layout(void)
{
    sidebar_x = 22;
    sidebar_y = 96;
    sidebar_w = 58;
    sidebar_h = 24 + SIDEBAR_ITEMS * SIDEBAR_STEP + 10;

    widgets_x = sidebar_x + sidebar_w + 18;
    widgets_w = 240;
    welcome_y = 96;
    calendar_y = welcome_y + 118 + 14;
    wallpaper_card_y = calendar_y + 214 + 14;

    dock_h = 76;
    search_w = 250;
    dock_w = 20 + 56 + 16 + search_w + 16 + 1 + 16
           + dock_count() * DOCK_ICON + (dock_count() - 1) * DOCK_GAP + 22;
    dock_x = (screen_width - dock_w) / 2;
    dock_y = screen_height - dock_h - 26;
    hub_btn_x = dock_x + 20;
    search_x = hub_btn_x + 56 + 16;
    apps_x = search_x + search_w + 16 + 1 + 16;

    search.x = search_x;
    search.y = dock_y + (dock_h - 44) / 2;
    search.w = search_w;
    search.h = 44;

    icons_x = screen_width - 112;
}


/* ========================================
   Desktop pieces
   ======================================== */

static void draw_top_bar(void)
{
    int hour, minute, second;
    char time_text[16], date_text[40], num[8];

    gfx_image(30, 28, &logo_small);
    gfx_text_spaced(&font_brand, 30 + logo_small.w + 14, 26, "MATRIX OS", WHITE, 5);

    rtc_read(&hour, &minute, &second);
    format_clock(time_text, hour, minute, second);

    date_text[0] = 0;

    if (settings_get(SET_SHOW_DATE))
    {
        str_copy(date_text, weekday_short[day_of_week(today_year, today_month, today_day)], 40);
        str_append(date_text, ", ", 40);
        str_append(date_text, month_short[today_month - 1], 40);
        str_append(date_text, " ", 40);
        str_number(num, (unsigned int)today_day);
        str_append(date_text, num, 40);
    }

    const char *name = account_username();
    int name_w = gfx_text_width(&font_ui, name);
    int date_w = date_text[0] ? gfx_text_width(&font_ui, date_text) + 12 : 0;
    int time_w = gfx_text_width(&font_ui, time_text);
    int w = 16 + 22 + 8 + name_w + 18 + 1 + 18 + date_w + time_w + 18;
    int x = screen_width - 24 - w;
    int y = 20;
    int ty = y + (36 - font_ui.height) / 2;

    ui_glass(x, y, w, 36, 18);

    char initial[2];
    str_initial(initial, name);
    gfx_circle(x + 16 + 11, y + 18, 11, avatar_color(), 255);
    gfx_text_centered(&font_small, x + 27, y + 18 - font_small.height / 2, initial, WHITE, 0);

    int cx = gfx_text(&font_ui, x + 16 + 22 + 8, ty, name, TEXT) + 18;
    gfx_fill(cx, y + 9, 1, 18, theme.divider);
    cx += 18;

    if (date_text[0])
        cx = gfx_text(&font_ui, cx, ty, date_text, TEXT) + 12;

    gfx_text(&font_ui, cx, ty, time_text, TEXT);
}

static int sidebar_selected(void)
{
    int top = top_window();

    if (top == APP_FILES) return 1;
    if (top == APP_TERMINAL) return 2;
    if (top == APP_SETTINGS) return 3;
    return 0;
}

static void draw_sidebar(void)
{
    static const struct mask *const glyphs[SIDEBAR_ITEMS] = {
        &glyph_home, &glyph_folder, &glyph_terminal, &glyph_gear, &glyph_power,
    };
    int selected = sidebar_selected();

    ui_glass(sidebar_x, sidebar_y, sidebar_w, sidebar_h, 28);

    for (int i = 0; i < SIDEBAR_ITEMS; i++)
    {
        int bx = sidebar_x + 8;
        int by = sidebar_y + 20 + i * SIDEBAR_STEP;
        int size = 42;

        if (i == SIDEBAR_ITEMS - 1)
            by += 10;        /* log out sits a little apart */

        if (i == selected)
        {
            gfx_round_rect(bx, by, size, size, 12, ACCENT, 255);
            gfx_gradient_v(bx + 12, by + 1, size - 24, size / 2, 0xFFFFFF, ACCENT, 50);
            ui_glow_outline(bx, by, size, size, 12, ACCENT_GLOW);
        }
        else if (mouse_in(bx, by, size, size))
        {
            ui_hover(bx, by, size, size, 12, 26);
        }

        const struct mask *g = glyphs[i];
        gfx_mask(bx + (size - g->w) / 2, by + (size - g->h) / 2, g,
                 i == selected ? WHITE : (i == SIDEBAR_ITEMS - 1 ? DANGER : TEXT), 235);
    }
}

static int sidebar_hit(void)
{
    for (int i = 0; i < SIDEBAR_ITEMS; i++)
    {
        int by = sidebar_y + 20 + i * SIDEBAR_STEP + (i == SIDEBAR_ITEMS - 1 ? 10 : 0);

        if (mouse_in(sidebar_x + 8, by, 42, 42))
            return i;
    }

    return -1;
}

static void draw_welcome_card(void)
{
    int x = widgets_x, y = welcome_y, w = widgets_w, h = 118;
    char line[48], num[12];

    ui_glass(x, y, w, h, 20);

    gfx_text(&font_small, x + 20, y + 18, "Welcome back", TEXT_DIM);
    gfx_text(&font_title, x + 20, y + 36, account_username(), TEXT);

    unsigned int minutes = timer_ticks() / TIMER_HZ / 60;
    str_copy(line, "Up for ", sizeof(line));
    str_number(num, minutes);
    str_append(line, num, sizeof(line));
    str_append(line, minutes == 1 ? " minute" : " minutes", sizeof(line));
    gfx_text(&font_small, x + 20, y + 70, line, TEXT_DIM);

    int saved = matrixfs_disk_status() == 1;
    gfx_circle(x + 24, y + 96, 4, saved ? SUCCESS : WARNING, 255);
    gfx_text(&font_small, x + 34, y + 89,
             saved ? "Files are saved to disk" : "Files are in memory only", TEXT_DIM);

    draw_app_icon(ICON_HUB, x + w - 52 - 16, y + 16, 52);
}

static void draw_calendar_card(void)
{
    int x = widgets_x, y = calendar_y, w = widgets_w, h = 214;
    char title[24], num[4];

    ui_glass(x, y, w, h, 20);

    str_copy(title, month_names[calendar_month - 1], sizeof(title));
    str_append(title, " ", sizeof(title));
    str_number(num, (unsigned int)calendar_year);
    str_append(title, num, sizeof(title));

    gfx_text_centered(&font_ui_bold, x + w / 2, y + 16, title, TEXT, 0);

    int left_hover = mouse_in(x + 12, y + 12, 26, 26);
    int right_hover = mouse_in(x + w - 38, y + 12, 26, 26);
    gfx_mask(x + 18, y + 18, &glyph_left, TEXT, left_hover ? 255 : 150);
    gfx_mask(x + w - 32, y + 18, &glyph_right, TEXT, right_hover ? 255 : 150);

    static const char *const letters[7] = { "S", "M", "T", "W", "T", "F", "S" };
    int col_w = (w - 24) / 7;
    int gx = x + 12;

    for (int i = 0; i < 7; i++)
        gfx_text_centered(&font_small, gx + i * col_w + col_w / 2, y + 46, letters[i], TEXT_DIM, 0);

    int first = day_of_week(calendar_year, calendar_month, 1);
    int days = days_in_month(calendar_year, calendar_month);

    for (int d = 1; d <= days; d++)
    {
        int cell = first + d - 1;
        int cx = gx + (cell % 7) * col_w + col_w / 2;
        int cy = y + 66 + (cell / 7) * 23;
        int today = calendar_year == today_year && calendar_month == today_month &&
                    d == today_day;

        str_number(num, (unsigned int)d);

        if (today)
            gfx_round_rect(cx - 13, cy - 2, 26, 22, 7, ACCENT, 255);

        gfx_text_centered(today ? &font_ui_bold : &font_ui, cx, cy, num, today ? WHITE : TEXT, 0);
    }
}

static void draw_wallpaper_card(void)
{
    int x = widgets_x, y = wallpaper_card_y, w = widgets_w, h = 74;
    int hover = mouse_in(x, y, w, h);

    ui_glass(x, y, w, h, 20);
    if (hover)
        ui_hover(x, y, w, h, 20, 14);

    const unsigned int *thumb = wallpaper_thumbnail(wallpaper_current());

    if (thumb)
    {
        /* Show the 160x90 thumbnail at half size. */
        for (int row = 0; row < 45; row++)
            for (int col = 0; col < 80; col++)
                gfx_fill(x + 14 + col, y + 14 + row, 1, 1,
                         thumb[(row * 2) * WALLPAPER_THUMB_W + col * 2]);
        gfx_round_outline(x + 14, y + 14, 80, 46, 6, 0xFFFFFF, 60);
    }
    else
    {
        gfx_round_rect(x + 14, y + 14, 80, 46, 6, theme.divider, 255);
    }

    gfx_text(&font_ui_bold, x + 108, y + 18, "Wallpaper", TEXT);
    gfx_text(&font_small, x + 108, y + 40,
             wallpaper_count() ? wallpaper_name(wallpaper_current()) : "Default", TEXT_DIM);
    gfx_mask(x + w - 28, y + (h - glyph_right.h) / 2, &glyph_right, TEXT, hover ? 255 : 130);
}

static void draw_center_logo(void)
{
    int cx = screen_width / 2 + 60;
    int y = screen_height / 2 - logo_huge.h / 2 - 60;

    gfx_image(cx - logo_huge.w / 2, y, &logo_huge);
    gfx_text_centered(&font_brand_large, cx, y + logo_huge.h + 24, "MATRIX OS", 0xE6ECF8, 12);
}

/* Desktop icons: the top-level folders from MatrixFS. */
static int desktop_entries[DESKTOP_ICONS];
static int desktop_entry_count = 0;

static void draw_desktop_icons(void)
{
    int all[32];
    int n = matrixfs_list(FS_ROOT, all, 32);

    desktop_entry_count = 0;

    /* Folders first. */
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < n && desktop_entry_count < DESKTOP_ICONS; i++)
            if (matrixfs_is_directory(all[i]) == (pass == 0))
                desktop_entries[desktop_entry_count++] = all[i];

    for (int i = 0; i < desktop_entry_count; i++)
    {
        int entry = desktop_entries[i];
        int y = 96 + i * 104;
        int hover = mouse_in(icons_x, y, 90, 96);

        if (hover)
            gfx_round_rect(icons_x, y - 4, 90, 98, 14, 0xFFFFFF, 22);

        if (matrixfs_is_directory(entry))
            gfx_image(icons_x + (90 - icon_folder.w) / 2, y, &icon_folder);
        else
        {
            gfx_round_rect(icons_x + 26, y + 6, 38, 48, 6, 0xEEF2FF, 255);
            gfx_fill(icons_x + 34, y + 22, 22, 3, 0x8A9AB8);
            gfx_fill(icons_x + 34, y + 30, 22, 3, 0x8A9AB8);
            gfx_fill(icons_x + 34, y + 38, 14, 3, 0x8A9AB8);
        }

        gfx_text_centered(&font_ui, icons_x + 45, y + 62, matrixfs_name(entry), WHITE, 0);
    }
}

static int desktop_icon_hit(void)
{
    for (int i = 0; i < desktop_entry_count; i++)
        if (mouse_in(icons_x, 96 + i * 104, 90, 96))
            return desktop_entries[i];

    return -1;
}

static void draw_dock(void)
{
    gfx_round_rect(dock_x, dock_y, dock_w, dock_h, dock_h / 2, theme.dock, theme.dock_alpha);
    gfx_gradient_v(dock_x + 38, dock_y + 1, dock_w - 76, dock_h / 2, ACCENT_GLOW, theme.dock, 22);
    ui_glow_outline(dock_x, dock_y, dock_w, dock_h, dock_h / 2, ACCENT_GLOW);

    /* Matrix Hub button. */
    int hy = dock_y + (dock_h - 56) / 2;
    int hub_hover = mouse_in(hub_btn_x, hy, 56, 56);

    gfx_round_rect(hub_btn_x, hy, 56, 56, 16, gfx_mix(0x0A1224, ACCENT, hub_hover ? 110 : 70), 255);
    ui_glow_outline(hub_btn_x, hy, 56, 56, 16, ACCENT);
    gfx_image(hub_btn_x + (56 - logo_small.w) / 2, hy + (56 - logo_small.h) / 2, &logo_small);

    /* Search box. */
    gfx_round_rect(search.x, search.y, search.w, search.h, 22, theme.field, theme.light ? 230 : 120);
    gfx_round_outline(search.x, search.y, search.w, search.h, 22,
                      search_focused ? ACCENT_GLOW : theme.edge, search_focused ? 230 : theme.edge_alpha + 5);
    gfx_mask(search.x + 16, search.y + (search.h - glyph_search.h) / 2, &glyph_search, TEXT_DIM, 255);

    int ty = search.y + (search.h - font_ui.height) / 2;

    if (search.text[0] || search_focused)
    {
        int end = gfx_text(&font_ui, search.x + 42, ty, search.text, TEXT);

        if (search_focused)
            gfx_fill(end + 1, search.y + 12, 2, search.h - 24, ACCENT_GLOW);
    }
    else
    {
        gfx_text(&font_ui, search.x + 42, ty, search.placeholder, TEXT_DIM);
    }

    /* Divider. */
    int div_x = search_x + search_w + 16;
    gfx_fill(div_x, dock_y + 18, 1, dock_h - 36, theme.divider);

    /* App icons, with a dot under the ones that are open. */
    for (int i = 0; i < dock_count(); i++)
    {
        int item = dock_item(i);
        int ix = apps_x + i * (DOCK_ICON + DOCK_GAP);
        int iy = dock_y + (dock_h - DOCK_ICON) / 2 - 2;

        if (mouse_in(ix, iy, DOCK_ICON, DOCK_ICON))
            iy -= 3;

        draw_app_icon(icon_kind(item), ix, iy, DOCK_ICON);

        if (item_open(item))
            gfx_circle(ix + DOCK_ICON / 2, dock_y + dock_h - 7, 2, TEXT,
                       item_minimized(item) ? 110 : 230);
    }
}

static int dock_app_hit(void)
{
    for (int i = 0; i < dock_count(); i++)
    {
        int ix = apps_x + i * (DOCK_ICON + DOCK_GAP);

        if (mouse_in(ix, dock_y + 8, DOCK_ICON, dock_h - 16))
            return dock_item(i);
    }

    return -1;
}

static void render(void)
{
    gfx_copy_screen(wallpaper_pixels());

    draw_center_logo();
    draw_top_bar();
    draw_sidebar();
    draw_welcome_card();
    draw_calendar_card();
    draw_wallpaper_card();
    draw_desktop_icons();
    draw_dock();

    for (int i = 0; i < z_count; i++)
        draw_window(z_order[i]);

    /* Message banner (e.g. an app that crashed). */
    if (banner_until && timer_ticks() < banner_until)
    {
        int bw = gfx_text_width(&font_ui, banner) + 56;
        int bx = (screen_width - bw) / 2;

        ui_glass_strong(bx, 18, bw, 40, 20);
        gfx_circle(bx + 22, 38, 5, DANGER, 255);
        gfx_text(&font_ui, bx + 36, 38 - font_ui.height / 2, banner, TEXT);
    }

    graphics_present();
    needs_redraw = 0;
}


/* ========================================
   Search
   ======================================== */

static int starts_with_nocase(const char *text, const char *prefix)
{
    char a[40], b[40];

    str_copy(a, text, sizeof(a));
    str_copy(b, prefix, sizeof(b));
    a[str_len(b) < 39 ? str_len(b) : 39] = 0;
    return b[0] && str_eq_nocase(a, b);
}

static void run_search(void)
{
    static const struct { const char *name; int app; } apps[] = {
        { "Files", APP_FILES }, { "Terminal", APP_TERMINAL },
        { "Settings", APP_SETTINGS }, { "Matrix Hub", APP_HUB },
        { "Hub", APP_HUB }, { "About", APP_HUB }, { "Wallpaper", APP_SETTINGS },
    };

    for (unsigned i = 0; i < sizeof(apps) / sizeof(apps[0]); i++)
    {
        if (starts_with_nocase(apps[i].name, search.text))
        {
            field_clear(&search);
            window_open(apps[i].app);
            return;
        }
    }

    /* An installed app? */
    for (int i = 0; i < app_count(); i++)
    {
        if (starts_with_nocase(app_name(i), search.text))
        {
            field_clear(&search);
            launch_item(100 + i);
            return;
        }
    }

    /* Otherwise, a top-level folder? */
    int all[32];
    int n = matrixfs_list(FS_ROOT, all, 32);

    for (int i = 0; i < n; i++)
    {
        if (matrixfs_is_directory(all[i]) && starts_with_nocase(matrixfs_name(all[i]), search.text))
        {
            field_clear(&search);
            files_open_folder(all[i]);
            window_open(APP_FILES);
            return;
        }
    }
}


/* ========================================
   Events
   ======================================== */

static int window_at_mouse(void)
{
    for (int i = z_count - 1; i >= 0; i--)
    {
        struct window *w = &windows[z_order[i]];

        if (mouse_in(w->x, w->y, w->w, w->h))
            return z_order[i];
    }

    return -1;
}

static void desktop_press(void)
{
    int item = sidebar_hit();

    if (item >= 0)
    {
        switch (item)
        {
        case 0:     /* home: close everything */
            close_all();
            break;
        case 1: files_open_folder(FS_ROOT); window_open(APP_FILES); break;
        case 2: window_open(APP_TERMINAL); break;
        case 3: window_open(APP_SETTINGS); break;
        case 4: logout_requested = 1; break;
        }
        return;
    }

    int hy = dock_y + (dock_h - 56) / 2;

    if (mouse_in(hub_btn_x, hy, 56, 56))
    {
        window_open(APP_HUB);
        return;
    }

    if (mouse_in(search.x, search.y, search.w, search.h))
    {
        search_focused = 1;
        field_click(&search, mouse_x);
        needs_redraw = 1;
        return;
    }

    int dock_hit = dock_app_hit();

    if (dock_hit >= 0)
    {
        launch_item(dock_hit);
        return;
    }

    int entry = desktop_icon_hit();

    if (entry >= 0)
    {
        if (matrixfs_is_directory(entry))
            files_open_folder(entry);
        else
            files_open_folder(FS_ROOT);
        window_open(APP_FILES);
        return;
    }

    /* Calendar arrows. */
    if (mouse_in(widgets_x + 12, calendar_y + 12, 26, 26))
    {
        if (--calendar_month < 1) { calendar_month = 12; calendar_year--; }
        needs_redraw = 1;
        return;
    }

    if (mouse_in(widgets_x + widgets_w - 38, calendar_y + 12, 26, 26))
    {
        if (++calendar_month > 12) { calendar_month = 1; calendar_year++; }
        needs_redraw = 1;
        return;
    }

    if (mouse_in(widgets_x, wallpaper_card_y, widgets_w, 74))
    {
        window_open(APP_SETTINGS);
        return;
    }

    if (search_focused)
    {
        search_focused = 0;
        needs_redraw = 1;
    }
}

static void handle_event(struct event *e)
{
    switch (e->type)
    {
    case EVENT_MOVE:
        if (dragging >= 0)
        {
            struct window *w = &windows[dragging];

            w->x = mouse_x - drag_dx;
            w->y = mouse_y - drag_dy;

            /* Keep the title bar reachable. */
            if (w->y < 0) w->y = 0;
            if (w->y > screen_height - TITLE_BAR) w->y = screen_height - TITLE_BAR;
            if (w->x < 60 - w->w) w->x = 60 - w->w;
            if (w->x > screen_width - 60) w->x = screen_width - 60;
        }

        /* Apps get mouse moves over their own window (for hover effects). */
        {
            int app = window_at_mouse();

            if (app >= APP_COUNT && dragging < 0 &&
                mouse_y >= windows[app].y + TITLE_BAR)
                app_event(app, e);

            /* Built-in apps see moves while the button is held (text selection). */
            else if (mouse_down && dragging < 0 && top_window() >= 0 && top_window() < APP_COUNT)
                app_event(top_window(), e);
        }

        needs_redraw = 1;     /* hover effects */
        break;

    case EVENT_PRESS:
    {
        int app = window_at_mouse();

        if (app < 0)
        {
            desktop_press();
            break;
        }

        struct window *w = &windows[app];

        if (search_focused)
            search_focused = 0;

        z_raise(app);
        needs_redraw = 1;

        if (mouse_y < w->y + TITLE_BAR)
        {
            if (close_button_hit(w))
                window_close(app);
            else if (minimize_button_hit(w))
                window_minimize(app);
            else
            {
                dragging = app;
                drag_dx = mouse_x - w->x;
                drag_dy = mouse_y - w->y;
            }
            break;
        }

        app_event(app, e);
        break;
    }

    case EVENT_RELEASE:
        dragging = -1;

        if (top_window() >= 0)
            app_event(top_window(), e);
        break;

    case EVENT_WHEEL:
    {
        int app = window_at_mouse();

        if (app >= 0)
            app_event(app, e);
        break;
    }

    case EVENT_KEY:
        if (search_focused)
        {
            if (e->key == 27)
                search_focused = 0;
            else if (field_key(&search, e->key))
                run_search();
            needs_redraw = 1;
        }
        else if (top_window() >= 0)
        {
            app_event(top_window(), e);
        }
        break;
    }
}


/* ========================================
   Main loop
   ======================================== */

/* Open windows for apps that made one; close those whose app ended. */
static void sync_app_windows(void)
{
    for (int pid = 0; pid < MAX_PROCS; pid++)
    {
        int win = WIN_PROC(pid);
        struct window *w = &windows[win];
        int cw, ch;
        const char *title;
        const unsigned int *pixels;

        if (proc_window(pid, &cw, &ch, &title, &pixels))
        {
            w->w = cw + 2;
            w->h = ch + TITLE_BAR + 2;
            w->title = title;

            if (!w->open)
                window_open(win);   /* (a minimized window stays minimized) */
        }
        else if (w->open)
        {
            w->open = 0;
            w->minimized = 0;
            z_remove(win);

            if (dragging == win)
                dragging = -1;

            needs_redraw = 1;
        }
    }
}

static void run_apps(void)
{
    /* Theme changed? Apps redraw in the new colours. */
    if (theme_version != theme_seen)
    {
        theme_seen = theme_version;
        proc_broadcast_redraw();
    }

    proc_run_ready();
    sync_app_windows();

    if (proc_take_dirty())
        needs_redraw = 1;

    const char *crash = proc_last_crash();

    if (crash)
    {
        str_copy(banner, crash, sizeof(banner));
        banner_until = timer_ticks() + TIMER_HZ * 5;
        needs_redraw = 1;
    }

    /* Hide the banner when it's time. */
    if (banner_until && timer_ticks() >= banner_until)
    {
        banner_until = 0;
        needs_redraw = 1;
    }
}

static void refresh_date(void)
{
    rtc_read_date(&today_year, &today_month, &today_day);
}

void desktop_run(void)
{
    unsigned int last_frame = 0;

    layout();
    refresh_date();
    calendar_year = today_year;
    calendar_month = today_month;

    close_all();

    field_clear(&search);
    search_focused = 0;
    dragging = -1;
    logout_requested = 0;
    files_reset();
    terminal_reset();

    ui_input_reset();
    cursor_show(mouse_x, mouse_y);
    needs_redraw = 1;

    if (settings_get(SET_SOUNDS))
        sound_chime(SOUND_STARTUP);

    while (!logout_requested)
    {
        struct event e;

        while (ui_next_event(&e))
            handle_event(&e);

        run_apps();

        /* Clock: redraw when the minute (or second, if shown) changes. */
        int h, m, s;
        rtc_read(&h, &m, &s);

        int stamp = settings_get(SET_SECONDS) ? m * 60 + s : m;

        if (stamp != clock_minute_shown)
        {
            clock_minute_shown = stamp;
            refresh_date();
            needs_redraw = 1;
        }

        /* At most ~50 frames a second while the mouse is moving. */
        if (needs_redraw && timer_ticks() - last_frame >= 2)
        {
            render();
            last_frame = timer_ticks();
        }
        else
        {
            ui_wait();
        }
    }

    /* Logging out closes every window and ends every app. */
    close_all();

    for (int pid = 0; pid < MAX_PROCS; pid++)
        proc_kill(pid);
}
