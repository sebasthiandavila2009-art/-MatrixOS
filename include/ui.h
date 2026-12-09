/*
 * MatrixOS UI toolkit
 *
 * Shared pieces used by the login screens, the desktop and the apps:
 * mouse/keyboard events, glass panels, buttons and text fields.
 */
#ifndef MATRIXOS_UI_H
#define MATRIXOS_UI_H

#include "matrixos.h"

/* ---------- input ---------- */

enum event_type
{
    EVENT_NONE,
    EVENT_MOVE,         /* mouse moved (mouse_x / mouse_y updated) */
    EVENT_PRESS,        /* left button went down                   */
    EVENT_RELEASE,      /* left button went up                     */
    EVENT_WHEEL,        /* scroll wheel: wheel > 0 = down          */
    EVENT_KEY,          /* key typed: key                          */
};

struct event
{
    int type;
    int wheel;
    char key;
};

extern int mouse_x;
extern int mouse_y;
extern int mouse_down;

void ui_input_reset(void);
int ui_next_event(struct event *e);         /* 0 = nothing waiting */
void ui_wait(void);                          /* sleep until an interrupt */

static inline int mouse_in(int x, int y, int w, int h)
{
    return mouse_x >= x && mouse_x < x + w && mouse_y >= y && mouse_y < y + h;
}

/* ---------- drawing helpers ---------- */

void ui_glass(int x, int y, int w, int h, int r);
void ui_glass_strong(int x, int y, int w, int h, int r);
void ui_glow_outline(int x, int y, int w, int h, int r, color_t c);
void ui_button(int x, int y, int w, int h, const char *label, int primary);
void ui_small_button(int x, int y, int w, int h, const char *label, int enabled);
void ui_hover(int x, int y, int w, int h, int r, int strength);
void ui_toggle(int x, int y, int on);
void ui_segmented(int x, int y, int w, int h, const char *const *labels, int count, int selected);
int ui_segment_hit(int x, int y, int w, int h, int count);
void ui_swatch(int cx, int cy, int r, color_t c, int selected);

/* ---------- text fields ---------- */

#define FIELD_MAX 63

struct text_field
{
    const char *label;          /* shown above the box (may be 0)  */
    const char *placeholder;    /* shown while empty (may be 0)    */
    char text[FIELD_MAX + 1];
    int max;
    int masked;
    int x, y, w, h;
    int cursor;                 /* where typing goes (clamped to the length) */
    int all;                    /* everything selected (Ctrl+A): typing replaces it */
};

void field_draw(const struct text_field *f, int focused);
void field_clear(struct text_field *f);
void field_set(struct text_field *f, const char *text);
int field_key(struct text_field *f, char c);   /* 1 = Enter pressed */
void field_click(struct text_field *f, int x); /* put the cursor where clicked */

/* ---------- multi-line text editor (editor.c) ---------- */

struct editor
{
    char *text;
    int length, max;
    int cursor, anchor;         /* selection is between these two */
    int scroll;                 /* first line shown */
    int readonly, dirty, selecting;
    int *line_start, lines, laid_w;
    int x, y, w, h;             /* where it was last drawn */
    int want_x;                 /* column kept when moving up / down */
};

int editor_open(struct editor *e, const char *text, int max, int readonly);
void editor_draw(struct editor *e, int x, int y, int w, int h, int focused);
int editor_key(struct editor *e, char key);
int editor_has_selection(struct editor *e);
void editor_press(struct editor *e, int mx, int my);
void editor_drag(struct editor *e, int mx, int my);
void editor_release(struct editor *e);
void editor_wheel(struct editor *e, int wheel);

/* ---------- clipboard (shared by every app) ---------- */

void clipboard_set(const char *text, int length);
const char *clipboard_get(void);               /* "" when empty */

/* ---------- strings ---------- */

void str_initial(char out[2], const char *name);
int str_len(const char *s);
int str_eq(const char *a, const char *b);
int str_eq_nocase(const char *a, const char *b);
void str_copy(char *dst, const char *src, int max);
void str_append(char *dst, const char *src, int max);
void str_number(char *out, unsigned int value);
void str_time_12h(char *out, int hour, int minute);   /* "11:24 PM" */

extern const char *const month_names[12];
extern const char *const month_short[12];
extern const char *const weekday_names[7];
extern const char *const weekday_short[7];

/* ---------- screens (login.c) ---------- */

void boot_splash(void);
void login(void);
void login_lock(void);
int hub_height(void);                       /* the Matrix Hub window's height for all apps */                      /* the password screen, to unlock */

/* ---------- desktop (desktop.c) ---------- */

void desktop_run(void);         /* returns when the user logs out */
void desktop_request_redraw(void);
void desktop_window_changed(int app);       /* a built-in window drew something new */
void desktop_lock_screen(void);
void desktop_logout(void);

/* ---------- windows and apps ---------- */

enum app_id { APP_FILES, APP_TERMINAL, APP_SETTINGS, APP_HUB, APP_COUNT };

struct window
{
    int open;
    int x, y, w, h;
    const char *title;
    int minimized;              /* open, but tucked away in the dock */
    int snap;                   /* SNAP_*: filling the screen or one half */
    int rx, ry, rw, rh;         /* where it was before it snapped */
};

enum { SNAP_NONE, SNAP_LEFT, SNAP_RIGHT, SNAP_MAX };

/* Built-in apps first, then one window per running app (process). */
#define WIN_COUNT (APP_COUNT + MAX_PROCS)
#define WIN_PROC(pid) (APP_COUNT + (pid))

extern struct window windows[WIN_COUNT];

void window_open(int app);
void launch_item(int item);         /* built-in APP_*, or 100 + installed app */
void window_close(int app);
void window_minimize(int app);
void desktop_render_now(void);
int window_is_focused(int app);

/* Each app draws inside its window and handles events given to it. */
void files_open_folder(int folder);
void files_draw(struct window *w);
void files_event(struct window *w, struct event *e);
int files_hover_key(struct window *w);
void files_reset(void);

void terminal_draw(struct window *w);
void terminal_event(struct window *w, struct event *e);
void terminal_reset(void);

void settings_draw(struct window *w);
void settings_event(struct window *w, struct event *e);
int settings_title_hit(struct window *w);      /* its search box, in the title bar */

void hub_draw(struct window *w);
void hub_event(struct window *w, struct event *e);

#define TITLE_BAR 42

#endif
