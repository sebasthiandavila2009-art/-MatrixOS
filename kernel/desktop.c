/*
 * MatrixOS desktop
 *
 * Draws the desktop (wallpaper, top bar, sidebar, widgets, dock) and runs
 * the window manager: opening, focusing, dragging (by the title bar),
 * minimizing (to the dock) and closing app windows, and sending mouse and
 * keyboard events to the right place.
 *
 * Drawing is done in two layers: the background (wallpaper, widgets,
 * dock...) is kept in its own picture and only redrawn when something on
 * it changes; windows go on top of it. Only the part of the screen that
 * changed (the "damage") is redrawn and sent to the screen, so moving the
 * mouse or typing in a window doesn't redraw everything.
 */
#include "../include/ui.h"

struct window windows[WIN_COUNT] = {
    [APP_FILES]    = { 0, 0, 0, 1010, 600, "Files", 0, 0, 0, 0, 0, 0 },
    [APP_TERMINAL] = { 0, 0, 0, 680, 420, "Terminal", 0, 0, 0, 0, 0, 0 },
    [APP_SETTINGS] = { 0, 0, 0, 1000, 600, "Settings", 0, 0, 0, 0, 0, 0 },
    [APP_HUB]      = { 0, 0, 0, 440, 360, "Matrix Hub", 0, 0, 0, 0, 0, 0 },
};

/* Bottom to top. */
static int z_order[WIN_COUNT];

/* Message shown at the top of the screen for a few seconds. */
static char banner[96];
static unsigned int banner_until = 0;
static int banner_error = 1;
static int theme_seen = -1;
static int z_count = 0;

static int logout_requested = 0;
static int last_frame_reset = 0;

/* The background layer, and the part of the screen to redraw next. */
static unsigned int *background = 0;
static int background_w = 0, background_h = 0;
static int background_dirty = 1;

/*
 * Damage: the parts of the screen to draw again, as a few rectangles
 * (a ticking clock in one corner and a moving window in another don't
 * make the whole screen between them redraw). The background layer
 * keeps its own list.
 */
#define MAX_RECTS 8
struct rects { int n; int x0[MAX_RECTS], y0[MAX_RECTS], x1[MAX_RECTS], y1[MAX_RECTS]; };
static struct rects dmg, bg_dmg;

static void rects_add(struct rects *r, int x, int y, int w, int h)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > screen_width) w = screen_width - x;
    if (y + h > screen_height) h = screen_height - y;
    if (w <= 0 || h <= 0)
        return;

    int x0 = x, y0 = y, x1 = x + w, y1 = y + h;

    /* Join with any rectangle it touches (or almost touches); repeat while that grows. */
    for (int again = 1; again;)
    {
        again = 0;
        for (int i = 0; i < r->n; i++)
            if (x0 <= r->x1[i] + 24 && r->x0[i] <= x1 + 24 && y0 <= r->y1[i] + 24 && r->y0[i] <= y1 + 24)
            {
                if (r->x0[i] < x0) x0 = r->x0[i];
                if (r->y0[i] < y0) y0 = r->y0[i];
                if (r->x1[i] > x1) x1 = r->x1[i];
                if (r->y1[i] > y1) y1 = r->y1[i];
                r->n--;
                r->x0[i] = r->x0[r->n]; r->y0[i] = r->y0[r->n];
                r->x1[i] = r->x1[r->n]; r->y1[i] = r->y1[r->n];
                again = 1;
                break;
            }
    }

    if (r->n == MAX_RECTS)
    {
        /* Full: everything into one. */
        for (int i = 0; i < r->n; i++)
        {
            if (r->x0[i] < x0) x0 = r->x0[i];
            if (r->y0[i] < y0) y0 = r->y0[i];
            if (r->x1[i] > x1) x1 = r->x1[i];
            if (r->y1[i] > y1) y1 = r->y1[i];
        }
        r->n = 0;
    }
    r->x0[r->n] = x0; r->y0[r->n] = y0; r->x1[r->n] = x1; r->y1[r->n] = y1;
    r->n++;
}

static void damage(int x, int y, int w, int h)
{
    rects_add(&dmg, x, y, w, h);
}

/* ---------- each window's picture, drawn again only when it changes ---------- */

struct wcache { unsigned int *px; int w, h, dirty; };
static struct wcache wcache[WIN_COUNT];

static void all_windows_dirty(void)
{
    for (int i = 0; i < WIN_COUNT; i++)
        wcache[i].dirty = 1;
}

/* Something on the background changed: redraw it, and the whole screen. */
#define redraw_all() redraw_all_at(__LINE__)
static void redraw_all_at(int line)
{
#ifdef RENDER_STATS
    outb(0xE9, 'A'); { char b[8]; int n = 0; do { b[n++] = '0' + line % 10; line /= 10; } while (line); while (n) outb(0xE9, b[--n]); } outb(0xE9, '\n');
#else
    (void)line;
#endif
    background_dirty = 1;
    bg_dmg.n = 0;
    rects_add(&bg_dmg, 0, 0, screen_width, screen_height);
    all_windows_dirty();
    damage(0, 0, screen_width, screen_height);
}

/* A part of the background changed. */
static void redraw_background(int x, int y, int w, int h)
{
    background_dirty = 1;
    rects_add(&bg_dmg, x, y, w, h);
    damage(x, y, w, h);
}

static int needs_render(void)
{
    return dmg.n > 0;
}

static int dragging = -1;
static int drag_dx, drag_dy;
static int drag_start_x, drag_start_y;
static int snap_hint = SNAP_NONE;           /* where a dragged window would snap */
static int resizing = -1;                   /* a window being resized by its corner */
static int resize_dx, resize_dy;
static unsigned int resize_sent = 0;
static int last_title_app = -1;             /* double-click on a title bar */
static unsigned int last_title_click = 0;
static int render_hold = 0;                 /* render() leaves showing it to the caller */

/* The window switcher (Alt + Tab). */
static int switcher_open = 0, switcher_sel = 0, switcher_count = 0;
static int switcher_list[WIN_COUNT];
#define SW_TILE 124

static struct text_field search = { 0, "Search MATRIX...", "", 30, 0, 0, 0, 0, 0, 0, 0 };
static int search_focused = 0;

static int calendar_year, calendar_month;
static int today_year, today_month, today_day;
static int clock_minute_shown = -1;

/* Layout, worked out from the screen size in layout(). */
static int widgets_x, widgets_w;

/* Home-screen widgets: each can be removed, and added back with "Edit widgets". */
enum { WIDGET_DATE, WIDGET_WEATHER, WIDGET_TASKS, WIDGET_CALENDAR, WIDGET_CLOCK, WIDGET_SYSTEM, WIDGET_COUNT };
static const char *const widget_names[WIDGET_COUNT] = { "Date", "Weather", "Tasks", "Calendar", "Clock", "System" };
static int widget_heights[WIDGET_COUNT] = { 88, 146, 0, 214, 176, 150 };
static int widgets_left;                    /* left edge of the leftmost widget column */
#define WIDGETS_TOP (MENU_H + 22)
static int widget_x[WIDGET_COUNT], widget_y[WIDGET_COUNT];      /* -1 = not shown */
static int edit_x, edit_y;                  /* the "Edit widgets" button */
static int picker_open = 0;                 /* the list of widgets to show */
static int picker_x, picker_y;              /* where it opened (it stays put) */
#define EDIT_W     132
#define EDIT_H     32
#define PICKER_W   240
#define PICKER_ROW 40
static int dock_x, dock_y, dock_w, dock_h;
static int apps_x;
static int lock_x = -1000, lock_w = 0;      /* the clock in the menu bar */

static void layout(void);
static void render(void);
static void snap_rect(int kind, int *x, int *y, int *w, int *h);
static void window_place(int app, int x, int y, int w, int h);
static void lock_screen(void);
static void take_screenshot(void);
static void draw_search_box(void);
static int sin1000(int step);
static int cos1000(int step);
static void dock_build(void);
static int tasks_height(void);

#define MENU_H        32
#define DOCK_ICON     54
#define DOCK_SLOT     70
#define DOCK_MAX      20
#define INSTALLED(i)  (100 + (i))        /* dock id for installed app i */

static int dock_items[DOCK_MAX], dock_n;  /* what's in the dock (worked out in dock_build) */
static int dock_slot_x(int i);
static int item_open(int item);
static int item_minimized(int item);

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

/* A message at the top for a few seconds, with a sound. */
static void show_banner(const char *text, const char *sound)
{
    str_copy(banner, text, sizeof(banner));
    banner_until = timer_ticks() + TIMER_HZ * 4;
    banner_error = sound && sound[0] == 'e';
    damage(0, MENU_H, screen_width, 70);
    if (sound)
        sound_effect(sound);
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
        show_banner("Couldn't start the app (not enough memory or too many apps open)", "error");
}


/* The resolution changed: lay everything out again and keep windows on screen. */
void desktop_screen_changed(void)
{
    layout();

    for (int i = 0; i < WIN_COUNT; i++)
    {
        struct window *w = &windows[i];

        if (w->open && w->snap != SNAP_NONE)
        {
            int sx, sy, sw, sh;
            snap_rect(w->snap, &sx, &sy, &sw, &sh);
            window_place(i, sx, sy, sw, sh);
            continue;
        }

        if (w->x + w->w > screen_width - 10) w->x = screen_width - 10 - w->w;
        if (w->y + w->h > screen_height - 10) w->y = screen_height - 10 - w->h;
        if (w->x < 10) w->x = 10;
        if (w->y < 10) w->y = 10;
    }

    if (mouse_x >= screen_width) mouse_x = screen_width - 1;
    if (mouse_y >= screen_height) mouse_y = screen_height - 1;

    redraw_all();
}

/* Draw everything right now (for long jobs like ping, between steps). */
void desktop_render_now(void)
{
    render();
}

void desktop_request_redraw(void)
{
    redraw_all();
}

/* Just one window changed (e.g. a built-in app redrew itself). */
static void damage_window(int app)
{
    if (app < 0 || app >= WIN_COUNT)
        return;

    struct window *w = &windows[app];

    wcache[app].dirty = 1;
    if (w->open && !w->minimized)
        damage(w->x - 2, w->y - 2, w->w + 10, w->h + 14);     /* with its shadow */
}

/* Where a window is (moving it: its picture stays the same). */
static void damage_place(int app)
{
    struct window *w = &windows[app];

    if (app >= 0 && app < WIN_COUNT && w->open && !w->minimized)
        damage(w->x - 2, w->y - 2, w->w + 10, w->h + 14);
}

void desktop_window_changed(int app)
{
    damage_window(app);
}

void desktop_logout(void)
{
    logout_requested = 1;
}


/* ========================================
   Snapping, resizing and animations
   ======================================== */

/* The part of the screen windows can fill: under the top bar. */
#define WORK_X 8
#define WORK_Y (MENU_H + 8)
static int work_w(void) { return screen_width - 2 * WORK_X; }
static int work_h(void) { return screen_height - WORK_Y - 8; }

/* Can this window change size (and how small can it get)? */
static int window_resizable(int app, int *min_w, int *min_h)
{
    switch (app)
    {
    case APP_FILES:    *min_w = 560; *min_h = 380; return 1;
    case APP_TERMINAL: *min_w = 420; *min_h = 240; return 1;
    case APP_SETTINGS: *min_w = 860; *min_h = 580; return 1;
    }

    if (app >= APP_COUNT)
    {
        if (!proc_resizable(app - APP_COUNT, min_w, min_h))
            return 0;
        *min_w += 2;
        *min_h += TITLE_BAR + 2;
        return 1;
    }

    return 0;
}

/* Put a window here at this size (one that can't change size is centred there). */
static void window_place(int app, int x, int y, int w, int h)
{
    struct window *win = &windows[app];
    int min_w, min_h;

    damage_window(app);

    if (window_resizable(app, &min_w, &min_h))
    {
        if (w < min_w) w = min_w;
        if (h < min_h) h = min_h;

        if (app >= APP_COUNT)
            proc_resize(app - APP_COUNT, w - 2, h - TITLE_BAR - 2);     /* it answers with its new size */
        else
        {
            win->w = w;
            win->h = h;
        }

        win->x = x;
        win->y = y;
    }
    else
    {
        win->x = x + (w - win->w) / 2;
        win->y = y + (h - win->h) / 2;
        if (win->y < WORK_Y) win->y = WORK_Y;
        if (win->x < 0) win->x = 0;
    }

    damage_window(app);
}

static void snap_rect(int kind, int *x, int *y, int *w, int *h)
{
    *y = WORK_Y;
    *h = work_h();

    if (kind == SNAP_MAX)
    {
        *x = WORK_X;
        *w = work_w();
    }
    else
    {
        *w = (work_w() - 8) / 2;
        *x = kind == SNAP_LEFT ? WORK_X : WORK_X + work_w() - *w;
    }
}

static void window_snap(int app, int kind)
{
    struct window *w = &windows[app];
    int x, y, sw, sh;

    if (w->snap == SNAP_NONE)
    {
        w->rx = w->x;
        w->ry = w->y;
        w->rw = w->w;
        w->rh = w->h;
    }

    snap_rect(kind, &x, &y, &sw, &sh);
    w->snap = kind;
    window_place(app, x, y, sw, sh);
    redraw_all();
}

/* Back to its size from before it snapped, at x, y. */
static void window_unsnap(int app, int x, int y)
{
    struct window *w = &windows[app];

    if (w->snap == SNAP_NONE)
        return;

    w->snap = SNAP_NONE;
    window_place(app, x, y, w->rw, w->rh);
    redraw_all();
}

static void window_toggle_max(int app)
{
    struct window *w = &windows[app];

    if (w->snap == SNAP_MAX)
        window_unsnap(app, w->rx, w->ry);
    else
        window_snap(app, SNAP_MAX);
}

/* Where a window's icon sits in the dock (it shrinks into it). */
static void dock_icon_spot(int app, int *x, int *y)
{
    int item = app >= APP_COUNT ? INSTALLED(proc_app(app - APP_COUNT)) : app;

    for (int i = 0; i < dock_n; i++)
        if (dock_items[i] == item)
        {
            *x = dock_slot_x(i) + (DOCK_SLOT - DOCK_ICON) / 2;
            *y = dock_y + 10;
            return;
        }

    *x = screen_width / 2 - DOCK_ICON / 2;
    *y = dock_y + 10;
}

static void draw_window(int app);
static void render(void);

/*
 * A window shrinking into its dock icon (minimize), or growing back out of
 * it (restore / open). The window itself isn't in the picture meanwhile:
 * a snapshot of it is scaled along the way.
 */
static void animate_window(int app, int growing)
{
    struct window *w = &windows[app];
    int x0 = w->x, y0 = w->y, w0 = w->w + 8, h0 = w->h + 12;    /* with its shadow */

    if (w0 <= 0 || h0 <= 0)
        return;

    unsigned int *shot = kmalloc((unsigned int)(w0 * h0 * 4));

    if (!shot)
        return;

    /* The snapshot: the background behind it, then the window. */
    for (int row = 0; row < h0; row++)
        for (int col = 0; col < w0; col++)
        {
            int sx = x0 + col, sy = y0 + row;
            shot[row * w0 + col] = background && sx >= 0 && sy >= 0 && sx < background_w && sy < background_h
                                 ? background[sy * background_w + sx] : 0;
        }

    gfx_target(shot, w0, h0);
    w->x = 0;
    w->y = 0;
    draw_window(app);
    w->x = x0;
    w->y = y0;
    gfx_target_screen();

    int ix, iy;
    dock_icon_spot(app, &ix, &iy);

    int px = x0, py = y0, pw = w0, ph = h0;
    const int steps = 10;

    for (int f = 1; f <= steps; f++)
    {
        int t = growing ? steps - f : f;            /* 0 = the window, steps = the icon */
        int e = t * t * 256 / (steps * steps);      /* speeds up toward the dock */
        int gx = x0 + (ix - x0) * e / 256;
        int gy = y0 + (iy - y0) * e / 256;
        int gw = w0 + (DOCK_ICON - w0) * e / 256;
        int gh = h0 + (DOCK_ICON - h0) * e / 256;

        damage(px - 1, py - 1, pw + 2, ph + 2);
        damage(gx - 1, gy - 1, gw + 2, gh + 2);

        int ux0 = px < gx ? px : gx, uy0 = py < gy ? py : gy;
        int ux1 = px + pw > gx + gw ? px + pw : gx + gw;
        int uy1 = py + ph > gy + gh ? py + ph : gy + gh;

        render_hold = 1;
        render();
        render_hold = 0;

        gfx_target_screen();
        gfx_reset_clip();
        gfx_scale(gx, gy, gw, gh, shot, w0, h0);
        graphics_present_rect(ux0 - 1, uy0 - 1, ux1 - ux0 + 2, uy1 - uy0 + 2);

        px = gx; py = gy; pw = gw; ph = gh;
        timer_sleep(1);
    }

    damage(px - 1, py - 1, pw + 2, ph + 2);
    kfree(shot);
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

    if (w->open && w->minimized)
        animate_window(app, 1);                 /* grows back out of the dock */

    w->minimized = 0;

    if (app == APP_HUB)
        w->h = hub_height();

    if (!w->open)
    {
        /* Cascade new windows a little so they don't sit exactly on top. */
        int offset = z_count * 28;

        w->x = (screen_width - w->w) / 2 + 40 + offset;
        w->y = (screen_height - w->h) / 2 - 40 + offset;

        if (w->x + w->w > screen_width - 10) w->x = screen_width - 10 - w->w;
        if (w->y + w->h > screen_height - 10) w->y = screen_height - 10 - w->h;
        if (w->y < 10) w->y = 10;

        /* Below the top bar, if it fits there. */
        if (w->y < WORK_Y + 6 && w->h <= screen_height - WORK_Y - 14)
            w->y = WORK_Y + 6;
        if (w->x < 8) w->x = 8;

        w->open = 1;
        w->snap = SNAP_NONE;
        sound_effect("app_open");

        if (app == APP_TERMINAL)
            terminal_reset();

        animate_window(app, 1);
    }

    z_raise(app);
    search_focused = 0;
    redraw_all();
}

void window_close(int app)
{
    /* Closing an app's window ends the app. */
    if (app >= APP_COUNT)
        proc_kill(app - APP_COUNT);

    if (windows[app].open)
        sound_effect("app_close");

    kfree(wcache[app].px);              /* its picture */
    wcache[app].px = 0;
    windows[app].open = 0;
    windows[app].minimized = 0;
    z_remove(app);

    if (dragging == app)
        dragging = -1;
    if (resizing == app)
        resizing = -1;

    redraw_all();
}

void window_minimize(int app)
{
    if (!windows[app].open || windows[app].minimized)
        return;

    windows[app].minimized = 1;
    z_remove(app);

    if (dragging == app)
        dragging = -1;
    if (resizing == app)
        resizing = -1;

    animate_window(app, 0);                     /* shrinks into the dock */

    redraw_all();
}

static int minimize_button_hit(struct window *w)
{
    int cx = w->x + w->w - 52;
    int cy = w->y + TITLE_BAR / 2;
    int dx = mouse_x - cx, dy = mouse_y - cy;

    return dx * dx + dy * dy <= 11 * 11;
}

static int maximize_button_hit(struct window *w)
{
    int cx = w->x + w->w - 78;
    int cy = w->y + TITLE_BAR / 2;
    int dx = mouse_x - cx, dy = mouse_y - cy;

    return dx * dx + dy * dy <= 11 * 11;
}

/* The bottom-right corner: drag it to resize. */
static int resize_grip_hit(int app)
{
    struct window *w = &windows[app];
    int min_w, min_h;

    return window_resizable(app, &min_w, &min_h) &&
           mouse_in(w->x + w->w - 18, w->y + w->h - 18, 18, 18);
}

static int close_button_hit(struct window *w)
{
    int cx = w->x + w->w - 26;
    int cy = w->y + TITLE_BAR / 2;
    int dx = mouse_x - cx, dy = mouse_y - cy;

    return dx * dx + dy * dy <= 11 * 11;
}

static int drawing_picture = 0;             /* into its own picture: the shadow is added later */

static void draw_window(int app)
{
    struct window *w = &windows[app];
    int focused = window_is_focused(app);

    if (drawing_picture)
    {
        /* The picture starts filled with the window colour. */
        gfx_round_outline(w->x, w->y, w->w, w->h, 16, theme.edge, theme.edge_alpha + 5);
    }
    else
        ui_glass_strong(w->x, w->y, w->w, w->h, 16);

    /* Title bar. */
    gfx_gradient_v(w->x + 16, w->y + 1, w->w - 32, TITLE_BAR - 1,
                   theme.title_top, theme.title_bottom, 140);
    gfx_fill(w->x + 1, w->y + TITLE_BAR, w->w - 2, 1, theme.divider);

    int title_x = w->x + 18;
    int icon_y = w->y + (TITLE_BAR - 22) / 2;

    if (app >= APP_COUNT)
        draw_app_small(app_icon(proc_app(app - APP_COUNT)), title_x, icon_y);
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

    /* Maximize (only windows that can change size). */
    int min_w, min_h;

    if (window_resizable(app, &min_w, &min_h))
    {
        int zx = w->x + w->w - 78;
        int zhover = maximize_button_hit(w);

        gfx_circle(zx, cy, 8, zhover ? 0x4FE07A : (focused ? 0x36B85C : TEXT_FAINT), 255);
        if (zhover)
        {
            gfx_round_outline(zx - 4, cy - 4, 8, 8, 2, 0x0E4020, 255);
            if (w->snap == SNAP_MAX)
                gfx_fill(zx - 2, cy - 2, 4, 4, 0x0E4020);
        }

        /* A little grip in the corner. */
        for (int k = 0; k < 3; k++)
            gfx_line(w->x + w->w - 6 - k * 4, w->y + w->h - 3, w->x + w->w - 3, w->y + w->h - 6 - k * 4,
                     1, TEXT_FAINT, 140);
    }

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
    widgets_w = 300;
    widgets_x = screen_width - 24 - widgets_w;

    /* The dock: pinned apps with their names under them, then Trash. */
    dock_build();
    dock_h = DOCK_ICON + 44;
    dock_w = 14 + dock_n * DOCK_SLOT + 17 + DOCK_SLOT + 14;
    dock_x = (screen_width - dock_w) / 2;
    dock_y = screen_height - dock_h - 10;
    apps_x = dock_x + 14;

    /* The search box (opened from the magnifier in the menu bar). */
    search.w = screen_width < 700 ? screen_width - 40 : 560;
    search.h = 46;
    search.x = (screen_width - search.w) / 2;
    search.y = MENU_H + 18;

    /* Widgets: down the right side, then another column to the left of it. */
    int shown = settings_get(SET_WIDGETS), x = widgets_x, y = WIDGETS_TOP, bottom = dock_y - 18;

    widget_heights[WIDGET_TASKS] = tasks_height();

    for (int i = 0; i < WIDGET_COUNT; i++)
    {
        widget_x[i] = widget_y[i] = -1;
        if (!(shown >> i & 1))
            continue;
        if (y + widget_heights[i] > bottom && y > WIDGETS_TOP)
        {
            x -= widgets_w + 16;
            y = WIDGETS_TOP;
        }
        widget_x[i] = x;
        widget_y[i] = y;
        y += widget_heights[i] + 14;
    }

    if (y + EDIT_H > bottom)
    {
        x -= widgets_w + 16;
        y = WIDGETS_TOP;
    }
    edit_x = x + widgets_w - EDIT_W;
    edit_y = y;
    widgets_left = x;
}


/* ========================================
   Desktop pieces
   ======================================== */






static void draw_calendar_card(void)
{
    int x = widget_x[WIDGET_CALENDAR], y = widget_y[WIDGET_CALENDAR], w = widgets_w, h = 214;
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


/* sin(step * 6 degrees) * 1000, for clock hands (60 steps around). */
static int sin1000(int step)
{
    static const short quarter[16] = {
        0, 105, 208, 309, 407, 500, 588, 669, 743, 809, 866, 914, 951, 978, 995, 1000
    };
    step = ((step % 60) + 60) % 60;
    if (step <= 15) return quarter[step];
    if (step <= 30) return quarter[30 - step];
    if (step <= 45) return -quarter[step - 30];
    return -quarter[60 - step];
}

static int cos1000(int step) { return sin1000(step + 15); }

/* An analog clock with the time and date under it. */
static void draw_clock_card(void)
{
    int x = widget_x[WIDGET_CLOCK], y = widget_y[WIDGET_CLOCK], w = widgets_w, h = 176;
    int hour, minute, second;
    char time_text[16], date_text[40], num[8];

    ui_glass(x, y, w, h, 20);
    rtc_read(&hour, &minute, &second);

    /* The face. */
    int cx = x + 74, cy = y + h / 2, r = 56;
    gfx_circle(cx, cy, r, theme.light ? 0xFFFFFF : 0x0B1222, theme.light ? 255 : 200);
    gfx_round_outline(cx - r, cy - r, 2 * r, 2 * r, r, ACCENT, 160);
    for (int i = 0; i < 12; i++)
    {
        int ox = sin1000(i * 5) * (r - 7) / 1000, oy = -cos1000(i * 5) * (r - 7) / 1000;
        int ix = sin1000(i * 5) * (r - (i % 3 ? 11 : 15)) / 1000, iy = -cos1000(i * 5) * (r - (i % 3 ? 11 : 15)) / 1000;
        gfx_line(cx + ix, cy + iy, cx + ox, cy + oy, i % 3 ? 1 : 2, TEXT_DIM, 255);
    }

    int hstep = (hour % 12) * 5 + minute / 12;
    gfx_line(cx, cy, cx + sin1000(hstep) * (r - 26) / 1000, cy - cos1000(hstep) * (r - 26) / 1000, 4, TEXT, 255);
    gfx_line(cx, cy, cx + sin1000(minute) * (r - 14) / 1000, cy - cos1000(minute) * (r - 14) / 1000, 3, TEXT, 255);
    if (settings_get(SET_SECONDS))
        gfx_line(cx, cy, cx + sin1000(second) * (r - 10) / 1000, cy - cos1000(second) * (r - 10) / 1000, 1, ACCENT, 255);
    gfx_circle(cx, cy, 4, ACCENT, 255);

    /* Digital time and the date. */
    format_clock(time_text, hour, minute, 0);
    if (settings_get(SET_SECONDS))
    {
        /* No seconds here (the hand shows them): drop ":00". */
        int colons = 0;
        for (int i = 0; time_text[i]; i++)
            if (time_text[i] == ':' && ++colons == 2)
            {
                int k = i;
                while (time_text[k + 3])
                {
                    time_text[k] = time_text[k + 3];
                    k++;
                }
                time_text[k] = 0;
                break;
            }
    }
    gfx_text(&font_title, x + 146, y + 52, time_text, TEXT);
    str_copy(date_text, weekday_short[day_of_week(today_year, today_month, today_day)], 40);
    gfx_text(&font_ui_bold, x + 146, y + 92, date_text, ACCENT);
    str_copy(date_text, month_short[today_month - 1], 40);
    str_append(date_text, " ", 40);
    str_number(num, (unsigned int)today_day);
    str_append(date_text, num, 40);
    gfx_text(&font_small, x + 146, y + 116, date_text, TEXT_DIM);
}

/* A bar with a label and how full it is. */
static void meter(int x, int y, int w, const char *label, const char *value, unsigned int used, unsigned int total)
{
    gfx_text(&font_small, x, y, label, TEXT_DIM);
    gfx_text(&font_small, x + w - gfx_text_width(&font_small, value), y, value, TEXT);
    gfx_round_rect(x, y + 20, w, 6, 3, theme.divider, 255);
    int fill = total ? (int)((unsigned long long)used * (unsigned int)w / total) : 0;
    if (fill > w) fill = w;
    if (fill > 0)
        gfx_round_rect(x, y + 20, fill < 6 ? 6 : fill, 6, 3, ACCENT, 255);
}

/* Memory, storage and the internet. */
static void draw_system_card(void)
{
    int x = widget_x[WIDGET_SYSTEM], y = widget_y[WIDGET_SYSTEM], w = widgets_w, h = 150;
    char value[40], num[12];

    ui_glass(x, y, w, h, 20);
    gfx_text(&font_ui_bold, x + 20, y + 16, "System", TEXT);

    unsigned int used, free_bytes;
    memory_heap_stats(&used, &free_bytes);
    str_number(num, used / (1024 * 1024));
    str_copy(value, num, sizeof(value));
    str_append(value, " of ", sizeof(value));
    str_number(num, (used + free_bytes) / (1024 * 1024));
    str_append(value, num, sizeof(value));
    str_append(value, " MB", sizeof(value));
    meter(x + 20, y + 46, w - 40, "Memory", value, used, used + free_bytes);

    int files, max_files;
    unsigned int bytes_used, bytes_total;
    matrixfs_stats(&files, &max_files, &bytes_used, &bytes_total);
    str_number(num, bytes_used >= 1024 * 1024 ? bytes_used / (1024 * 1024) : (bytes_used + 1023) / 1024);
    str_copy(value, num, sizeof(value));
    str_append(value, bytes_used >= 1024 * 1024 ? " MB of " : " KB of ", sizeof(value));
    str_number(num, bytes_total / (1024 * 1024));
    str_append(value, num, sizeof(value));
    str_append(value, " MB", sizeof(value));
    meter(x + 20, y + 82, w - 40, "Storage", value, bytes_used, bytes_total);

    struct app_net_info net;
    net_info(&net);
    gfx_circle(x + 24, y + 128, 4, net.connected ? SUCCESS : net.card ? WARNING : TEXT_FAINT, 255);
    gfx_text(&font_small, x + 34, y + 121,
             net.connected ? "Connected to the internet" : net.card ? "Connecting..." : "No network card", TEXT_DIM);
}

/* ========================================
   The dock
   ======================================== */

/* Dock items: a built-in window (< 100), an installed app (100 + index),
   or one of these. */
#define ITEM_MAIL      200
#define ITEM_CALENDAR  201
#define ITEM_MCLOUD    202
#define ITEM_TRASH     203

static const struct { const char *label; int kind; int app_icon; int item; } pinned[] = {
    { "Matrix Hub", ICON_HUB,      0,                 APP_HUB },
    { "Files",      ICON_FILES,    0,                 APP_FILES },
    { "Web",        ICON_WEB,      APP_ICON_WEB,      -1 },
    { "Mail",       ICON_MAIL,     0,                 ITEM_MAIL },
    { "Calendar",   ICON_CALENDAR, 0,                 ITEM_CALENDAR },
    { "Notes",      ICON_NOTES,    APP_ICON_NOTES,    -1 },
    { "Photos",     ICON_PHOTOS,   APP_ICON_PHOTOS,   -1 },
    { "Media",      ICON_VIDEOS,   APP_ICON_VIDEOS,   -1 },
    { "Music",      ICON_MUSIC,    APP_ICON_MUSIC,    -1 },
    { "Settings",   ICON_SETTINGS, 0,                 APP_SETTINGS },
    { "Mcloud",     ICON_MCLOUD,   0,                 ITEM_MCLOUD },
};
#define PINNED (int)(sizeof(pinned) / sizeof(pinned[0]))

static int dock_kinds[DOCK_MAX];
static const char *dock_labels[DOCK_MAX];

static int installed_with_icon(int icon)
{
    for (int i = 0; i < app_count(); i++)
        if ((int)app_icon(i) == icon)
            return i;
    return -1;
}

/* Pinned apps, then anything else that's open (Terminal, Calculator...). */
static void dock_build(void)
{
    dock_n = 0;

    for (int i = 0; i < PINNED && dock_n < DOCK_MAX; i++)
    {
        int item = pinned[i].item;

        if (item < 0)
        {
            int k = installed_with_icon(pinned[i].app_icon);
            if (k < 0)
                continue;
            item = INSTALLED(k);
        }

        dock_items[dock_n] = item;
        dock_kinds[dock_n] = pinned[i].kind;
        dock_labels[dock_n] = pinned[i].label;
        dock_n++;
    }

    for (int item = 0; item < APP_COUNT + MAX_APPS && dock_n < DOCK_MAX; item++)
    {
        int id = item < APP_COUNT ? item : INSTALLED(item - APP_COUNT);
        int in_dock = 0;

        if (item >= APP_COUNT && item - APP_COUNT >= app_count())
            break;

        for (int i = 0; i < dock_n; i++)
            if (dock_items[i] == id)
                in_dock = 1;

        if (in_dock || !item_open(id))
            continue;

        dock_items[dock_n] = id;
        dock_kinds[dock_n] = id >= 100 ? icon_for_app(id - 100) : id == APP_TERMINAL ? ICON_TERMINAL : ICON_GENERIC;
        dock_labels[dock_n] = id >= 100 ? app_name(id - 100) : id == APP_TERMINAL ? "Terminal" : "";
        dock_n++;
    }
}

/* Left edge of dock slot i (i == dock_n is Trash, after a divider). */
static int dock_slot_x(int i)
{
    return apps_x + i * DOCK_SLOT + (i >= dock_n ? 17 : 0);
}

static void draw_dock(void)
{
    gfx_round_rect(dock_x, dock_y, dock_w, dock_h, 26, theme.dock, theme.dock_alpha);
    gfx_gradient_v(dock_x + 30, dock_y + 1, dock_w - 60, dock_h / 2, ACCENT_GLOW, theme.dock, 22);
    ui_glow_outline(dock_x, dock_y, dock_w, dock_h, 26, ACCENT_GLOW);

    for (int i = 0; i <= dock_n; i++)
    {
        int trash = i == dock_n;
        int sx = dock_slot_x(i);
        int ix = sx + (DOCK_SLOT - DOCK_ICON) / 2;
        int iy = dock_y + 10;
        const char *label = trash ? "Trash" : dock_labels[i];

        if (mouse_in(sx, dock_y + 4, DOCK_SLOT, dock_h - 8))
            iy -= 3;

        draw_app_icon(trash ? ICON_TRASH : dock_kinds[i], ix, iy, DOCK_ICON);

        char text[16];
        str_copy(text, label, sizeof(text));
        while (text[0] && gfx_text_width(&font_small, text) > DOCK_SLOT - 4)
            text[str_len(text) - 1] = 0;
        gfx_text_centered(&font_small, sx + DOCK_SLOT / 2, dock_y + 10 + DOCK_ICON + 5, text, TEXT, 0);

        if (!trash && item_open(dock_items[i]))
            gfx_circle(sx + DOCK_SLOT / 2, dock_y + dock_h - 6, 2, ACCENT_GLOW,
                       item_minimized(dock_items[i]) ? 110 : 255);
    }

    int div_x = dock_slot_x(dock_n) - 9;
    gfx_fill(div_x, dock_y + 16, 1, dock_h - 32, theme.divider);
}

/* Dock slot under the mouse: 0..dock_n-1, dock_n = Trash, -1 = none. */
static int dock_slot_hit(void)
{
    if (!mouse_in(dock_x, dock_y, dock_w, dock_h))
        return -1;

    for (int i = 0; i <= dock_n; i++)
        if (mouse_in(dock_slot_x(i), dock_y + 4, DOCK_SLOT, dock_h - 8))
            return i;

    return -1;
}

static void open_folder_named(const char *path)
{
    int f = matrixfs_resolve(FS_ROOT, path);

    if (f < 0 && path[0] == '/')
        f = matrixfs_create_directory(FS_ROOT, path + 1);
    files_open_folder(f >= 0 ? f : FS_ROOT);
    window_open(APP_FILES);
}

static void dock_launch(int slot)
{
    if (slot == dock_n)
    {
        open_folder_named("/Trash");
        return;
    }

    int item = dock_items[slot];

    if (item == ITEM_MAIL || item == ITEM_MCLOUD || item == ITEM_CALENDAR)
    {
        show_banner(item == ITEM_MAIL ? "Mail is coming soon"
                  : item == ITEM_CALENDAR ? "Calendar is coming soon"
                  : "Mcloud is coming soon", "notification");
        return;
    }

    launch_item(item);
}


/* ========================================
   The menu bar
   ======================================== */

enum { MENU_MATRIX, MENU_FILE, MENU_EDIT, MENU_VIEW, MENU_GO, MENU_WINDOW, MENU_HELP, MENU_COUNT };
static const char *const menu_titles[MENU_COUNT] = { "", "File", "Edit", "View", "Go", "Window", "Help" };
static const char *const menu_rows[MENU_COUNT][8] = {
    { "About MATRIX OS", "System Settings...", "-", "Lock Screen", "Log Out", "-", "Restart", "Shut Down" },
    { "New Files Window", "New Terminal", "-", "Take Screenshot", "-", "Close Window", 0 },
    { "Search", "Edit Widgets", "-", "Change Wallpaper", 0 },
    { "Show Seconds", "Show Date", "-", "Next Wallpaper", 0 },
    { "Home", "Documents", "Downloads", "Pictures", "Music", "Videos", "-", "Trash" },
    { "Minimize", "Zoom", "-", "Show Desktop", "Close All", 0 },
    { "Keyboard Shortcuts", "About MATRIX OS", 0 },
};
static int menu_x[MENU_COUNT], menu_w[MENU_COUNT];
static int menu_open = -1;
static int status_x[4];                 /* search, cloud, Wi-Fi, battery */
#define MENU_ROW   30
#define MENU_PANEL 230

static int menu_row_count(int m)
{
    int n = 0;
    while (n < 8 && menu_rows[m][n])
        n++;
    return n;
}

static int menu_row_y(int m, int row)
{
    int y = MENU_H + 6 + 6;
    for (int i = 0; i < row; i++)
        y += menu_rows[m][i][0] == '-' ? 9 : MENU_ROW;
    return y;
}

static int menu_panel_h(int m)
{
    return menu_row_y(m, menu_row_count(m)) - (MENU_H + 6) + 6;
}

static int menu_panel_x(int m)
{
    int x = menu_x[m];
    return x + MENU_PANEL > screen_width - 8 ? screen_width - 8 - MENU_PANEL : x;
}

static int menu_check(int m, int row)
{
    if (m == MENU_VIEW && row == 0) return settings_get(SET_SECONDS);
    if (m == MENU_VIEW && row == 1) return settings_get(SET_SHOW_DATE);
    return 0;
}

/* A Wi-Fi sign: quarter rings around (cx, cy). */
static void draw_wifi(int cx, int cy, color_t c, int alpha)
{
    for (int y = cy - 13; y <= cy; y++)
        for (int x = cx - 13; x <= cx + 13; x++)
        {
            int dx = x - cx, dy = cy - y, d2 = dx * dx + dy * dy;
            if (dy < (dx < 0 ? -dx : dx) * 8 / 10)
                continue;
            int on = d2 <= 3 * 3 || (d2 >= 6 * 6 && d2 <= 8 * 8) || (d2 >= 11 * 11 && d2 <= 13 * 13);
            if (on)
                gfx_blend(x, y, 1, 1, c, alpha);
        }
}

static void draw_cloud(int x, int y, int w, color_t c, int alpha)
{
    int h = w * 6 / 10;
    gfx_circle(x + w * 30 / 100, y + h * 62 / 100, h * 34 / 100, c, alpha);
    gfx_circle(x + w * 55 / 100, y + h * 45 / 100, h * 45 / 100, c, alpha);
    gfx_circle(x + w * 76 / 100, y + h * 66 / 100, h * 30 / 100, c, alpha);
    gfx_round_rect(x + w * 12 / 100, y + h * 60 / 100, w * 76 / 100, h * 38 / 100, h * 18 / 100, c, alpha);
}

static void draw_menu_bar(void)
{
    gfx_blend(0, 0, screen_width, MENU_H, theme.light ? 0xF4F6FA : 0x050A16, theme.light ? 200 : 150);
    gfx_blend(0, MENU_H - 1, screen_width, 1, 0xFFFFFF, theme.light ? 60 : 22);

    int ty = (MENU_H - font_ui.height) / 2;
    int x = 12;

    /* The M (Matrix menu) and the name. */
    menu_x[MENU_MATRIX] = x - 4;
    menu_w[MENU_MATRIX] = logo_tiny.w + 12;
    if (menu_open == MENU_MATRIX || mouse_in(menu_x[0], 4, menu_w[0], MENU_H - 8))
        gfx_round_rect(menu_x[0], 4, menu_w[0], MENU_H - 8, 6, 0xFFFFFF, menu_open == MENU_MATRIX ? 40 : 22);
    gfx_image(x + 2, (MENU_H - logo_tiny.h) / 2, &logo_tiny);
    x += logo_tiny.w + 18;
    x = gfx_text_spaced(&font_ui_bold, x, ty, "MATRIX OS", TEXT, 2) + 22;

    for (int m = 1; m < MENU_COUNT; m++)
    {
        int w = gfx_text_width(&font_ui, menu_titles[m]);
        menu_x[m] = x - 9;
        menu_w[m] = w + 18;
        if (menu_open == m || (menu_open >= 0 && 0) || mouse_in(menu_x[m], 4, menu_w[m], MENU_H - 8))
            gfx_round_rect(menu_x[m], 4, menu_w[m], MENU_H - 8, 6, 0xFFFFFF, menu_open == m ? 40 : 22);
        gfx_text(&font_ui, x, ty, menu_titles[m], TEXT);
        x += w + 22;
    }

    /* Right side: date and time, battery, Wi-Fi, cloud, search. */
    int hour, minute, second;
    char time_text[16], date_text[40], num[8];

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

    int rx = screen_width - 16 - gfx_text_width(&font_ui, time_text);
    gfx_text(&font_ui, rx, ty, time_text, TEXT);
    if (date_text[0])
    {
        rx -= 12 + gfx_text_width(&font_ui, date_text);
        gfx_text(&font_ui, rx, ty, date_text, TEXT);
    }
    lock_x = rx - 6;
    lock_w = screen_width - lock_x;

    /* Battery: 100% (a desktop computer is always plugged in). */
    rx -= 22 + gfx_text_width(&font_ui, "100%");
    gfx_text(&font_ui, rx, ty, "100%", TEXT);
    rx -= 34;
    status_x[3] = rx - 4;
    gfx_round_outline(rx, MENU_H / 2 - 6, 25, 12, 3, TEXT, 220);
    gfx_round_rect(rx + 2, MENU_H / 2 - 4, 21, 8, 2, TEXT, 240);
    gfx_round_rect(rx + 26, MENU_H / 2 - 2, 2, 5, 1, TEXT, 200);

    struct app_net_info net;
    net_info(&net);
    rx -= 36;
    status_x[2] = rx - 4;
    draw_wifi(rx + 13, MENU_H / 2 + 6, TEXT, net.connected ? 235 : 90);

    rx -= 38;
    status_x[1] = rx - 4;
    draw_cloud(rx, MENU_H / 2 - 9, 28, TEXT, 210);
    draw_cloud(rx + 3, MENU_H / 2 - 9 + 2, 22, theme.light ? 0xF4F6FA : 0x0A1226, 255);

    rx -= 34;
    status_x[0] = rx - 4;
    if (search_focused || mouse_in(status_x[0], 4, 28, MENU_H - 8))
        gfx_round_rect(status_x[0], 4, 28, MENU_H - 8, 6, 0xFFFFFF, search_focused ? 40 : 22);
    gfx_mask(rx + 10 - glyph_search.w / 2, (MENU_H - glyph_search.h) / 2, &glyph_search, TEXT, 255);
}

/* The open menu's list, drawn on top of everything else on the desktop. */
static void draw_menu_panel(void)
{
    if (menu_open < 0)
        return;

    int m = menu_open, px = menu_panel_x(m), py = MENU_H + 6, ph = menu_panel_h(m);

    ui_glass_strong(px, py, MENU_PANEL, ph, 12);

    for (int r = 0; r < menu_row_count(m); r++)
    {
        int ry = menu_row_y(m, r);
        const char *label = menu_rows[m][r];

        if (label[0] == '-')
        {
            gfx_fill(px + 12, ry + 4, MENU_PANEL - 24, 1, theme.divider);
            continue;
        }

        if (mouse_in(px + 6, ry, MENU_PANEL - 12, MENU_ROW))
            gfx_round_rect(px + 6, ry, MENU_PANEL - 12, MENU_ROW, 7, ACCENT, 255);

        int hot = mouse_in(px + 6, ry, MENU_PANEL - 12, MENU_ROW);
        gfx_text(&font_ui, px + 30, ry + (MENU_ROW - font_ui.height) / 2, label, hot ? WHITE : TEXT);
        if (menu_check(m, r))
            gfx_mask(px + 10, ry + (MENU_ROW - glyph_check.h) / 2, &glyph_check, hot ? WHITE : TEXT, 255);
    }
}

/* Which row of the open menu is under the mouse (-1 none, -2 outside). */
static int menu_row_hit(void)
{
    if (menu_open < 0)
        return -2;

    int m = menu_open, px = menu_panel_x(m);

    if (!mouse_in(px, MENU_H + 6, MENU_PANEL, menu_panel_h(m)))
        return -2;

    for (int r = 0; r < menu_row_count(m); r++)
        if (menu_rows[m][r][0] != '-' && mouse_in(px + 6, menu_row_y(m, r), MENU_PANEL - 12, MENU_ROW))
            return r;
    return -1;
}

static int menu_title_hit(void)
{
    if (mouse_y >= MENU_H)
        return -1;
    for (int m = 0; m < MENU_COUNT; m++)
        if (mouse_in(menu_x[m], 0, menu_w[m], MENU_H))
            return m;
    return -1;
}

static void damage_menu(void)
{
    damage(0, 0, screen_width, MENU_H);
    if (menu_open >= 0)
        damage(menu_panel_x(menu_open) - 4, MENU_H, MENU_PANEL + 8, menu_panel_h(menu_open) + 14);
}

static void set_menu(int m)
{
    damage_menu();
    redraw_background(0, 0, screen_width, MENU_H);
    menu_open = m;
    damage_menu();
}

static void open_picker(void);

static void menu_action(int m, int row)
{
    const char *label = menu_rows[m][row];
    int top = top_window();

    set_menu(-1);
    sound_effect("button_click");

    switch (m)
    {
    case MENU_MATRIX:
        if (row == 0) window_open(APP_HUB);
        else if (row == 1) window_open(APP_SETTINGS);
        else if (row == 3) lock_screen();
        else if (row == 4) logout_requested = 1;
        else if (row == 6) power_restart();
        else if (row == 7) power_off();
        break;

    case MENU_FILE:
        if (row == 0) { files_open_folder(FS_ROOT); window_open(APP_FILES); }
        else if (row == 1) window_open(APP_TERMINAL);
        else if (row == 3) take_screenshot();
        else if (row == 5 && top >= 0) window_close(top);
        break;

    case MENU_EDIT:
        if (row == 0) { search_focused = 1; redraw_all(); }
        else if (row == 1) open_picker();
        else if (row == 3) window_open(APP_SETTINGS);
        break;

    case MENU_VIEW:
        if (row == 0) settings_set(SET_SECONDS, !settings_get(SET_SECONDS));
        else if (row == 1) settings_set(SET_SHOW_DATE, !settings_get(SET_SHOW_DATE));
        else if (row == 3 && wallpaper_count())
            wallpaper_set((wallpaper_current() + 1) % wallpaper_count());
        clock_minute_shown = -1;
        redraw_all();
        break;

    case MENU_GO:
        if (row == 0) { files_open_folder(FS_ROOT); window_open(APP_FILES); }
        else
        {
            char path[24] = "/";
            str_append(path, label, sizeof(path));
            open_folder_named(path);
        }
        break;

    case MENU_WINDOW:
        if (row == 0 && top >= 0) window_minimize(top);
        else if (row == 1 && top >= 0) window_toggle_max(top);
        else if (row == 3)
        {
            for (int i = 0; i < WIN_COUNT; i++)
                if (windows[i].open && !windows[i].minimized)
                    window_minimize(i);
        }
        else if (row == 4) close_all();
        break;

    case MENU_HELP:
        if (row == 0)
            show_banner("Alt+Tab switches windows  -  Print Screen saves a screenshot  -  drag a window to an edge to snap it", "notification");
        else
            window_open(APP_HUB);
        break;
    }
}


/* ========================================
   Widgets
   ======================================== */

/* The day and date. */
static void draw_date_card(void)
{
    int x = widget_x[WIDGET_DATE], y = widget_y[WIDGET_DATE], w = widgets_w, h = widget_heights[WIDGET_DATE];
    char text[40], num[8];

    ui_glass(x, y, w, h, 20);

    str_copy(text, weekday_short[day_of_week(today_year, today_month, today_day)], sizeof(text));
    for (int i = 0; text[i]; i++)
        if (text[i] >= 'a' && text[i] <= 'z')
            text[i] -= 32;
    gfx_text(&font_small, x + 22, y + 16, text, TEXT_DIM);

    str_copy(text, month_short[today_month - 1], sizeof(text));
    str_append(text, " ", sizeof(text));
    str_number(num, (unsigned int)today_day);
    str_append(text, num, sizeof(text));
    str_append(text, ", ", sizeof(text));
    str_number(num, (unsigned int)today_year);
    str_append(text, num, sizeof(text));
    gfx_text(&font_title, x + 22, y + 36, text, TEXT);

    /* A little calendar sign. */
    int cx = x + w - 62, cy = y + (h - 36) / 2;
    gfx_round_outline(cx, cy, 40, 36, 7, TEXT, 230);
    gfx_round_outline(cx + 1, cy + 1, 38, 34, 6, TEXT, 120);
    gfx_fill(cx + 2, cy + 10, 36, 2, TEXT);
    gfx_fill(cx + 11, cy - 3, 2, 7, TEXT);
    gfx_fill(cx + 27, cy - 3, 2, 7, TEXT);
    for (int r = 0; r < 2; r++)
        for (int c = 0; c < 4; c++)
            gfx_round_rect(cx + 7 + c * 7, cy + 16 + r * 7, 4, 4, 1, TEXT, 230);
}

/* ---------- the weather (from open-meteo.com, every half hour) ---------- */

static struct
{
    char place[32];
    char lat[12], lon[12];
    int have;                   /* got a forecast */
    int temp, high, low, code;
    int fetch_id;
    unsigned int next_try;      /* ticks */
    int tries;                  /* odd tries use https */
    int failed;
    int celsius;
} weather = { "Puerto Rico", "18.2208", "-66.5901", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

/* Finding a place (Settings > Weather): open-meteo's place search, or a guess from the internet address. */
static struct
{
    int fetch_id;
    int locate;                 /* 1: the "use my location" lookup */
    int status;                 /* 0 nothing, 1 searching, 2 results, 3 nothing found, 4 couldn't reach it */
    int count;
    char name[5][32], detail[5][64], lat[5][12], lon[5][12];
} wsearch = { 0, 0, 0, 0, { { 0 } }, { { 0 } }, { { 0 } }, { { 0 } } };

static const char *weather_text(int code)
{
    if (code == 0) return "Clear";
    if (code == 1) return "Mostly Sunny";
    if (code == 2) return "Partly Cloudy";
    if (code == 3) return "Cloudy";
    if (code == 45 || code == 48) return "Fog";
    if (code >= 51 && code <= 57) return "Drizzle";
    if ((code >= 61 && code <= 67) || (code >= 80 && code <= 82)) return "Rain";
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return "Snow";
    if (code >= 95) return "Thunderstorms";
    return "Cloudy";
}

static int str_starts(const char *s, const char *prefix)
{
    while (*prefix)
        if (*s++ != *prefix++)
            return 0;
    return 1;
}

/* Text with a small degree ring after it. */
static int text_degrees(const struct font *f, int x, int y, const char *text, color_t c)
{
    int end = gfx_text(f, x, y, text, c);
    int r = f->height >= 40 ? 5 : 2;
    int cy = y + f->height / 5 + r;
    gfx_round_outline(end + 1, cy - r, 2 * r + 1, 2 * r + 1, r, c, 255);
    if (r > 2)
        gfx_round_outline(end + 2, cy - r + 1, 2 * r - 1, 2 * r - 1, r - 1, c, 200);
    return end + 2 * r + 4;
}

/* The number after "key": in a JSON object (first one after `from`). */
static int json_number(const char *json, const char *from, const char *key, int *out)
{
    const char *p = json;

    if (from)
    {
        while (*p && !str_starts(p, from))
            p++;
        if (!*p)
            return 0;
    }

    int kl = str_len(key);
    for (; *p; p++)
    {
        if (*p == '"' && str_starts(p + 1, key) && p[1 + kl] == '"' && p[2 + kl] == ':')
        {
            p += 3 + kl;
            while (*p == '[' || *p == ' ')
                p++;
            int neg = *p == '-', v = 0, frac = 0, any = 0;
            if (neg) p++;
            while (*p >= '0' && *p <= '9') { v = v * 10 + (*p++ - '0'); any = 1; }
            if (*p == '.' && p[1] >= '0' && p[1] <= '9')
                frac = p[1] - '0';
            if (!any)
                return 0;
            if (frac >= 5) v++;
            *out = neg ? -v : v;
            return 1;
        }
    }
    return 0;
}

static void weather_load_place(void)
{
    const char *t = matrixfs_read(matrixfs_resolve(FS_ROOT, "/System/Weather.txt"));

    /* "Place|latitude|longitude" */
    if (!t || !t[0])
        return;

    char parts[4][32];
    int k = 0, n = 0;
    for (int i = 0; t[i] && t[i] != '\n' && k < 4; i++)
    {
        if (t[i] == '|') { parts[k][n] = 0; k++; n = 0; if (k == 4) break; continue; }
        if (n < 31) parts[k][n++] = t[i];
    }
    if (k == 4) k = 3;
    else if (k >= 2) parts[k][n] = 0;
    if (k >= 2)
    {
        str_copy(weather.place, parts[0], sizeof(weather.place));
        str_copy(weather.lat, parts[1], sizeof(weather.lat));
        str_copy(weather.lon, parts[2], sizeof(weather.lon));
        weather.celsius = k >= 3 && parts[3][0] == 'C';
    }
}

/* ---- Settings > Weather ---- */

const char *weather_place(void) { return weather.place; }
int weather_celsius(void) { return weather.celsius; }
int weather_search_status(void) { return wsearch.status; }
int weather_result_count(void) { return wsearch.status == 2 ? wsearch.count : 0; }
const char *weather_result_name(int i) { return wsearch.name[i]; }
const char *weather_result_detail(int i) { return wsearch.detail[i]; }

static void weather_save(void)
{
    char t[96];
    str_copy(t, weather.place, sizeof(t));
    str_append(t, "|", sizeof(t));
    str_append(t, weather.lat, sizeof(t));
    str_append(t, "|", sizeof(t));
    str_append(t, weather.lon, sizeof(t));
    str_append(t, weather.celsius ? "|C\n" : "|F\n", sizeof(t));

    int sys = matrixfs_resolve(FS_ROOT, "/System");
    if (sys >= 0)
    {
        int f = matrixfs_find(sys, "Weather.txt");
        if (f < 0)
            matrixfs_create_file(sys, "Weather.txt", t);
        else
            matrixfs_write(f, t);
    }

    /* A new forecast now. */
    weather.have = 0;
    weather.failed = 0;
    weather.tries = 0;
    weather.next_try = 0;
    if (widget_x[WIDGET_WEATHER] >= 0)
        redraw_background(widget_x[WIDGET_WEATHER] - 12, widget_y[WIDGET_WEATHER] - 12,
                          widgets_w + 24, widget_heights[WIDGET_WEATHER] + 24);
}

void weather_set_celsius(int on)
{
    weather.celsius = on ? 1 : 0;
    weather_save();
}

void weather_choose(int i)
{
    if (i < 0 || i >= wsearch.count)
        return;
    str_copy(weather.place, wsearch.name[i], sizeof(weather.place));
    str_copy(weather.lat, wsearch.lat[i], sizeof(weather.lat));
    str_copy(weather.lon, wsearch.lon[i], sizeof(weather.lon));
    wsearch.status = 0;
    wsearch.count = 0;
    weather_save();
}

void weather_search(const char *place)
{
    static const char hex[] = "0123456789ABCDEF";
    char url[256];
    str_copy(url, "https://geocoding-api.open-meteo.com/v1/search?count=5&language=en&format=json&name=", sizeof(url));
    int n = str_len(url);
    for (int i = 0; place[i] && n < (int)sizeof(url) - 4; i++)
    {
        unsigned char c = (unsigned char)place[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.')
            url[n++] = (char)c;
        else
        {
            url[n++] = '%';
            url[n++] = hex[c >> 4];
            url[n++] = hex[c & 15];
        }
    }
    url[n] = 0;
    wsearch.locate = 0;
    wsearch.count = 0;
    wsearch.status = 1;
    wsearch.fetch_id = net_fetch(url, 0, 0);
}

void weather_locate(void)
{
    wsearch.locate = 1;
    wsearch.count = 0;
    wsearch.status = 1;
    wsearch.fetch_id = net_fetch("http://ip-api.com/json/?fields=status,city,regionName,country,lat,lon", 0, 0);
}

/* "key":"text" -> text (within [p, end)) */
static int json_text(const char *p, const char *end, const char *key, char *out, int max)
{
    int kl = str_len(key);
    out[0] = 0;
    for (; p + kl + 3 < end; p++)
        if (*p == '"' && str_starts(p + 1, key) && p[1 + kl] == '"' && p[2 + kl] == ':')
        {
            p += 3 + kl;
            while (p < end && *p == ' ') p++;
            int k = 0;
            if (p < end && *p == '"')
            {
                for (p++; p < end && *p != '"' && k < max - 1; p++)
                    if ((unsigned char)*p >= 32 && (unsigned char)*p < 127)
                        out[k++] = *p;      /* (accents dropped: the system font is plain ASCII) */
            }
            else
                for (; p < end && (*p == '-' || *p == '.' || (*p >= '0' && *p <= '9')) && k < max - 1; p++)
                    out[k++] = *p;
            out[k] = 0;
            return k > 0;
        }
    return 0;
}

static void wsearch_poll(void)
{
    struct app_fetch_info info;
    static char body[8192];
    int n = net_fetch_result(wsearch.fetch_id, &info, body, sizeof(body) - 1);

    if (n >= 0 && info.state != FETCH_DONE && info.state != FETCH_FAILED)
        return;
    wsearch.fetch_id = 0;
    if (n < 0 || info.state == FETCH_FAILED || info.status != 200)
    {
        wsearch.status = 4;
        damage_window(APP_SETTINGS);
        return;
    }
    body[n] = 0;
    const char *end = body + n;

    if (wsearch.locate)
    {
        char city[32], region[32], country[32];
        if (json_text(body, end, "city", city, sizeof(city)) && json_text(body, end, "lat", wsearch.lat[0], 12) &&
            json_text(body, end, "lon", wsearch.lon[0], 12))
        {
            json_text(body, end, "regionName", region, sizeof(region));
            json_text(body, end, "country", country, sizeof(country));
            str_copy(wsearch.name[0], city, sizeof(wsearch.name[0]));
            wsearch.count = 1;
            weather_choose(0);
        }
        else
            wsearch.status = 3;
        damage_window(APP_SETTINGS);
        return;
    }

    /* {"results":[{"id":..,"name":"La Paz","latitude":-16.5,"longitude":-68.15,...,"country":"Bolivia","admin1":"La Paz"},...]} */
    const char *p = body;
    wsearch.count = 0;
    while (wsearch.count < 5)
    {
        while (p < end && !str_starts(p, "{\"id\":"))
            p++;
        if (p >= end)
            break;
        const char *q = p + 6;
        while (q < end && !str_starts(q, "{\"id\":"))
            q++;
        int i = wsearch.count;
        char region[48], country[48];
        if (json_text(p, q, "name", wsearch.name[i], sizeof(wsearch.name[i])) &&
            json_text(p, q, "latitude", wsearch.lat[i], 12) && json_text(p, q, "longitude", wsearch.lon[i], 12))
        {
            json_text(p, q, "admin1", region, sizeof(region));
            json_text(p, q, "country", country, sizeof(country));
            str_copy(wsearch.detail[i], region, sizeof(wsearch.detail[i]));
            if (region[0] && country[0])
                str_append(wsearch.detail[i], ", ", sizeof(wsearch.detail[i]));
            str_append(wsearch.detail[i], country, sizeof(wsearch.detail[i]));
            wsearch.count++;
        }
        p = q;
    }
    wsearch.status = wsearch.count ? 2 : 3;
    damage_window(APP_SETTINGS);
}

static void weather_poll(void)
{
    if (wsearch.fetch_id)
        wsearch_poll();

    if (weather.fetch_id)
    {
        struct app_fetch_info info;
        static char body[4096];
        int n = net_fetch_result(weather.fetch_id, &info, body, sizeof(body) - 1);

        if (n < 0 || info.state == FETCH_FAILED)
        {
            weather.fetch_id = 0;
            weather.next_try = timer_ticks() + TIMER_HZ * (weather.tries & 1 ? 5 : 120);
            if (!weather.failed && !(weather.tries & 1))
            {
                weather.failed = 1;
                if (widget_x[WIDGET_WEATHER] >= 0)
                    redraw_background(widget_x[WIDGET_WEATHER], widget_y[WIDGET_WEATHER],
                                      widgets_w, widget_heights[WIDGET_WEATHER]);
            }
            return;
        }
        if (info.state != FETCH_DONE)
            return;

        body[n] = 0;
        weather.fetch_id = 0;
        weather.next_try = timer_ticks() + TIMER_HZ * 60 * 30;
        if (info.status != 200)
        {
            weather.next_try = timer_ticks() + TIMER_HZ * 120;
            return;
        }

        int t, c, hi, lo;
        if (json_number(body, "\"current\":{", "temperature_2m", &t) &&
            json_number(body, "\"current\":{", "weather_code", &c) &&
            json_number(body, "\"daily\":{", "temperature_2m_max", &hi) &&
            json_number(body, "\"daily\":{", "temperature_2m_min", &lo))
        {
            weather.temp = t; weather.code = c; weather.high = hi; weather.low = lo;
            weather.have = 1;
            weather.failed = 0;
            if (widget_x[WIDGET_WEATHER] >= 0)
                redraw_background(widget_x[WIDGET_WEATHER] - 12, widget_y[WIDGET_WEATHER] - 12,
                                  widgets_w + 24, widget_heights[WIDGET_WEATHER] + 24);
        }
        return;
    }

    struct app_net_info net;
    net_info(&net);
    if (!net.connected || timer_ticks() < weather.next_try || net_fetch_busy() ||
        widget_x[WIDGET_WEATHER] < 0)
        return;

    char url[256];
    weather.tries++;
    str_copy(url, weather.tries & 1 ? "http" : "https", sizeof(url));
    str_append(url, "://api.open-meteo.com/v1/forecast?latitude=", sizeof(url));
    str_append(url, weather.lat, sizeof(url));
    str_append(url, "&longitude=", sizeof(url));
    str_append(url, weather.lon, sizeof(url));
    str_append(url, "&current=temperature_2m,weather_code&daily=temperature_2m_max,temperature_2m_min"
                    "&timezone=auto&forecast_days=1", sizeof(url));
    if (!weather.celsius)
        str_append(url, "&temperature_unit=fahrenheit", sizeof(url));
    weather.fetch_id = net_fetch(url, 0, 0);
    weather.next_try = timer_ticks() + TIMER_HZ * 60;
}

static void draw_sun(int cx, int cy, int r)
{
    for (int i = 0; i < 12; i++)
    {
        int s = sin1000(i * 5), c = cos1000(i * 5);
        gfx_line(cx + s * (r + 5) / 1000, cy - c * (r + 5) / 1000,
                 cx + s * (r + 11) / 1000, cy - c * (r + 11) / 1000, 3, 0xFFC93A, 255);
    }
    gfx_circle(cx, cy, r, 0xFFB627, 255);
    gfx_circle(cx - r / 4, cy - r / 4, r * 2 / 3, 0xFFD966, 200);
}

static void draw_weather_art(int x, int y, int code)
{
    int sunny = code <= 2;
    int cloudy = code >= 1;

    if (sunny)
        draw_sun(x + (code == 0 ? 46 : 60), y + 34, code == 0 ? 24 : 20);
    if (cloudy)
    {
        draw_cloud(x + 4, y + 30, 82, 0xC9D6EA, 255);
        draw_cloud(x + 6, y + 30, 78, 0xF4F8FF, 255);
    }
    if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82) || code >= 95)
        for (int i = 0; i < 4; i++)
            gfx_line(x + 22 + i * 14, y + 82, x + 17 + i * 14, y + 94, 3, 0x6FB0FF, 255);
    if (code >= 95)
        gfx_line(x + 46, y + 78, x + 40, y + 92, 3, 0xFFD23A, 255);
    if ((code >= 71 && code <= 77) || code == 85 || code == 86)
        for (int i = 0; i < 4; i++)
            gfx_circle(x + 22 + i * 14, y + 88, 3, 0xFFFFFF, 255);
}

static void draw_weather_card(void)
{
    int x = widget_x[WIDGET_WEATHER], y = widget_y[WIDGET_WEATHER], w = widgets_w, h = widget_heights[WIDGET_WEATHER];
    char text[40], num[8];

    ui_glass(x, y, w, h, 20);

    int end = gfx_text(&font_ui_bold, x + 22, y + 16, weather.place, TEXT);
    /* the location arrow */
    gfx_line(end + 8, y + 31, end + 18, y + 21, 2, TEXT, 230);
    gfx_line(end + 18, y + 21, end + 14, y + 33, 2, TEXT, 230);
    gfx_line(end + 18, y + 21, end + 7, y + 25, 2, TEXT, 230);

    if (weather.have)
    {
        str_number(num, (unsigned int)(weather.temp < 0 ? -weather.temp : weather.temp));
        str_copy(text, weather.temp < 0 ? "-" : "", sizeof(text));
        str_append(text, num, sizeof(text));
        text_degrees(&font_display, x + 18, y + 34, text, TEXT);

        gfx_text(&font_ui, x + 22, y + 94, weather_text(weather.code), TEXT);
        str_copy(text, "H: ", sizeof(text));
        str_number(num, (unsigned int)weather.high);
        str_append(text, num, sizeof(text));
        int hx = text_degrees(&font_small, x + 22, y + 116, text, TEXT_DIM);
        str_copy(text, "L: ", sizeof(text));
        str_number(num, (unsigned int)weather.low);
        str_append(text, num, sizeof(text));
        text_degrees(&font_small, hx + 8, y + 116, text, TEXT_DIM);
        draw_weather_art(x + w - 116, y + 18, weather.code);
    }
    else
    {
        struct app_net_info net;
        net_info(&net);
        text_degrees(&font_display, x + 18, y + 34, "--", TEXT);
        gfx_text(&font_small, x + 22, y + 94,
                 !net.connected ? "Connect to the internet" : weather.failed ? "The forecast isn't" : "Getting the forecast...", TEXT_DIM);
        if (!net.connected || weather.failed)
            gfx_text(&font_small, x + 22, y + 112, net.connected ? "available right now" : "for the forecast", TEXT_DIM);
        draw_weather_art(x + w - 116, y + 18, 2);
    }
}

/* ---------- Tasks (saved in /System/Tasks.txt, "[ ] text" per line) ---------- */

#define MAX_TASKS  8
#define TASK_ROW   34
static char task_text[MAX_TASKS][48];
static int task_done[MAX_TASKS];
static int task_count, tasks_loaded;
static struct text_field task_field = { 0, "New task", "", 46, 0, 0, 0, 0, 0, 0, 0 };
static int task_adding;

static void tasks_load(void)
{
    if (tasks_loaded)
        return;
    tasks_loaded = 1;
    task_count = 0;

    const char *t = matrixfs_read(matrixfs_resolve(FS_ROOT, "/System/Tasks.txt"));
    if (!t)
        return;

    while (*t && task_count < MAX_TASKS)
    {
        int done = 0, n = 0;
        if (t[0] == '[' && t[2] == ']')
        {
            done = t[1] == 'x';
            t += 3;
            if (*t == ' ') t++;
        }
        while (*t && *t != '\n')
        {
            if (n < 47) task_text[task_count][n++] = *t;
            t++;
        }
        if (*t == '\n') t++;
        task_text[task_count][n] = 0;
        if (n)
            task_done[task_count++] = done;
    }
}

static void tasks_save(void)
{
    static char out[MAX_TASKS * 56];
    out[0] = 0;
    for (int i = 0; i < task_count; i++)
    {
        str_append(out, task_done[i] ? "[x] " : "[ ] ", sizeof(out));
        str_append(out, task_text[i], sizeof(out));
        str_append(out, "\n", sizeof(out));
    }

    int f = matrixfs_resolve(FS_ROOT, "/System/Tasks.txt");
    if (f < 0)
    {
        int dir = matrixfs_resolve(FS_ROOT, "/System");
        if (dir < 0)
            dir = matrixfs_create_directory(FS_ROOT, "System");
        if (dir >= 0)
            f = matrixfs_create_file(dir, "Tasks.txt", out);
    }
    else
        matrixfs_write(f, out);
}

static int tasks_height(void)
{
    tasks_load();
    int rows = task_count + (task_adding ? 1 : 0);
    return 58 + (rows ? rows * TASK_ROW : 34) + 8;
}

static int task_row_y(int i)
{
    return widget_y[WIDGET_TASKS] + 58 + i * TASK_ROW;
}

static void draw_tasks_card(void)
{
    int x = widget_x[WIDGET_TASKS], y = widget_y[WIDGET_TASKS], w = widgets_w, h = widget_heights[WIDGET_TASKS];

    ui_glass(x, y, w, h, 20);

    /* The list sign and the title. */
    gfx_round_outline(x + 22, y + 16, 26, 26, 6, TEXT, 220);
    for (int i = 0; i < 3; i++)
    {
        gfx_fill(x + 28, y + 23 + i * 5, 3, 2, TEXT);
        gfx_fill(x + 33, y + 23 + i * 5, 10, 2, TEXT);
    }
    gfx_text(&font_title, x + 58, y + 16, "Tasks", TEXT);

    int px = x + w - 42, py = y + 16;
    if (mouse_in(px, py, 26, 26))
        gfx_round_rect(px, py, 26, 26, 8, 0xFFFFFF, 30);
    gfx_fill(px + 6, py + 12, 14, 2, TEXT);
    gfx_fill(px + 12, py + 6, 2, 14, TEXT);

    gfx_fill(x + 22, y + 52, w - 44, 1, theme.divider);

    if (!task_count && !task_adding)
        gfx_text(&font_small, x + 22, y + 66, "Nothing to do. Add a task with +", TEXT_DIM);

    for (int i = 0; i < task_count; i++)
    {
        int ry = task_row_y(i), cy = ry + (TASK_ROW - 18) / 2;
        int hover = mouse_in(x + 10, ry, w - 20, TASK_ROW);

        if (i)
            gfx_fill(x + 64, ry, w - 86, 1, theme.divider);

        if (task_done[i])
        {
            gfx_round_rect(x + 24, cy, 18, 18, 5, ACCENT, 255);
            gfx_mask(x + 33 - glyph_check.w / 2, cy + 9 - glyph_check.h / 2, &glyph_check, WHITE, 255);
        }
        else
            gfx_round_outline(x + 24, cy, 18, 18, 5, TEXT, mouse_in(x + 18, ry, 30, TASK_ROW) ? 255 : 190);

        int ty = ry + (TASK_ROW - font_ui.height) / 2;
        int end = gfx_text(&font_ui, x + 64, ty, task_text[i], task_done[i] ? TEXT_DIM : TEXT);
        if (task_done[i])
            gfx_fill(x + 64, ty + font_ui.height / 2 + 1, end - x - 64, 1, TEXT_DIM);

        if (hover)
        {
            int over = mouse_in(x + w - 44, ry + 5, 24, 24);
            gfx_circle(x + w - 32, ry + TASK_ROW / 2, 10, over ? DANGER : 0xFFFFFF, over ? 255 : 30);
            gfx_line(x + w - 36, ry + TASK_ROW / 2 - 4, x + w - 28, ry + TASK_ROW / 2 + 4, 2, TEXT, 255);
            gfx_line(x + w - 28, ry + TASK_ROW / 2 - 4, x + w - 36, ry + TASK_ROW / 2 + 4, 2, TEXT, 255);
        }
    }

    if (task_adding)
    {
        int ry = task_row_y(task_count);
        task_field.x = x + 56;
        task_field.y = ry + 2;
        task_field.w = w - 78;
        task_field.h = TASK_ROW - 4;
        gfx_round_outline(x + 24, ry + (TASK_ROW - 18) / 2, 18, 18, 5, TEXT, 120);
        gfx_round_rect(task_field.x, task_field.y, task_field.w, task_field.h, 8, theme.field, 160);
        gfx_round_outline(task_field.x, task_field.y, task_field.w, task_field.h, 8, ACCENT_GLOW, 220);
        int ty = ry + (TASK_ROW - font_ui.height) / 2;
        int end = gfx_text(&font_ui, task_field.x + 8, ty,
                           task_field.text[0] ? task_field.text : task_field.placeholder,
                           task_field.text[0] ? TEXT : TEXT_DIM);
        if (!task_field.text[0])
            end = task_field.x + 8;
        gfx_fill(end + 1, task_field.y + 6, 2, task_field.h - 12, ACCENT_GLOW);
    }
}

static void tasks_changed(void)
{
    int old_h = widget_heights[WIDGET_TASKS];
    layout();
    if (widget_heights[WIDGET_TASKS] != old_h)
        redraw_all();
    else
        redraw_background(widget_x[WIDGET_TASKS] - 12, widget_y[WIDGET_TASKS] - 12,
                          widgets_w + 24, widget_heights[WIDGET_TASKS] + 24);
}

/* A click in the Tasks card -> 1 if it did something. */
static int tasks_press(void)
{
    int x = widget_x[WIDGET_TASKS], y = widget_y[WIDGET_TASKS], w = widgets_w;

    if (x < 0 || !mouse_in(x, y, w, widget_heights[WIDGET_TASKS]))
        return 0;

    if (mouse_in(x + w - 42, y + 16, 26, 26))
    {
        if (task_count < MAX_TASKS)
        {
            task_adding = 1;
            field_clear(&task_field);
        }
        else
            show_banner("That's all the tasks there's room for: finish one first", "error");
        sound_effect("button_click");
        tasks_changed();
        return 1;
    }

    for (int i = 0; i < task_count; i++)
    {
        int ry = task_row_y(i);

        if (mouse_in(x + w - 44, ry + 5, 24, 24))
        {
            for (int k = i; k < task_count - 1; k++)
            {
                str_copy(task_text[k], task_text[k + 1], sizeof(task_text[k]));
                task_done[k] = task_done[k + 1];
            }
            task_count--;
            tasks_save();
            sound_effect("button_click");
            tasks_changed();
            return 1;
        }

        if (mouse_in(x + 10, ry, w - 60, TASK_ROW))
        {
            task_done[i] = !task_done[i];
            tasks_save();
            sound_effect("button_click");
            tasks_changed();
            return 1;
        }
    }
    return 1;
}

static void tasks_key(char c)
{
    if (c == 27)
        task_adding = 0;
    else if (field_key(&task_field, c))
    {
        if (task_field.text[0] && task_count < MAX_TASKS)
        {
            str_copy(task_text[task_count], task_field.text, sizeof(task_text[0]));
            task_done[task_count++] = 0;
            tasks_save();
        }
        task_adding = 0;
    }
    tasks_changed();
}


/* Hovering a widget shows a small round button on its corner to remove it. */
static int widget_remove_hit(int i)
{
    int dx = mouse_x - (widget_x[i] + 2), dy = mouse_y - (widget_y[i] + 2);
    return widget_x[i] >= 0 && dx * dx + dy * dy <= 12 * 12;
}

static int widget_hovered(void)
{
    for (int i = 0; i < WIDGET_COUNT; i++)
        if (widget_x[i] >= 0 && (mouse_in(widget_x[i] - 10, widget_y[i] - 10, widgets_w + 10, widget_heights[i] + 10) ||
                                 widget_remove_hit(i)))
            return i;
    return -1;
}

static void draw_widgets(void)
{
    if (widget_x[WIDGET_DATE] >= 0) draw_date_card();
    if (widget_x[WIDGET_WEATHER] >= 0) draw_weather_card();
    if (widget_x[WIDGET_TASKS] >= 0) draw_tasks_card();
    if (widget_x[WIDGET_CALENDAR] >= 0) draw_calendar_card();
    if (widget_x[WIDGET_CLOCK] >= 0) draw_clock_card();
    if (widget_x[WIDGET_SYSTEM] >= 0) draw_system_card();

    int hovered = picker_open ? -1 : widget_hovered();
    if (hovered >= 0)
    {
        int bx = widget_x[hovered] + 2, by = widget_y[hovered] + 2;
        int over = widget_remove_hit(hovered);
        gfx_circle(bx, by, 11, over ? DANGER : theme.window, 255);
        gfx_round_outline(bx - 11, by - 11, 22, 22, 11, over ? DANGER : theme.edge, 200);
        gfx_fill(bx - 5, by - 1, 10, 2, over ? WHITE : TEXT);         /* a minus */
    }

    /* "Edit widgets": faint until the mouse is near. */
    int near = mouse_in(edit_x, edit_y, EDIT_W, EDIT_H) || picker_open;
    gfx_round_rect(edit_x, edit_y, EDIT_W, EDIT_H, EDIT_H / 2, theme.panel, near ? 230 : 120);
    gfx_round_outline(edit_x, edit_y, EDIT_W, EDIT_H, EDIT_H / 2, near ? ACCENT : theme.edge, near ? 200 : theme.edge_alpha);
    gfx_fill(edit_x + 16, edit_y + EDIT_H / 2 - 1, 10, 2, near ? TEXT : TEXT_DIM);
    gfx_fill(edit_x + 20, edit_y + EDIT_H / 2 - 5, 2, 10, near ? TEXT : TEXT_DIM);
    gfx_text(&font_small, edit_x + 34, edit_y + (EDIT_H - font_small.height) / 2, "Edit widgets",
             near ? TEXT : TEXT_DIM);

    if (!picker_open)
        return;

    /* The list: tick a widget to show it. */
    int px = picker_x, py = picker_y;
    int ph = WIDGET_COUNT * PICKER_ROW + 54, shown = settings_get(SET_WIDGETS);

    ui_glass_strong(px, py, PICKER_W, ph, 16);
    gfx_text(&font_ui_bold, px + 18, py + 16, "Widgets", TEXT);
    for (int i = 0; i < WIDGET_COUNT; i++)
    {
        int ry = py + 44 + i * PICKER_ROW, on = shown >> i & 1;
        if (mouse_in(px + 8, ry, PICKER_W - 16, PICKER_ROW - 4))
            ui_hover(px + 8, ry, PICKER_W - 16, PICKER_ROW - 4, 10, 30);
        gfx_text(&font_ui, px + 20, ry + (PICKER_ROW - 4 - font_ui.height) / 2, widget_names[i], TEXT);
        ui_toggle(px + PICKER_W - 64, ry + 4, on);
    }
}

static int picker_hit(int *row)
{
    int px = picker_x, py = picker_y;
    *row = -1;
    if (!mouse_in(px, py, PICKER_W, WIDGET_COUNT * PICKER_ROW + 54))
        return 0;
    for (int i = 0; i < WIDGET_COUNT; i++)
        if (mouse_in(px + 8, py + 44 + i * PICKER_ROW, PICKER_W - 16, PICKER_ROW - 4))
            *row = i;
    return 1;
}

static void set_widget(int i, int on)
{
    int shown = settings_get(SET_WIDGETS);
    shown = on ? shown | (1 << i) : shown & ~(1 << i);
    settings_set(SET_WIDGETS, shown);
    layout();
    redraw_all();
}



/* The background layer: everything under the windows. */
static void draw_background(void)
{
    if (!background || background_w != screen_width || background_h != screen_height)
    {
        kfree(background);
        background = kmalloc((unsigned int)(screen_width * screen_height * 4));
        background_w = screen_width;
        background_h = screen_height;
        if (!background)
            return;
    }

    if (!bg_dmg.n)
        rects_add(&bg_dmg, 0, 0, screen_width, screen_height);

    for (int i = 0; i < bg_dmg.n; i++)
    {
        gfx_target(background, screen_width, screen_height);
        gfx_set_base_clip(bg_dmg.x0[i], bg_dmg.y0[i], bg_dmg.x1[i] - bg_dmg.x0[i], bg_dmg.y1[i] - bg_dmg.y0[i]);
        gfx_restore(wallpaper_pixels());

        draw_menu_bar();
        draw_widgets();
        draw_dock();
        gfx_clear_base_clip();
    }
    bg_dmg.n = 0;

    gfx_target_screen();
    background_dirty = 0;
}

/* ---------- the window switcher (Alt + Tab) ---------- */

static void switcher_build(void)
{
    switcher_count = 0;

    for (int i = z_count - 1; i >= 0; i--)
        switcher_list[switcher_count++] = z_order[i];

    for (int i = 0; i < WIN_COUNT; i++)
        if (windows[i].open && windows[i].minimized)
            switcher_list[switcher_count++] = i;
}

static void switcher_rect(int *x, int *y, int *w, int *h)
{
    int n = switcher_count;
    int max = (screen_width - 80) / SW_TILE;

    if (n > max)
        n = max;
    *w = n * SW_TILE + 32;
    *h = 160;
    *x = (screen_width - *w) / 2;
    *y = (screen_height - *h) / 2 - 30;
}

static void damage_switcher(void)
{
    int x, y, w, h;
    switcher_rect(&x, &y, &w, &h);
    damage(x - 4, y - 4, w + 16, h + 20);
}

static void draw_switcher(void)
{
    int x, y, w, h;
    switcher_rect(&x, &y, &w, &h);

    int max = (w - 32) / SW_TILE;
    int first = switcher_sel >= max ? switcher_sel - max + 1 : 0;

    ui_glass_strong(x, y, w, h, 24);

    for (int k = 0; k < max && first + k < switcher_count; k++)
    {
        int i = first + k;
        int app = switcher_list[i];
        int tx = x + 16 + k * SW_TILE;
        int item = app >= APP_COUNT ? INSTALLED(proc_app(app - APP_COUNT)) : app;

        if (i == switcher_sel)
        {
            gfx_round_rect(tx + 4, y + 14, SW_TILE - 8, h - 28, 18, ACCENT, 60);
            gfx_round_outline(tx + 4, y + 14, SW_TILE - 8, h - 28, 18, ACCENT_GLOW, 200);
        }

        draw_app_icon(icon_kind(item), tx + (SW_TILE - 60) / 2, y + 30, 60);

        /* Its title, shortened to fit. */
        char title[40];
        str_copy(title, windows[app].title ? windows[app].title : "", sizeof(title));
        while (str_len(title) > 3 && gfx_text_width(&font_small, title) > SW_TILE - 14)
        {
            int n = str_len(title);
            title[n - 3] = '.';
            title[n - 2] = '.';
            title[n - 1] = 0;
        }
        gfx_text_centered(&font_small, tx + SW_TILE / 2, y + 104, title,
                          windows[app].minimized ? TEXT_DIM : TEXT, 0);
        if (windows[app].minimized)
            gfx_text_centered(&font_small, tx + SW_TILE / 2, y + 122, "minimized", TEXT_FAINT, 0);
    }
}

/* A window's picture: drawn again only when something in it changed. */
static void window_picture(int app)
{
    struct window *w = &windows[app];
    struct wcache *c = &wcache[app];

    if (!c->px || c->w != w->w || c->h != w->h)
    {
        kfree(c->px);
        c->px = kmalloc((unsigned int)(w->w * w->h * 4));
        c->w = w->w;
        c->h = w->h;
        c->dirty = 1;
        if (!c->px)
            return;
    }
    if (!c->dirty)
        return;

    /* Drawn with screen coordinates, into the picture. */
    gfx_target_at(c->px, w->w, w->h, w->x, w->y);
    gfx_fill(w->x, w->y, w->w, w->h, theme.window);
    drawing_picture = 1;
    draw_window(app);
    drawing_picture = 0;
    gfx_target_screen();
    c->dirty = 0;
}

/* Put a window on the screen: its shadow, then its picture. */
static void composite_window(int app)
{
    struct window *w = &windows[app];
    struct wcache *c = &wcache[app];

    if (!c->px)
    {
        draw_window(app);                   /* no memory for a picture: draw it directly */
        return;
    }

    /* The shadow, only where the window doesn't cover it. */
    gfx_set_clip(w->x + w->w - 16, w->y + 8, 21, w->h);
    gfx_round_rect(w->x + 4, w->y + 8, w->w, w->h, 16, theme.shadow, theme.shadow_alpha);
    gfx_set_clip(w->x, w->y + w->h - 16, w->w - 16, 25);
    gfx_round_rect(w->x + 4, w->y + 8, w->w, w->h, 16, theme.shadow, theme.shadow_alpha);
    gfx_reset_clip();

    gfx_blit_rounded(w->x, w->y, w->w, w->h, c->px, 16);
}

#ifdef RENDER_STATS
static inline unsigned long long rdtsc_now(void) { unsigned int lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); return ((unsigned long long)hi << 32) | lo; }

static void stat_out(const char *label, unsigned int v)
{
    char b[16]; int n = 0;
    for (const char *p = label; *p; p++) outb(0xE9, (unsigned char)*p);
    do { b[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) outb(0xE9, (unsigned char)b[--n]);
    outb(0xE9, ' ');
}
#endif

static void draw_search_box(void)
{
    ui_glass_strong(search.x, search.y, search.w, search.h, 14);
    gfx_round_outline(search.x, search.y, search.w, search.h, 14, ACCENT_GLOW, 200);
    gfx_mask(search.x + 16, search.y + (search.h - glyph_search.h) / 2, &glyph_search, TEXT_DIM, 255);

    int ty = search.y + (search.h - font_ui.height) / 2;
    int end = search.x + 44;

    if (search.text[0])
        end = gfx_text(&font_ui, search.x + 44, ty, search.text, TEXT);
    else
        gfx_text(&font_ui, search.x + 44, ty, "Search apps and folders, then press Enter", TEXT_DIM);
    gfx_fill(end + 1, search.y + 13, 2, search.h - 26, ACCENT_GLOW);
}

static void render(void)
{
#ifdef RENDER_STATS
    unsigned long long t0 = rdtsc_now();
#endif
    if (background_dirty || !background)
        draw_background();
#ifdef RENDER_STATS
    unsigned long long t1 = rdtsc_now();
#endif

    /* Windows whose picture is out of date: draw them first. */
    for (int i = 0; i < z_count; i++)
        window_picture(z_order[i]);
#ifdef RENDER_STATS
    unsigned long long t2 = rdtsc_now(), tp = 0;
#endif

    if (!needs_render())
        damage(0, 0, screen_width, screen_height);

    struct rects todo = dmg;
    dmg.n = 0;

    for (int r = 0; r < todo.n; r++)
    {
        int x = todo.x0[r], y = todo.y0[r];
        int w = todo.x1[r] - x, h = todo.y1[r] - y;

        /* Only this part of the screen: the background, then the windows that reach it. */
        gfx_target_screen();
        gfx_set_base_clip(x, y, w, h);

        if (background)
            gfx_restore(background);

        for (int i = 0; i < z_count; i++)
        {
            struct window *win = &windows[z_order[i]];
            if (gfx_visible(win->x - 2, win->y - 2, win->w + 10, win->h + 14))
                composite_window(z_order[i]);
        }

        /* The open menu and the search box go over the windows. */
        draw_menu_panel();
        if (search_focused)
            draw_search_box();

        /* Message banner (e.g. an app that crashed). */
        if (banner_until && timer_ticks() < banner_until)
        {
            int bw = gfx_text_width(&font_ui, banner) + 56;
            int bx = (screen_width - bw) / 2, by = MENU_H + 12;

            ui_glass_strong(bx, by, bw, 40, 20);
            gfx_circle(bx + 22, by + 20, 5, banner_error ? DANGER : ACCENT, 255);
            gfx_text(&font_ui, bx + 36, by + 20 - font_ui.height / 2, banner, TEXT);
        }

        /* Where a dragged window will snap to. */
        if (dragging >= 0 && snap_hint != SNAP_NONE)
        {
            int sx, sy, sw, sh;
            snap_rect(snap_hint, &sx, &sy, &sw, &sh);
            gfx_round_rect(sx, sy, sw, sh, 18, ACCENT, 45);
            gfx_round_outline(sx, sy, sw, sh, 18, ACCENT_GLOW, 180);
        }

        if (switcher_open)
            draw_switcher();

        gfx_clear_base_clip();
#ifdef RENDER_STATS
        unsigned long long tq = rdtsc_now();
#endif
        if (!render_hold)
            graphics_present_rect(x, y, w, h);
#ifdef RENDER_STATS
        tp += rdtsc_now() - tq;
#endif
    }
#ifdef RENDER_STATS
    stat_out("frame kcycles", (unsigned)((rdtsc_now() - t0) / 1000));
    stat_out("bg", (unsigned)((t1 - t0) / 1000));
    stat_out("pics", (unsigned)((t2 - t1) / 1000));
    stat_out("present", (unsigned)(tp / 1000));
    stat_out("rects", (unsigned)todo.n);
    outb(0xE9, '\n');
#endif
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

static void open_picker(void)
{
    picker_open = 1;
    picker_x = edit_x + EDIT_W - PICKER_W;
    picker_y = edit_y + EDIT_H + 10;
    if (picker_y + WIDGET_COUNT * PICKER_ROW + 54 > dock_y - 10)
        picker_y = edit_y - 10 - (WIDGET_COUNT * PICKER_ROW + 54);
    if (picker_y < MENU_H + 10)
        picker_y = MENU_H + 10;
    if (picker_x < 10)
        picker_x = 10;
    redraw_all();
}

static void close_search(void)
{
    if (!search_focused)
        return;
    search_focused = 0;
    damage(search.x - 10, search.y - 10, search.w + 20, search.h + 24);
    redraw_background(0, 0, screen_width, MENU_H);
}

static void desktop_press(void)
{
    /* A menu is open: pick from it, switch to another, or click away. */
    if (menu_open >= 0)
    {
        int row = menu_row_hit(), title = menu_title_hit();

        if (row >= 0)
        {
            menu_action(menu_open, row);
            return;
        }
        if (row == -1)
            return;                             /* a divider */
        set_menu(title >= 0 && title != menu_open ? title : -1);
        return;
    }

    int title = menu_title_hit();

    if (title >= 0)
    {
        close_search();
        set_menu(title);
        return;
    }

    /* The magnifier: the search box. */
    if (mouse_in(status_x[0], 0, 28, MENU_H))
    {
        if (search_focused)
            close_search();
        else
        {
            search_focused = 1;
            field_clear(&search);
            damage(search.x - 10, search.y - 10, search.w + 20, search.h + 24);
            redraw_background(0, 0, screen_width, MENU_H);
        }
        return;
    }

    if (search_focused && mouse_in(search.x, search.y, search.w, search.h))
    {
        field_click(&search, mouse_x);
        damage(search.x, search.y, search.w, search.h);
        return;
    }
    close_search();

    if (mouse_in(status_x[2], 0, 32, MENU_H) || mouse_in(status_x[1], 0, 34, MENU_H))
    {
        window_open(APP_SETTINGS);
        return;
    }

    if (mouse_y < MENU_H)
        return;

    /* The widget list is open: tick widgets on and off, or click away to close it. */
    if (picker_open)
    {
        int row;
        if (picker_hit(&row))
        {
            if (row >= 0)
            {
                sound_effect("button_click");
                set_widget(row, !(settings_get(SET_WIDGETS) >> row & 1));
            }
            return;
        }
        picker_open = 0;
        redraw_all();
        if (mouse_in(edit_x, edit_y, EDIT_W, EDIT_H))
            return;
    }

    /* Typing a new task, and clicked somewhere else: keep what was typed. */
    if (task_adding && !mouse_in(task_field.x, task_field.y, task_field.w, task_field.h))
        tasks_key('\n');

    if (mouse_in(edit_x, edit_y, EDIT_W, EDIT_H))
    {
        sound_effect("button_click");
        open_picker();
        return;
    }

    for (int i = 0; i < WIDGET_COUNT; i++)
        if (widget_remove_hit(i))
        {
            sound_effect("button_click");
            set_widget(i, 0);
            return;
        }

    int slot = dock_slot_hit();

    if (slot >= 0)
    {
        dock_launch(slot);
        return;
    }

    if (tasks_press())
        return;

    /* Calendar arrows. */
    int cal_x = widget_x[WIDGET_CALENDAR], cal_y = widget_y[WIDGET_CALENDAR];

    if (cal_x >= 0 && mouse_in(cal_x + 12, cal_y + 12, 26, 26))
    {
        if (--calendar_month < 1) { calendar_month = 12; calendar_year--; }
        sound_effect("button_click");
        redraw_all();
        return;
    }

    if (cal_x >= 0 && mouse_in(cal_x + widgets_w - 38, cal_y + 12, 26, 26))
    {
        if (++calendar_month > 12) { calendar_month = 1; calendar_year++; }
        sound_effect("button_click");
        redraw_all();
        return;
    }

    if (widget_x[WIDGET_SYSTEM] >= 0 && mouse_in(widget_x[WIDGET_SYSTEM], widget_y[WIDGET_SYSTEM], widgets_w, 150))
    {
        window_open(APP_HUB);
        return;
    }
}

/* Print Screen: the screen as a PNG in /Pictures. */
static void take_screenshot(void)
{
    unsigned char *png;
    unsigned int n = png_encode(gfx_backbuffer(), screen_width, screen_height, &png);

    if (!n || n > 4 * 1024 * 1024)
    {
        kfree(png);
        show_banner("Couldn't take a screenshot (not enough memory)", "error");
        return;
    }

    int folder = matrixfs_find(FS_ROOT, "Pictures");
    if (folder < 0)
        folder = matrixfs_create_directory(FS_ROOT, "Pictures");

    char name[40], num[12];
    int file = -1;
    for (int i = 1; i < 1000 && folder >= 0; i++)
    {
        str_copy(name, "Screenshot ", sizeof(name));
        str_number(num, (unsigned int)i);
        str_append(name, num, sizeof(name));
        str_append(name, ".png", sizeof(name));
        if (matrixfs_find(folder, name) < 0)
        {
            file = matrixfs_create_file(folder, name, "");
            break;
        }
    }

    if (file < 0 || !matrixfs_write_bytes(file, png, n))
    {
        kfree(png);
        show_banner("Couldn't save the screenshot (the disk may be full)", "error");
        return;
    }
    kfree(png);

    char text[80];
    str_copy(text, "Screenshot saved to Pictures/", sizeof(text));
    str_append(text, name, sizeof(text));
    show_banner(text, "screenshot");
}

void desktop_lock_screen(void);

/* Lock: the password screen, with everything left as it is behind it. */
static void lock_screen(void)
{
    if (!account_persistent() || !account_exists())
        return;

    sound_effect("lock");
    login_lock();
    sound_effect("unlock");
    cursor_show(mouse_x, mouse_y);
    last_frame_reset = 1;
    redraw_all();
}

void desktop_lock_screen(void)
{
    lock_screen();
}

/* Redraw just the part of the desktop that a hover key (desktop_hover_key) lights up. */
static void hover_area(int key)
{
    if (key < 0)
        return;
    if (key >= 200 && key < 300)
        redraw_background(0, 0, screen_width, MENU_H);
    else if (key >= 300 && key < 400)
        damage(menu_panel_x(menu_open) - 4, MENU_H, MENU_PANEL + 8, menu_panel_h(menu_open) + 14);
    else if (key >= 1000)
    {
        int i = key - 1000;
        redraw_background(dock_slot_x(i) - 2, dock_y, DOCK_SLOT + 4, dock_h);
    }
    else if (key >= 100 && key < 200)
        redraw_background(picker_x - 8, picker_y - 8, PICKER_W + 16, WIDGET_COUNT * PICKER_ROW + 80);
    else if (key >= 400 && key < 500 && widget_x[WIDGET_TASKS] >= 0)
        redraw_background(widget_x[WIDGET_TASKS], widget_y[WIDGET_TASKS], widgets_w, widget_heights[WIDGET_TASKS]);
    else if (key > 0)
        redraw_background(widgets_left - 12, MENU_H, screen_width - widgets_left + 12, dock_y - MENU_H);
}

static int desktop_hover_key(void)
{
    int row, k;

    if (menu_open >= 0)
    {
        if ((k = menu_row_hit()) >= 0)
            return 300 + k;
        if ((k = menu_title_hit()) >= 0)
            return 200 + k;
        return 0;
    }
    if (mouse_y < MENU_H)
    {
        if ((k = menu_title_hit()) >= 0)
            return 200 + k;
        if (mouse_in(status_x[0], 0, 28, MENU_H))
            return 250;
        return 0;
    }
    if (window_at_mouse() >= 0)
        return -1;
    if ((k = dock_slot_hit()) >= 0)
        return 1000 + k;
    if (picker_open && picker_hit(&row))
        return 100 + row;
    if (mouse_in(edit_x, edit_y, EDIT_W, EDIT_H))
        return 60;
    if ((k = widget_hovered()) >= 0)
    {
        int cx = widget_x[WIDGET_CALENDAR], cy = widget_y[WIDGET_CALENDAR];
        if (k == WIDGET_CALENDAR && mouse_in(cx + 12, cy + 12, 26, 26))
            return 90;
        if (k == WIDGET_CALENDAR && mouse_in(cx + widgets_w - 38, cy + 12, 26, 26))
            return 91;
        if (k == WIDGET_TASKS && !widget_remove_hit(k))
        {
            int tx = widget_x[k], w = widgets_w;
            if (mouse_in(tx + w - 42, widget_y[k] + 16, 26, 26))
                return 499;
            for (int i = 0; i < task_count; i++)
                if (mouse_in(tx + 10, task_row_y(i), w - 20, TASK_ROW))
                    return 400 + i * 3 + (mouse_in(tx + w - 44, task_row_y(i) + 5, 24, 24) ? 1 :
                                          mouse_in(tx + 18, task_row_y(i), 30, TASK_ROW) ? 2 : 0);
            return 498;
        }
        return (widget_remove_hit(k) ? 50 : 40) + k;
    }
    return 0;
}

static int last_desktop_hover = -2, last_window_hover = -1;

static void handle_event(struct event *e)
{
    switch (e->type)
    {
    case EVENT_MOVE:
    {
        if (dragging >= 0)
        {
            struct window *w = &windows[dragging];

            /* Pulling a snapped window away: back to its old size, under the mouse. */
            if (w->snap != SNAP_NONE &&
                (mouse_x - drag_start_x) * (mouse_x - drag_start_x) +
                (mouse_y - drag_start_y) * (mouse_y - drag_start_y) > 64)
            {
                int old_w = w->w;
                int keep = old_w > 0 ? drag_dx * w->rw / old_w : 40;

                window_unsnap(dragging, mouse_x - keep, mouse_y - drag_dy);
                drag_dx = keep;
            }

            damage_place(dragging);                 /* where it was */
            if (w->snap == SNAP_NONE)
            {
                w->x = mouse_x - drag_dx;
                w->y = mouse_y - drag_dy;
            }

            /* Keep the title bar reachable. */
            if (w->y < 0) w->y = 0;
            if (w->y > screen_height - TITLE_BAR) w->y = screen_height - TITLE_BAR;
            if (w->x < 60 - w->w) w->x = 60 - w->w;
            if (w->x > screen_width - 60) w->x = screen_width - 60;
            damage_place(dragging);                 /* and where it is now */

            /* At a screen edge: show where it would snap. */
            int hint = mouse_y <= 2 ? SNAP_MAX
                     : mouse_x <= 2 ? SNAP_LEFT
                     : mouse_x >= screen_width - 3 ? SNAP_RIGHT : SNAP_NONE;
            int min_w, min_h;

            if (hint != SNAP_NONE && !window_resizable(dragging, &min_w, &min_h) && hint == SNAP_MAX)
                hint = SNAP_NONE;

            if (hint != snap_hint)
            {
                int sx, sy, sw, sh;
                snap_rect(snap_hint != SNAP_NONE ? snap_hint : hint, &sx, &sy, &sw, &sh);
                damage(sx - 2, sy - 2, sw + 4, sh + 4);
                snap_hint = hint;
            }
        }

        if (resizing >= 0)
        {
            struct window *w = &windows[resizing];
            int min_w, min_h;

            window_resizable(resizing, &min_w, &min_h);

            int nw = mouse_x + resize_dx - w->x;
            int nh = mouse_y + resize_dy - w->y;

            if (nw < min_w) nw = min_w;
            if (nh < min_h) nh = min_h;
            if (nw > screen_width - w->x) nw = screen_width - w->x;
            if (nh > screen_height - w->y) nh = screen_height - w->y;

            if (resizing < APP_COUNT)
            {
                damage_window(resizing);
                w->w = nw;
                w->h = nh;
                damage_window(resizing);
            }
            else if (timer_ticks() - resize_sent >= 4)
            {
                proc_resize(resizing - APP_COUNT, nw - 2, nh - TITLE_BAR - 2);
                resize_sent = timer_ticks();
            }
        }

        /* Apps get mouse moves over their own window (for hover effects). */
        int app = window_at_mouse();

        if (app >= APP_COUNT && dragging < 0 && resizing < 0 && mouse_y >= windows[app].y + TITLE_BAR)
            app_event(app, e);

        /* Built-in apps see moves while the button is held (text selection). */
        else if (mouse_down && dragging < 0 && top_window() >= 0 && top_window() < APP_COUNT)
        {
            app_event(top_window(), e);
            damage_window(top_window());
        }

        /* Built-in apps draw their own hover effects (Files: only when what's under the mouse changes). */
        if (app >= 0 && app < APP_COUNT && dragging < 0)
        {
            static int last_hover_app = -1, last_hover_key = -1;
            int key = app == APP_FILES ? files_hover_key(&windows[app]) : -2;
            if (key == -2 || app != last_hover_app || key != last_hover_key)
                damage_window(app);
            last_hover_app = app;
            last_hover_key = key;
        }

        /* A window's close / minimize buttons light up under the mouse. */
        int wkey = app >= 0 ? (app << 2 | (close_button_hit(&windows[app]) ? 1 : 0) |
                               (minimize_button_hit(&windows[app]) ? 2 : 0) |
                               (maximize_button_hit(&windows[app]) ? 3 : 0)) : -1;
        if (wkey != last_window_hover)
        {
            if (last_window_hover >= 0)
                damage_window(last_window_hover >> 2);
            if (app >= 0)
                damage_window(app);
            last_window_hover = wkey;
        }

        /* The desktop's hover effects (dock, sidebar, widgets) change the background. */
        int dkey = desktop_hover_key();
        if (dkey != last_desktop_hover)
        {
            hover_area(last_desktop_hover);         /* what stops being lit */
            hover_area(dkey);                       /* and what lights up */
            last_desktop_hover = dkey;
        }
        break;
    }

    case EVENT_PRESS:
    {
        if (switcher_open)
        {
            switcher_open = 0;
            damage_switcher();
        }

        int app = window_at_mouse();

        if (app < 0)
        {
            desktop_press();
            break;
        }

        struct window *w = &windows[app];

        if (menu_open >= 0)
        {
            set_menu(-1);
            break;
        }
        if (search_focused || picker_open || task_adding)
        {
            close_search();
            if (task_adding)
                tasks_key('\n');
            if (picker_open)
            {
                picker_open = 0;
                redraw_all();
            }
        }

        int before = top_window();
        z_raise(app);
        if (before != app)
        {
            damage_window(before);                  /* its title goes dim */
            damage_window(app);
        }

        int min_w, min_h;
        int can_resize = window_resizable(app, &min_w, &min_h);

        if (mouse_y < w->y + TITLE_BAR && app == APP_SETTINGS && settings_title_hit(w))
        {
            app_event(app, e);
            damage_window(app);
            break;
        }

        if (mouse_y < w->y + TITLE_BAR)
        {
            if (close_button_hit(w))
                window_close(app);
            else if (minimize_button_hit(w))
                window_minimize(app);
            else if (can_resize && maximize_button_hit(w))
                window_toggle_max(app);
            else if (can_resize && app == last_title_app && timer_ticks() - last_title_click < 40)
            {
                window_toggle_max(app);             /* double-click the title */
                last_title_app = -1;
            }
            else
            {
                dragging = app;
                drag_dx = mouse_x - w->x;
                drag_dy = mouse_y - w->y;
                drag_start_x = mouse_x;
                drag_start_y = mouse_y;
                snap_hint = SNAP_NONE;
                last_title_app = app;
                last_title_click = timer_ticks();
            }
            break;
        }

        if (resize_grip_hit(app))
        {
            resizing = app;
            resize_dx = w->x + w->w - mouse_x;
            resize_dy = w->y + w->h - mouse_y;
            resize_sent = 0;
            w->snap = SNAP_NONE;
            break;
        }

        app_event(app, e);
        if (app < APP_COUNT)
            damage_window(app);
        break;
    }

    case EVENT_RELEASE:
        if (dragging >= 0 && snap_hint != SNAP_NONE)
        {
            int app = dragging, hint = snap_hint;
            dragging = -1;
            snap_hint = SNAP_NONE;
            window_snap(app, hint);
        }
        dragging = -1;
        snap_hint = SNAP_NONE;

        if (resizing >= 0)
        {
            struct window *w = &windows[resizing];

            if (resizing >= APP_COUNT)
                proc_resize(resizing - APP_COUNT, mouse_x + resize_dx - w->x - 2,
                            mouse_y + resize_dy - w->y - TITLE_BAR - 2);
            resizing = -1;
            redraw_all();
            break;
        }

        if (top_window() >= 0)
        {
            app_event(top_window(), e);
            if (top_window() >= 0 && top_window() < APP_COUNT)
                damage_window(top_window());
        }
        break;

    case EVENT_WHEEL:
    {
        int app = window_at_mouse();

        if (app >= 0)
        {
            app_event(app, e);
            if (app < APP_COUNT)
                damage_window(app);
        }
        break;
    }

    case EVENT_KEY:
        if (e->key == KEY_PRINT_SCREEN)
        {
            take_screenshot();
            break;
        }

        /* Alt + Tab: pick a window; letting go of Alt switches to it. */
        if (e->key == KEY_ALT_TAB)
        {
            if (!switcher_open)
            {
                switcher_build();
                if (!switcher_count)
                    break;
                switcher_open = 1;
                switcher_sel = switcher_count > 1 ? 1 : 0;
            }
            else
                switcher_sel = (switcher_sel + 1) % switcher_count;

            damage_switcher();
            break;
        }

        if (e->key == KEY_ALT_UP)
        {
            if (switcher_open)
            {
                int app = switcher_list[switcher_sel];
                switcher_open = 0;
                damage_switcher();
                if (windows[app].open)
                    window_open(app);
            }
            break;
        }

        if (switcher_open && e->key == 27)
        {
            switcher_open = 0;
            damage_switcher();
            break;
        }

        if (menu_open >= 0 && e->key == 27)
            set_menu(-1);
        else if (search_focused)
        {
            if (e->key == 27)
                close_search();
            else if (field_key(&search, e->key))
            {
                run_search();
                close_search();
            }
            else
                damage(search.x, search.y, search.w, search.h);
        }
        else if (task_adding)
            tasks_key(e->key);
        else if (top_window() >= 0)
        {
            int app = top_window();
            app_event(app, e);
            if (app < APP_COUNT)
                damage_window(app);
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

            redraw_all();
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
    weather_poll();

    /* An app started or ended: the dock shows the open ones. */
    static int last_dock_n = -1;
    int before = dock_n;
    dock_build();
    if (dock_n != before || last_dock_n < 0)
    {
        layout();
        if (last_dock_n >= 0)
            redraw_background(0, dock_y - 20, screen_width, screen_height - dock_y + 20);
    }
    last_dock_n = dock_n;

    /* Apps that redrew: just their windows. */
    unsigned int redrew = proc_take_dirty_mask();
    for (int pid = 0; pid < MAX_PROCS; pid++)
        if (redrew >> pid & 1)
            damage_window(WIN_PROC(pid));

    const char *crash = proc_last_crash();

    if (crash)
        show_banner(crash, "error");

    /* The internet just came on: a little sound. */
    static int was_connected = -1;
    struct app_net_info net;
    net_info(&net);
    if (was_connected == 0 && net.connected)
        sound_effect("charging");
    if (was_connected != net.connected)
        redraw_all();               /* the System widget shows it */
    was_connected = net.connected;

    /* Hide the banner when it's time. */
    if (banner_until && timer_ticks() >= banner_until)
    {
        banner_until = 0;
        redraw_all();
    }
}

static void refresh_date(void)
{
    rtc_read_date(&today_year, &today_month, &today_day);
}

void desktop_run(void)
{
    unsigned int last_frame = 0;

    weather_load_place();
    tasks_loaded = 0;
    task_adding = 0;
    menu_open = -1;
    layout();
    refresh_date();
    calendar_year = today_year;
    calendar_month = today_month;

    close_all();

    field_clear(&search);
    search_focused = 0;
    dragging = -1;
    resizing = -1;
    switcher_open = 0;
    snap_hint = SNAP_NONE;
    logout_requested = 0;
    files_reset();
    terminal_reset();

    ui_input_reset();
    cursor_show(mouse_x, mouse_y);
    redraw_all();

    if (settings_get(SET_SOUNDS) && !sound_effect("login_success"))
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

        /* Once a second, built-in windows can update (e.g. a "Delete?" that times out). */
        static unsigned int last_second = 0;
        if (timer_ticks() - last_second >= TIMER_HZ)
        {
            last_second = timer_ticks();
            for (int i = 0; i < APP_COUNT; i++)
                damage_window(i);
        }

        if (stamp != clock_minute_shown)
        {
            clock_minute_shown = stamp;
            refresh_date();
            /* The clock in the top bar and the widgets: not the windows. */
            redraw_background(0, 0, screen_width, MENU_H);
            if (widget_x[WIDGET_DATE] >= 0 || widget_x[WIDGET_CLOCK] >= 0 || widget_x[WIDGET_CALENDAR] >= 0)
                redraw_background(widgets_left - 12, MENU_H, screen_width - widgets_left + 12, dock_y - MENU_H);
        }

        /* At most ~50 frames a second while the mouse is moving. */
        if (last_frame_reset)
        {
            last_frame = 0;
            last_frame_reset = 0;
        }

        /* At most 60 frames a second, evenly spaced. */
        if (needs_render() && timer_ms() - last_frame >= 16)
        {
            render();
            last_frame = timer_ms();
        }
        else
        {
            ui_wait();
        }
    }

    /* Logging out closes every window and ends every app. */
    sound_effect("logout");
    close_all();

    for (int pid = 0; pid < MAX_PROCS; pid++)
        proc_kill(pid);
}
