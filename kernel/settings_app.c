/*
 * MatrixOS Settings app and Matrix Hub
 *
 * Every option here changes the whole system straight away and is saved
 * to disk (see settings.c / theme.c / account.c):
 *
 *   Wallpaper    desktop + login background, and the "auto" accent
 *   Appearance   Blue / Dark / Light mode, accent colour
 *   Account      avatar colour, username, password
 *   Date & Time  12/24-hour clock, seconds, date in the top bar
 *   Display      screen resolution (Bochs/QEMU graphics card)
 *   Sound        volume, startup sound, test sound
 *   Mouse        pointer speed, scroll speed
 *   About        system information and storage
 */
#include "../include/ui.h"

enum { SEC_WALLPAPER, SEC_APPEARANCE, SEC_DISPLAY, SEC_SOUND, SEC_ACCOUNT, SEC_TIME,
       SEC_MOUSE, SEC_ABOUT, SEC_WEATHER, SEC_COUNT };

static int section = -1;               /* a section opened from a page, or -1 */
static int applying = -1;

/* Account section text fields. */
static struct text_field name_field = { "Username", 0, "", ACCOUNT_NAME_MAX, 0, 0, 0, 0, 0, 0, 0 };
static struct text_field pw_current = { "Current password", 0, "", ACCOUNT_PASSWORD_MAX, 1, 0, 0, 0, 0, 0, 0 };
static struct text_field pw_new = { "New password", 0, "", ACCOUNT_PASSWORD_MAX, 1, 0, 0, 0, 0, 0, 0 };
static struct text_field pw_confirm = { "Confirm new password", 0, "", ACCOUNT_PASSWORD_MAX, 1, 0, 0, 0, 0, 0, 0 };
static struct text_field *const account_fields[4] = { &name_field, &pw_current, &pw_new, &pw_confirm };
static int focus = -1;
static const char *message = 0;
static int message_ok = 0;

#define NAV_W 270
#define THUMB_W WALLPAPER_THUMB_W
#define THUMB_H WALLPAPER_THUMB_H


/* ---------- layout ---------- */

struct area { int x, y, w, h; };

static void content_area(struct window *w, struct area *a)
{
    a->x = w->x + NAV_W + 30;
    a->y = w->y + TITLE_BAR + 24;
    a->w = w->w - NAV_W - 30 - 30;
    a->h = w->h - TITLE_BAR - 44;
}


static void section_title(struct area *a, const char *title)
{
    gfx_text(&font_title, a->x, a->y, title, TEXT);
}

static void label(int x, int y, const char *text)
{
    gfx_text(&font_ui_bold, x, y, text, TEXT);
}


/* ---------- Wallpaper ---------- */

static void thumb_pos(struct area *a, int i, int *x, int *y)
{
    int cols = a->w >= 4 * THUMB_W + 3 * 16 ? 4 : 3;
    int gap = (a->w - cols * THUMB_W) / (cols - 1);

    *x = a->x + (i % cols) * (THUMB_W + gap);
    *y = a->y + 48 + (i / cols) * (THUMB_H + 40);
}

static void draw_wallpaper(struct area *a)
{
    section_title(a, "Wallpaper");

    if (wallpaper_count() == 0)
    {
        gfx_text(&font_ui, a->x, a->y + 48, "No wallpapers on this disk.", TEXT_DIM);
        return;
    }

    for (int i = 0; i < wallpaper_count(); i++)
    {
        int x, y;
        const unsigned int *thumb = wallpaper_thumbnail(i);
        int current = i == wallpaper_current();

        thumb_pos(a, i, &x, &y);

        if (thumb)
            gfx_pixels(x, y, THUMB_W, THUMB_H, thumb);
        else
            gfx_fill(x, y, THUMB_W, THUMB_H, theme.divider);

        /* Round the corners by painting the window colour over them. */
        gfx_round_outline(x - 1, y - 1, THUMB_W + 2, THUMB_H + 2, 10, theme.window, 255);
        gfx_round_outline(x, y, THUMB_W, THUMB_H, 9, theme.window, 255);

        if (current)
        {
            ui_glow_outline(x - 3, y - 3, THUMB_W + 6, THUMB_H + 6, 12, ACCENT_GLOW);
            gfx_circle(x + THUMB_W - 16, y + 16, 11, ACCENT, 255);
            gfx_mask(x + THUMB_W - 23, y + 9, &glyph_check, WHITE, 255);
        }
        else if (mouse_in(x, y, THUMB_W, THUMB_H))
        {
            gfx_round_outline(x - 2, y - 2, THUMB_W + 4, THUMB_H + 4, 11, TEXT, 140);
        }

        if (i == applying)
        {
            gfx_blend(x, y, THUMB_W, THUMB_H, 0x000000, 140);
            gfx_text_centered(&font_small, x + THUMB_W / 2, y + THUMB_H / 2 - 7,
                              "Applying...", WHITE, 0);
        }

        gfx_text_centered(current ? &font_ui_bold : &font_ui, x + THUMB_W / 2,
                          y + THUMB_H + 10, wallpaper_name(i), current ? TEXT : TEXT_DIM, 0);
    }
}


/* ---------- Appearance ---------- */

#define MODE_CARD_W 160
#define MODE_CARD_H 100
#define ACCENT_ROW  286         /* swatch row, from the content top */

static void mode_card_pos(struct area *a, int i, int *x, int *y)
{
    int gap = (a->w - 3 * MODE_CARD_W) / 2;

    *x = a->x + i * (MODE_CARD_W + gap);
    *y = a->y + 74;
}

/* A tiny picture of a window in each mode. */
static void draw_mode_preview(int x, int y, int mode)
{
    static const color_t bg[3] = { 0x0A1630, 0x1A1C21, 0xE4E8EF };
    static const color_t panel[3] = { 0x0D1A38, 0x2A2D34, 0xFFFFFF };
    static const color_t line[3] = { 0x8FB4FF, 0x9AA0AA, 0x8A94AA };

    gfx_round_rect(x, y, MODE_CARD_W, MODE_CARD_H, 12, bg[mode], 255);
    gfx_round_rect(x + 14, y + 14, MODE_CARD_W - 28, MODE_CARD_H - 28, 8, panel[mode], 255);
    gfx_round_rect(x + 24, y + 26, 50, 6, 3, line[mode], 255);
    gfx_round_rect(x + 24, y + 40, 90, 5, 2, line[mode], 140);
    gfx_round_rect(x + 24, y + 52, 70, 5, 2, line[mode], 140);
    gfx_round_rect(x + MODE_CARD_W - 62, y + MODE_CARD_H - 34, 34, 12, 6, ACCENT, 255);
}

static void swatch_pos(struct area *a, int i, int *cx, int *cy)
{
    *cx = a->x + 18 + i * 44;
    *cy = a->y + ACCENT_ROW;
}

static void draw_appearance(struct area *a)
{
    static const char *const modes[3] = { "Blue", "Dark", "Light" };
    int mode = settings_get(SET_MODE);
    int accent = settings_get(SET_ACCENT);

    section_title(a, "Appearance");
    label(a->x, a->y + 44, "Mode");

    for (int i = 0; i < 3; i++)
    {
        int x, y;
        mode_card_pos(a, i, &x, &y);

        draw_mode_preview(x, y, i);

        if (i == mode)
            ui_glow_outline(x - 3, y - 3, MODE_CARD_W + 6, MODE_CARD_H + 6, 14, ACCENT_GLOW);
        else if (mouse_in(x, y, MODE_CARD_W, MODE_CARD_H))
            gfx_round_outline(x - 2, y - 2, MODE_CARD_W + 4, MODE_CARD_H + 4, 13, TEXT, 140);

        gfx_text_centered(i == mode ? &font_ui_bold : &font_ui, x + MODE_CARD_W / 2,
                          y + MODE_CARD_H + 10, modes[i], i == mode ? TEXT : TEXT_DIM, 0);
    }

    char title[48];

    str_copy(title, "Accent colour: ", sizeof(title));
    str_append(title, accent_name(accent), sizeof(title));
    if (accent == 0)
        str_append(title, " (matches the wallpaper)", sizeof(title));
    label(a->x, a->y + ACCENT_ROW - 50, title);

    for (int i = 0; i <= ACCENT_COUNT; i++)
    {
        int cx, cy;
        swatch_pos(a, i, &cx, &cy);
        ui_swatch(cx, cy, 15, accent_color(i), i == accent);

        if (i == 0)
            gfx_text_centered(&font_ui_bold, cx, cy - font_ui_bold.height / 2, "A", WHITE, 0);
    }

    gfx_text(&font_small, a->x, a->y + ACCENT_ROW + 36,
             "Changes buttons, highlights, the dock glow and selections everywhere.", TEXT_FAINT);
}


/* ---------- Account ---------- */

#define AVATAR_ROW 144

static void account_layout(struct area *a)
{
    int col2 = a->x + a->w / 2 + 12;
    int fw = a->w / 2 - 12;

    name_field.x = a->x; name_field.y = a->y + 200; name_field.w = fw - 84; name_field.h = 38;
    pw_current.x = col2; pw_current.y = a->y + 72;  pw_current.w = fw; pw_current.h = 38;
    pw_new.x = col2;     pw_new.y = a->y + 140;     pw_new.w = fw;     pw_new.h = 38;
    pw_confirm.x = col2; pw_confirm.y = a->y + 208; pw_confirm.w = fw; pw_confirm.h = 38;
}

static void draw_account(struct area *a)
{
    section_title(a, "Account");
    account_layout(a);

    if (!account_exists())
    {
        gfx_text(&font_ui, a->x, a->y + 48,
                 "You're using MatrixOS as a guest (no disk), so there's", TEXT_DIM);
        gfx_text(&font_ui, a->x, a->y + 70, "no account to change.", TEXT_DIM);
        return;
    }

    /* Avatar + name. */
    char initial[2];
    str_initial(initial, account_username());
    gfx_circle(a->x + 28, a->y + 76, 28, avatar_color(), 255);
    gfx_text_centered(&font_title, a->x + 28, a->y + 76 - font_title.height / 2, initial, WHITE, 0);
    gfx_text(&font_title, a->x + 70, a->y + 56, account_username(), TEXT);
    gfx_text(&font_small, a->x + 70, a->y + 84, "Signed in on this MatrixBook", TEXT_DIM);

    /* Avatar colour. */
    gfx_text(&font_small, a->x, a->y + AVATAR_ROW - 30, "Avatar colour", TEXT_DIM);

    for (int i = 0; i <= ACCENT_COUNT; i++)
    {
        int cx = a->x + 13 + i * 32;

        ui_swatch(cx, a->y + AVATAR_ROW, 11, i == 0 ? ACCENT : accent_color(i),
                  i == settings_get(SET_AVATAR));
    }

    /* Username. */
    field_draw(&name_field, focus == 0);
    ui_small_button(name_field.x + name_field.w + 10, name_field.y + 3, 74, 32, "Rename", 1);

    /* Password. */
    label(pw_current.x, a->y + 34, "Change password");
    field_draw(&pw_current, focus == 1);
    field_draw(&pw_new, focus == 2);
    field_draw(&pw_confirm, focus == 3);
    ui_button(pw_confirm.x, pw_confirm.y + 54, pw_confirm.w, 38, "Change password", 1);

    if (message)
        gfx_text(&font_small, a->x, a->y + a->h - 70, message, message_ok ? SUCCESS : DANGER);

    /* Log out. */
    ui_button(a->x, a->y + a->h - 42, 120, 38, "Log out", 0);
}

static int valid_username(const char *name)
{
    if (!name[0])
        return 0;

    for (int i = 0; name[i]; i++)
    {
        char c = name[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 0;
    }

    return 1;
}

static void do_rename(void)
{
    if (!valid_username(name_field.text))
    {
        message = "Usernames can use letters, numbers, - and _";
        message_ok = 0;
    }
    else if (account_rename(name_field.text))
    {
        message = "Username changed";
        message_ok = 1;
        focus = -1;
    }
    else
    {
        message = "Couldn't save the new name to disk";
        message_ok = 0;
    }
}

static void do_change_password(void)
{
    if (str_len(pw_new.text) < 4)
    {
        message = "The new password needs at least 4 characters";
        message_ok = 0;
        focus = 2;
        return;
    }

    if (!str_eq(pw_new.text, pw_confirm.text))
    {
        message = "The new passwords don't match";
        message_ok = 0;
        field_clear(&pw_confirm);
        focus = 3;
        return;
    }

    if (account_change_password(pw_current.text, pw_new.text))
    {
        message = "Password changed. Use the new one next time you log in.";
        message_ok = 1;
        focus = -1;
    }
    else
    {
        message = "The current password is wrong";
        message_ok = 0;
        focus = 1;
    }

    field_clear(&pw_current);
    field_clear(&pw_new);
    field_clear(&pw_confirm);
}


/* ---------- Date & Time ---------- */

static const struct { int setting; const char *title; const char *detail; } time_options[3] = {
    { SET_CLOCK_24H, "24-hour clock", "Show 23:24 instead of 11:24 PM" },
    { SET_SECONDS, "Show seconds", "Add seconds to the clock" },
    { SET_SHOW_DATE, "Show the date", "Show the date next to the time in the top bar" },
};

static void toggle_row_pos(struct area *a, int i, int *y)
{
    *y = a->y + 150 + i * 64;
}

static void draw_time(struct area *a)
{
    int h, m, s, year, month, day;
    char text[24], date[48], num[8];

    section_title(a, "Date & Time");

    rtc_read(&h, &m, &s);
    rtc_read_date(&year, &month, &day);
    format_clock(text, h, m, s);

    str_copy(date, weekday_names[day_of_week(year, month, day)], sizeof(date));
    str_append(date, ", ", sizeof(date));
    str_append(date, month_names[month - 1], sizeof(date));
    str_append(date, " ", sizeof(date));
    str_number(num, (unsigned int)day);
    str_append(date, num, sizeof(date));
    str_append(date, ", ", sizeof(date));
    str_number(num, (unsigned int)year);
    str_append(date, num, sizeof(date));

    ui_hover(a->x, a->y + 44, a->w, 84, 14, 14);
    gfx_text(&font_title, a->x + 20, a->y + 60, text, TEXT);
    gfx_text(&font_ui, a->x + 20, a->y + 92, date, TEXT_DIM);

    for (int i = 0; i < 3; i++)
    {
        int y;
        toggle_row_pos(a, i, &y);

        gfx_text(&font_ui_bold, a->x, y + 4, time_options[i].title, TEXT);
        gfx_text(&font_small, a->x, y + 26, time_options[i].detail, TEXT_DIM);
        ui_toggle(a->x + a->w - 44, y + 8, settings_get(time_options[i].setting));

        if (i < 2)
            gfx_fill(a->x, y + 52, a->w, 1, theme.divider);
    }
}


/* ---------- Mouse ---------- */

static const char *const speeds[3] = { "Slow", "Normal", "Fast" };

static void draw_mouse(struct area *a)
{
    section_title(a, "Mouse");

    label(a->x, a->y + 50, "Pointer speed");
    gfx_text(&font_small, a->x, a->y + 72, "How far the pointer moves when you move the mouse", TEXT_DIM);
    ui_segmented(a->x, a->y + 96, 330, 40, speeds, 3, settings_get(SET_MOUSE_SPEED));

    label(a->x, a->y + 170, "Scroll speed");
    gfx_text(&font_small, a->x, a->y + 192, "How far lists and the Terminal move per wheel notch", TEXT_DIM);
    ui_segmented(a->x, a->y + 216, 330, 40, speeds, 3, settings_get(SET_SCROLL_SPEED));
}


/* ---------- Display ---------- */

#define RES_W 150
#define RES_H 44

static void res_pos(struct area *a, int i, int *x, int *y)
{
    *x = a->x + (i % 3) * (RES_W + 12);
    *y = a->y + 82 + (i / 3) * (RES_H + 12);
}

static void draw_display(struct area *a)
{
    char text[32], num[8];
    int can = graphics_can_change_mode();

    section_title(a, "Display");
    label(a->x, a->y + 50, "Resolution");

    for (int i = 0; i < graphics_mode_count(); i++)
    {
        int x, y, w, h;

        res_pos(a, i, &x, &y);
        graphics_mode(i, &w, &h);

        int on = w == screen_width && h == screen_height;

        str_number(text, (unsigned int)w);
        str_append(text, " x ", sizeof(text));
        str_number(num, (unsigned int)h);
        str_append(text, num, sizeof(text));

        if (on)
            gfx_round_rect(x, y, RES_W, RES_H, 10, ACCENT, 255);
        else
        {
            gfx_round_rect(x, y, RES_W, RES_H, 10, theme.field, theme.light ? 255 : 140);
            gfx_round_outline(x, y, RES_W, RES_H, 10, GLASS_EDGE, 60);
            if (can && mouse_in(x, y, RES_W, RES_H))
                ui_hover(x, y, RES_W, RES_H, 10, 30);
        }

        gfx_text_centered(on ? &font_ui_bold : &font_ui, x + RES_W / 2, y + (RES_H - font_ui.height) / 2,
                          text, on ? WHITE : (can ? TEXT : TEXT_FAINT), 0);
    }

    int y = a->y + 82 + 3 * (RES_H + 12) + 14;

    gfx_fill(a->x, y, a->w, 1, theme.divider);
    label(a->x, y + 18, "Graphics driver");
    gfx_text(&font_ui, a->x, y + 42, graphics_driver(), TEXT_DIM);

    if (!can)
        gfx_text(&font_small, a->x, y + 70,
                 "This graphics card can't change resolution while running (it uses the startup mode).",
                 TEXT_DIM);
    else
        gfx_text(&font_small, a->x, y + 70,
                 "Changes straight away and is remembered for the next start.", TEXT_DIM);
}

static void pick_resolution(int i)
{
    int w, h;

    graphics_mode(i, &w, &h);

    if (!graphics_set_mode(w, h))
        return;

    settings_set(SET_RESOLUTION, i);
    wallpaper_resize();
    desktop_screen_changed();
}


/* ---------- Sound ---------- */

static void volume_bar(struct area *a, int *x, int *y, int *w)
{
    *x = a->x + 44;
    *y = a->y + 108;
    *w = a->w - 88 > 360 ? 360 : a->w - 88;
}

static void draw_sound(struct area *a)
{
    int vx, vy, vw;
    int volume = settings_get(SET_VOLUME);
    char text[8];

    section_title(a, "Sound");

    label(a->x, a->y + 50, "Volume");
    gfx_text(&font_small, a->x, a->y + 72, "For music, alarms and system sounds", TEXT_DIM);

    volume_bar(a, &vx, &vy, &vw);

    /* Quieter / louder buttons and the slider between them. */
    ui_small_button(a->x, vy - 13, 32, 32, CHAR_MINUS, volume > 0);
    ui_small_button(vx + vw + 12, vy - 13, 32, 32, "+", volume < 10);

    int knob = vx + vw * volume / 10;

    gfx_round_rect(vx, vy, vw, 6, 3, theme.divider, 255);
    if (volume)
        gfx_round_rect(vx, vy, knob - vx, 6, 3, ACCENT, 255);
    gfx_circle(knob, vy + 3, 10, WHITE, 255);
    gfx_round_outline(knob - 10, vy - 7, 20, 20, 10, 0x000000, 40);

    str_number(text, (unsigned int)volume * 10);
    str_append(text, "%", sizeof(text));
    gfx_text(&font_ui_bold, vx + vw + 56, vy - 6, volume ? text : "Off", TEXT);

    int y = a->y + 150;

    gfx_fill(a->x, y, a->w, 1, theme.divider);
    gfx_text(&font_ui_bold, a->x, y + 16, "System sounds", TEXT);
    gfx_text(&font_small, a->x, y + 38, "Logging in, windows, clicks, alerts and screenshots", TEXT_DIM);
    ui_toggle(a->x + a->w - 44, y + 20, settings_get(SET_SOUNDS));

    gfx_fill(a->x, y + 70, a->w, 1, theme.divider);
    label(a->x, y + 88, "Sound device");
    gfx_text(&font_ui, a->x, y + 112, sound_device(), TEXT_DIM);
    ui_button(a->x, y + 146, 170, 38, "Play test sound", 0);
}

static void sound_event(struct area *a)
{
    int vx, vy, vw;
    int volume = settings_get(SET_VOLUME);

    volume_bar(a, &vx, &vy, &vw);

    if (mouse_in(a->x, vy - 13, 32, 32) && volume > 0)
        settings_set(SET_VOLUME, volume - 1);
    else if (mouse_in(vx + vw + 12, vy - 13, 32, 32) && volume < 10)
        settings_set(SET_VOLUME, volume + 1);
    else if (mouse_in(vx - 10, vy - 14, vw + 20, 34))
    {
        int v = ((mouse_x - vx) * 10 + vw / 2) / vw;
        settings_set(SET_VOLUME, v < 0 ? 0 : v > 10 ? 10 : v);
        if (!sound_effect("notification"))
            sound_chime(SOUND_TEST);
    }
    else if (mouse_in(a->x, a->y + 150, a->w, 64))
        settings_set(SET_SOUNDS, !settings_get(SET_SOUNDS));
    else if (mouse_in(a->x, a->y + 296, 170, 38))
    {
        if (!sound_effect("notification"))
            sound_chime(SOUND_TEST);
    }
}


/* ---------- About ---------- */

static void info_row(int x, int y, int w, const char *name, const char *value)
{
    gfx_text(&font_ui, x, y, name, TEXT_DIM);
    gfx_text(&font_ui, x + w - gfx_text_width(&font_ui, value), y, value, TEXT);
}

static void usage_bar(int x, int y, int w, unsigned int used, unsigned int total)
{
    int fill = total ? (int)(used * (unsigned int)w / total) : 0;   /* used is KB or a count: no overflow */

    if (fill > w) fill = w;
    if (fill < 6 && used) fill = 6;

    gfx_round_rect(x, y, w, 8, 4, theme.divider, 255);
    if (fill)
        gfx_round_rect(x, y, fill, 8, 4, ACCENT, 255);
}

static void draw_about(struct area *a)
{
    char value[64], num[12];
    int left = a->x, w = a->w;

    gfx_image(left, a->y, &logo_medium);
    gfx_text_spaced(&font_brand, left + logo_medium.w + 18, a->y + 6, "MATRIX OS", TEXT, 5);
    gfx_text(&font_small, left + logo_medium.w + 18, a->y + 32, "Version " MATRIX_VERSION " - Build " MATRIX_BUILD, TEXT_DIM);

    int y = a->y + 72;

    str_number(value, (unsigned int)screen_width);
    str_append(value, " x ", sizeof(value));
    str_number(num, (unsigned int)screen_height);
    str_append(value, num, sizeof(value));
    info_row(left, y, w, "Display", value);

    unsigned int used, free_bytes;
    memory_heap_stats(&used, &free_bytes);
    str_number(value, used / 1024 / 1024);
    str_append(value, " MB used of ", sizeof(value));
    str_number(num, memory_total_kb() / 1024);
    str_append(value, num, sizeof(value));
    str_append(value, " MB", sizeof(value));
    info_row(left, y + 34, w, "Memory", value);
    usage_bar(left, y + 58, w, used / 1024, memory_total_kb());

    int files, max_files;
    unsigned int bytes, total;
    matrixfs_stats(&files, &max_files, &bytes, &total);
    /* "1.2 MB of 55 MB used, 14 items" */
    str_number(value, bytes / (1024 * 1024));
    str_append(value, ".", sizeof(value));
    str_number(num, bytes % (1024 * 1024) * 10 / (1024 * 1024));
    str_append(value, num, sizeof(value));
    str_append(value, " MB of ", sizeof(value));
    str_number(num, total / (1024 * 1024));
    str_append(value, num, sizeof(value));
    str_append(value, " MB used, ", sizeof(value));
    str_number(num, (unsigned int)files);
    str_append(value, num, sizeof(value));
    str_append(value, files == 1 ? " item" : " items", sizeof(value));
    info_row(left, y + 84, w, "Storage", value);
    usage_bar(left, y + 108, w, bytes / 1024, total / 1024);

    if (ata_present())
    {
        str_number(value, ata_sector_count() / 2048);
        str_append(value, " MB disk, ", sizeof(value));
        str_append(value, matrixfs_disk_status() == 1 ? "files are saved" : "saving failed",
                   sizeof(value));
    }
    else
        str_copy(value, "No disk (memory only)", sizeof(value));
    info_row(left, y + 134, w, "Disk", value);

    {
        struct app_net_info n;
        char ip[20], num[4];

        net_info(&n);
        if (!n.card)
            str_copy(value, "No network card", sizeof(value));
        else if (!n.connected)
            str_copy(value, "Connecting...", sizeof(value));
        else
        {
            value[0] = 0;
            for (int i = 3; i >= 0; i--)
            {
                str_number(num, (n.ip >> (i * 8)) & 255);
                str_append(value, num, sizeof(value));
                if (i)
                    str_append(value, ".", sizeof(value));
            }
            str_copy(ip, value, sizeof(ip));
            str_copy(value, "Connected, ", sizeof(value));
            str_append(value, ip, sizeof(value));
        }
        info_row(left, y + 236, w, "Internet", value);
    }

    info_row(left, y + 168, w, "Account", account_username());

    unsigned int seconds = timer_ticks() / TIMER_HZ;
    str_number(value, seconds / 60);
    str_append(value, " min ", sizeof(value));
    str_number(num, seconds % 60);
    str_append(value, num, sizeof(value));
    str_append(value, " s", sizeof(value));
    info_row(left, y + 202, w, "Uptime", value);
}


static void draw_storage(struct area *a);
static void draw_power(struct area *a);
static void draw_multitask(struct area *a);

/* ---------- the new layout: a sidebar of pages, some with rows that open a section ---------- */

enum { PAGE_SYSTEM, PAGE_WIFI, PAGE_BLUETOOTH, PAGE_NETWORK, PAGE_MCLOUD,
       PAGE_PERSONAL, PAGE_NOTIFY, PAGE_FOCUS, PAGE_SCREEN_TIME,
       PAGE_PRIVACY, PAGE_UPDATE, PAGE_ABOUT, PAGE_COUNT };

enum { G_MONITOR, G_WIFI, G_BLUETOOTH, G_GLOBE, G_CLOUD, G_BRUSH, G_BELL, G_MOON,
       G_HOURGLASS, G_LOCK, G_REFRESH, G_INFO, G_SPEAKER, G_BATTERY, G_DRIVE, G_WINDOWS,
       G_PICTURE, G_PALETTE, G_CLOCK, G_MOUSE, G_PERSON, G_SUN };

static const struct { const char *name; int glyph; const char *subtitle; } pages[PAGE_COUNT] = {
    { "System",            G_MONITOR,   "Manage your MATRIX OS experience." },
    { "Wi-Fi",             G_WIFI,      "How this computer connects to the internet." },
    { "Bluetooth",         G_BLUETOOTH, "Wireless keyboards, mice and headphones." },
    { "Network",           G_GLOBE,     "Your connection and its addresses." },
    { "Mcloud",            G_CLOUD,     "Your files on all your devices." },
    { "Personalization",   G_BRUSH,     "Wallpaper, colours, the clock and the mouse." },
    { "Notifications",     G_BELL,      "Sounds and messages from MATRIX OS." },
    { "Focus",             G_MOON,      "Fewer interruptions when you need to concentrate." },
    { "Screen Time",       G_HOURGLASS, "How long MATRIX OS has been on today." },
    { "Privacy & Security", G_LOCK,     "Your password and locking the screen." },
    { "Software Update",   G_REFRESH,   "Keep MATRIX OS up to date." },
    { "About MATRIX OS",   G_INFO,      "This computer and its software." },
};

/* Sections opened from a page's rows (beyond the SEC_* ones above). */
enum { SEC_STORAGE = SEC_COUNT, SEC_POWER, SEC_MULTITASK, SEC_ALL };
#define SEC_NONE (-1)

static int page = PAGE_SYSTEM;
static int page_message;                /* Software Update: "checked" */

struct row { const char *title, *subtitle; int glyph, section; };

static const struct row system_rows[] = {
    { "Display",      "Brightness, resolution, and display settings", G_MONITOR, SEC_DISPLAY },
    { "Sound",        "Output, input, and sound effects",             G_SPEAKER, SEC_SOUND },
    { "Power",        "Battery, sleep, and performance",              G_BATTERY, SEC_POWER },
    { "Storage",      "Manage your storage and files",                G_DRIVE,   SEC_STORAGE },
    { "Multitasking", "Window behavior, Spaces, and productivity",    G_WINDOWS, SEC_MULTITASK },
};
static const struct row personal_rows[] = {
    { "Wallpaper",   "Pick the picture behind your desktop",        G_PICTURE, SEC_WALLPAPER },
    { "Appearance",  "Blue, Dark or Light, and the accent colour",  G_PALETTE, SEC_APPEARANCE },
    { "Date & Time", "12 or 24 hours, seconds, the date",           G_CLOCK,   SEC_TIME },
    { "Mouse",       "Pointer and scrolling speed",                 G_MOUSE,   SEC_MOUSE },
    { "Weather",     "Your city, and Celsius or Fahrenheit",        G_SUN,     SEC_WEATHER },
};
#define ROWS(r) (int)(sizeof(r) / sizeof(r[0]))

static struct text_field find_field = { 0, "Search Settings...", "", 30, 0, 0, 0, 0, 0, 0, 0 };
static int find_focused;

/* ---------- line-drawn signs ---------- */

static void ring(int cx, int cy, int r, int thick, color_t c, int alpha, int half)   /* half: 0 all, 1 top, 2 right */
{
    int r0 = (r - thick) * (r - thick), r1 = r * r;

    for (int y = cy - r; y <= (half == 1 ? cy : cy + r); y++)
        for (int x = (half == 2 ? cx + 1 : cx - r); x <= cx + r; x++)
        {
            int d = (x - cx) * (x - cx) + (y - cy) * (y - cy);
            if (d >= r0 && d <= r1)
                gfx_blend(x, y, 1, 1, c, alpha);
        }
}

static void draw_glyph(int g, int x, int y, int s, color_t c, color_t bg)
{
    int u = s / 10 > 0 ? s / 10 : 1;        /* stroke */
    int cx = x + s / 2, cy = y + s / 2;
    int t = u < 2 ? 2 : u;

    switch (g)
    {
    case G_MONITOR:
        gfx_round_outline(x, y + s / 10, s, s * 6 / 10, s / 8, c, 255);
        gfx_round_outline(x + 1, y + s / 10 + 1, s - 2, s * 6 / 10 - 2, s / 8 - 1, c, 255);
        gfx_fill(cx - t / 2, y + s * 7 / 10, t, s / 6, c);
        gfx_round_rect(cx - s / 4, y + s * 85 / 100, s / 2, t, 1, c, 255);
        break;

    case G_WIFI:
        for (int yy = 0; yy <= s * 8 / 10; yy++)
            for (int xx = -s / 2; xx <= s / 2; xx++)
            {
                int dy = s * 8 / 10 - yy, d2 = xx * xx + dy * dy;
                if (dy < (xx < 0 ? -xx : xx) * 8 / 10)
                    continue;
                int a = s * 15 / 100, b0 = s * 35 / 100, b1 = b0 + t, c0 = s * 62 / 100, c1 = c0 + t;
                if (d2 <= a * a || (d2 >= b0 * b0 && d2 <= b1 * b1) || (d2 >= c0 * c0 && d2 <= c1 * c1))
                    gfx_blend(cx + xx, y + s / 10 + yy, 1, 1, c, 255);
            }
        break;

    case G_BLUETOOTH:
        gfx_line(cx, y, cx, y + s, t, c, 255);
        gfx_line(cx, y, cx + s / 4, y + s / 4, t, c, 255);
        gfx_line(cx + s / 4, y + s / 4, cx - s / 4, y + s * 3 / 4, t, c, 255);
        gfx_line(cx, y + s, cx + s / 4, y + s * 3 / 4, t, c, 255);
        gfx_line(cx + s / 4, y + s * 3 / 4, cx - s / 4, y + s / 4, t, c, 255);
        break;

    case G_GLOBE:
        ring(cx, cy, s / 2, t, c, 255, 0);
        gfx_round_outline(cx - s / 5, y, s * 2 / 5, s, s / 5, c, 255);
        gfx_fill(x + 1, cy - t / 2, s - 2, t, c);
        gfx_fill(x + s / 8, y + s * 28 / 100, s * 3 / 4, 1, c);
        gfx_fill(x + s / 8, y + s * 72 / 100, s * 3 / 4, 1, c);
        break;

    case G_CLOUD:
    {
        int h = s * 6 / 10, yy = y + s / 5;
        gfx_circle(x + s * 30 / 100, yy + h * 62 / 100, h * 34 / 100, c, 255);
        gfx_circle(x + s * 55 / 100, yy + h * 45 / 100, h * 45 / 100, c, 255);
        gfx_circle(x + s * 76 / 100, yy + h * 66 / 100, h * 30 / 100, c, 255);
        gfx_round_rect(x + s * 12 / 100, yy + h * 60 / 100, s * 76 / 100, h * 38 / 100, h * 18 / 100, c, 255);
        gfx_circle(x + s * 30 / 100, yy + h * 62 / 100, h * 34 / 100 - t, bg, 255);
        gfx_circle(x + s * 55 / 100, yy + h * 45 / 100, h * 45 / 100 - t, bg, 255);
        gfx_circle(x + s * 76 / 100, yy + h * 66 / 100, h * 30 / 100 - t, bg, 255);
        gfx_round_rect(x + s * 12 / 100 + t, yy + h * 60 / 100, s * 76 / 100 - 2 * t, h * 38 / 100 - t, h * 15 / 100, bg, 255);
        break;
    }

    case G_BRUSH:
        gfx_line(x + s * 85 / 100, y + s * 10 / 100, x + s * 40 / 100, y + s * 58 / 100, t + 1, c, 255);
        gfx_circle(x + s * 28 / 100, y + s * 72 / 100, s / 6, c, 255);
        gfx_line(x + s * 28 / 100, y + s * 72 / 100, x + s * 8 / 100, y + s * 92 / 100, t + 1, c, 255);
        break;

    case G_BELL:
        gfx_circle(cx, y + s * 42 / 100, s * 30 / 100, c, 255);
        gfx_round_rect(cx - s * 30 / 100, y + s * 40 / 100, s * 60 / 100, s * 32 / 100, 2, c, 255);
        gfx_circle(cx, y + s * 42 / 100, s * 30 / 100 - t, bg, 255);
        gfx_fill(cx - s * 30 / 100 + t, y + s * 40 / 100, s * 60 / 100 - 2 * t, s * 30 / 100, bg);
        gfx_round_rect(x + s / 10, y + s * 72 / 100, s * 8 / 10, t, 1, c, 255);
        gfx_circle(cx, y + s * 86 / 100, s / 10, c, 255);
        gfx_fill(cx - t / 2, y + s * 4 / 100, t, s / 10, c);
        break;

    case G_MOON:
        gfx_circle(cx, cy, s * 42 / 100, c, 255);
        gfx_circle(cx + s * 22 / 100, cy - s * 16 / 100, s * 38 / 100, bg, 255);
        break;

    case G_HOURGLASS:
        gfx_round_rect(x + s / 8, y, s * 3 / 4, t, 1, c, 255);
        gfx_round_rect(x + s / 8, y + s - t, s * 3 / 4, t, 1, c, 255);
        gfx_line(x + s / 4, y + t, cx, cy, t, c, 255);
        gfx_line(x + s * 3 / 4, y + t, cx, cy, t, c, 255);
        gfx_line(cx, cy, x + s / 4, y + s - t, t, c, 255);
        gfx_line(cx, cy, x + s * 3 / 4, y + s - t, t, c, 255);
        break;

    case G_LOCK:
        gfx_round_rect(x + s / 8, y + s * 45 / 100, s * 3 / 4, s * 55 / 100, s / 8, c, 255);
        gfx_round_outline(x + s / 4, y + s / 20, s / 2, s * 70 / 100, s / 4, c, 255);
        gfx_round_outline(x + s / 4 + 1, y + s / 20 + 1, s / 2 - 2, s * 70 / 100 - 2, s / 4 - 1, c, 255);
        gfx_circle(cx, y + s * 70 / 100, s / 12, bg, 255);
        break;

    case G_REFRESH:
        for (int yy = -s / 2; yy <= s / 2; yy++)
            for (int xx = -s / 2; xx <= s / 2; xx++)
            {
                int d = xx * xx + yy * yy, r = s * 42 / 100;
                if (d < (r - t) * (r - t) || d > r * r)
                    continue;
                if ((xx > 0 && yy < 0 && -yy > xx / 3) || (xx < 0 && yy > 0 && yy > -xx / 3))
                    continue;
                gfx_blend(cx + xx, cy + yy, 1, 1, c, 255);
            }
        gfx_line(cx + s * 12 / 100, y + s * 6 / 100, cx + s * 30 / 100, y + s * 10 / 100, t, c, 255);
        gfx_line(cx + s * 12 / 100, y + s * 6 / 100, cx + s * 20 / 100, y + s * 26 / 100, t, c, 255);
        gfx_line(cx - s * 12 / 100, y + s * 94 / 100, cx - s * 30 / 100, y + s * 90 / 100, t, c, 255);
        gfx_line(cx - s * 12 / 100, y + s * 94 / 100, cx - s * 20 / 100, y + s * 74 / 100, t, c, 255);
        break;

    case G_INFO:
        ring(cx, cy, s / 2, t, c, 255, 0);
        gfx_fill(cx - t / 2, cy - s / 12, t, s * 28 / 100, c);
        gfx_circle(cx, cy - s / 5, t * 6 / 10 + 1, c, 255);
        break;

    case G_SPEAKER:
        gfx_round_rect(x, cy - s / 7, s / 5, s * 2 / 7 + 1, 1, c, 255);
        for (int k = 0; k < s * 28 / 100; k++)
            gfx_fill(x + s / 5 + k, cy - s / 7 - k * 9 / 10, 1, s * 2 / 7 + 1 + k * 18 / 10, c);
        ring(x + s * 45 / 100, cy, s * 25 / 100, t, c, 255, 2);
        ring(x + s * 45 / 100, cy, s * 45 / 100, t, c, 255, 2);
        break;

    case G_BATTERY:
        gfx_round_outline(x, y + s / 4, s * 88 / 100, s / 2, s / 10, c, 255);
        gfx_round_outline(x + 1, y + s / 4 + 1, s * 88 / 100 - 2, s / 2 - 2, s / 10 - 1, c, 255);
        gfx_round_rect(x + s / 10, y + s * 35 / 100, s * 35 / 100, s * 30 / 100, 2, c, 255);
        gfx_round_rect(x + s * 90 / 100, y + s * 40 / 100, s / 10, s / 5, 1, c, 255);
        break;

    case G_DRIVE:
        gfx_round_outline(x, y + s / 5, s, s * 6 / 10, s / 8, c, 255);
        gfx_round_outline(x + 1, y + s / 5 + 1, s - 2, s * 6 / 10 - 2, s / 8 - 1, c, 255);
        gfx_fill(x + 2, cy + s / 20, s - 4, t, c);
        gfx_round_rect(x + s * 15 / 100, cy + s * 18 / 100, s / 4, t, 1, c, 255);
        break;

    case G_WINDOWS:
        gfx_round_outline(x + s * 25 / 100, y + s / 8, s * 75 / 100, s * 55 / 100, s / 10, c, 255);
        gfx_round_rect(x, y + s * 35 / 100, s * 75 / 100, s * 55 / 100, s / 10, c, 255);
        gfx_round_rect(x + t, y + s * 35 / 100 + t, s * 75 / 100 - 2 * t, s * 55 / 100 - 2 * t, s / 12, bg, 255);
        break;

    case G_PICTURE:
        gfx_round_outline(x, y + s / 8, s, s * 3 / 4, s / 8, c, 255);
        gfx_round_outline(x + 1, y + s / 8 + 1, s - 2, s * 3 / 4 - 2, s / 8 - 1, c, 255);
        gfx_circle(x + s * 3 / 10, y + s * 35 / 100, s / 10, c, 255);
        gfx_line(x + s / 8, y + s * 75 / 100, x + s * 45 / 100, y + s * 48 / 100, t, c, 255);
        gfx_line(x + s * 45 / 100, y + s * 48 / 100, x + s * 85 / 100, y + s * 75 / 100, t, c, 255);
        break;

    case G_PALETTE:
        ring(cx, cy, s / 2, t, c, 255, 0);
        gfx_circle(x + s * 32 / 100, y + s * 40 / 100, s / 10, c, 255);
        gfx_circle(x + s / 2, y + s * 25 / 100, s / 10, c, 255);
        gfx_circle(x + s * 70 / 100, y + s * 40 / 100, s / 10, c, 255);
        gfx_circle(x + s * 62 / 100, y + s * 70 / 100, s / 8, c, 255);
        break;

    case G_CLOCK:
        ring(cx, cy, s / 2, t, c, 255, 0);
        gfx_line(cx, cy, cx, y + s / 5, t, c, 255);
        gfx_line(cx, cy, cx + s / 5, cy + s / 8, t, c, 255);
        break;

    case G_SUN:
        ring(cx, cy, s / 4, t, c, 255, 0);
        {
            static const signed char ray[8][2] = { { 0, 10 }, { 7, 7 }, { 10, 0 }, { 7, -7 },
                                                   { 0, -10 }, { -7, -7 }, { -10, 0 }, { -7, 7 } };
            for (int i = 0; i < 8; i++)
                gfx_line(cx + ray[i][0] * s * 38 / 1000, cy - ray[i][1] * s * 38 / 1000,
                         cx + ray[i][0] * s / 20, cy - ray[i][1] * s / 20, t, c, 255);
        }
        break;

    case G_MOUSE:
        gfx_round_outline(x + s / 5, y, s * 6 / 10, s, s * 3 / 10, c, 255);
        gfx_round_outline(x + s / 5 + 1, y + 1, s * 6 / 10 - 2, s - 2, s * 3 / 10 - 1, c, 255);
        gfx_fill(cx - t / 2, y + s / 6, t, s / 5, c);
        break;

    case G_PERSON:
        gfx_circle(cx, y + s * 30 / 100, s * 22 / 100, c, 255);
        gfx_round_rect(x + s * 12 / 100, y + s * 58 / 100, s * 76 / 100, s * 40 / 100, s * 20 / 100, c, 255);
        break;
    }
}

/* ---------- layout ---------- */

#define PROFILE_H 64
#define NAV_ROW   34

static int nav_row_y(struct window *w, int i)
{
    int y = w->y + TITLE_BAR + 14 + PROFILE_H + 12 + i * NAV_ROW;
    if (i > PAGE_MCLOUD) y += 13;
    if (i > PAGE_SCREEN_TIME) y += 13;
    return y;
}

static void find_layout(struct window *w)
{
    find_field.w = 260;
    find_field.h = 32;
    find_field.x = w->x + w->w - 100 - find_field.w;
    find_field.y = w->y + (TITLE_BAR - find_field.h) / 2;
}

static void open_page(int p)
{
    page = p;
    section = SEC_NONE;
    focus = -1;
    message = 0;
    page_message = 0;
}

/* A page's own rows (System and Personalization). */
static const struct row *page_rows(int p, int *n)
{
    if (p == PAGE_SYSTEM) { *n = ROWS(system_rows); return system_rows; }
    if (p == PAGE_PERSONAL) { *n = ROWS(personal_rows); return personal_rows; }
    *n = 0;
    return 0;
}

#define ROW_H 54

static int hero_h(void) { return page == PAGE_SYSTEM || page == PAGE_UPDATE ? 136 : 0; }

static int row_y(struct area *a, int i)
{
    return a->y + 72 + (hero_h() ? hero_h() + 12 : 0) + i * (ROW_H + 6);
}

/* ---------- drawing ---------- */

static void card(int x, int y, int w, int h)
{
    gfx_round_rect(x, y, w, h, 14, theme.light ? 0xFFFFFF : 0x0E1A36, theme.light ? 230 : 170);
    gfx_round_outline(x, y, w, h, 14, theme.light ? 0xC8D0DE : 0x5A86D8, theme.light ? 255 : 90);
}

static void chevron(int x, int cy, color_t c)
{
    gfx_line(x, cy - 6, x + 6, cy, 2, c, 255);
    gfx_line(x + 6, cy, x, cy + 6, 2, c, 255);
}

static void draw_profile(struct window *w)
{
    int x = w->x + 16, y = w->y + TITLE_BAR + 14, cw = NAV_W - 32;
    int on = section == SEC_ACCOUNT;

    card(x, y, cw, PROFILE_H);
    if (on)
        gfx_round_outline(x, y, cw, PROFILE_H, 14, ACCENT_GLOW, 220);
    else if (mouse_in(x, y, cw, PROFILE_H))
        ui_hover(x, y, cw, PROFILE_H, 14, 20);

    gfx_circle(x + 36, y + PROFILE_H / 2, 21, theme.light ? 0xC9D2E3 : 0x9DA8BD, 255);
    draw_glyph(G_PERSON, x + 24, y + PROFILE_H / 2 - 13, 24, 0xF4F7FC, 0);

    gfx_text(&font_ui_bold, x + 68, y + 13, account_username(), TEXT);
    gfx_text(&font_small, x + 68, y + 36, "Account, Mcloud, and more", TEXT_DIM);
    chevron(x + cw - 22, y + PROFILE_H / 2, TEXT_DIM);
}

static void draw_nav(struct window *w)
{
    int sidebar_bg = theme.light ? 0xEEF2F8 : 0x0A1430;

    gfx_blend(w->x + 1, w->y + TITLE_BAR + 1, NAV_W, w->h - TITLE_BAR - 2, sidebar_bg, 120);
    gfx_fill(w->x + NAV_W, w->y + TITLE_BAR + 1, 1, w->h - TITLE_BAR - 2, theme.divider);

    draw_profile(w);

    for (int i = 0; i < PAGE_COUNT; i++)
    {
        int x = w->x + 14, y = nav_row_y(w, i), rw = NAV_W - 28;
        int on = i == page && section != SEC_ACCOUNT;

        if (i == PAGE_PERSONAL || i == PAGE_PRIVACY)
            gfx_fill(x + 6, y - 8, rw - 12, 1, theme.divider);

        if (on)
        {
            gfx_round_rect(x, y, rw, NAV_ROW - 4, 10, ACCENT, 255);
            gfx_gradient_v(x + 10, y + 1, rw - 20, (NAV_ROW - 4) / 2, 0xFFFFFF, ACCENT, 40);
            ui_glow_outline(x, y, rw, NAV_ROW - 4, 10, ACCENT_GLOW);
        }
        else if (mouse_in(x, y, rw, NAV_ROW - 4))
            ui_hover(x, y, rw, NAV_ROW - 4, 10, 22);

        draw_glyph(pages[i].glyph, x + 12, y + (NAV_ROW - 4 - 20) / 2, 20, on ? WHITE : TEXT,
                   on ? ACCENT : (theme.light ? 0xF2F5FA : 0x0C1734));
        gfx_text(&font_ui, x + 46, y + (NAV_ROW - 4 - font_ui.height) / 2, pages[i].name, on ? WHITE : TEXT);
    }
}

static void draw_find(struct window *w)
{
    find_layout(w);
    gfx_round_rect(find_field.x, find_field.y, find_field.w, find_field.h, 16, theme.field, theme.light ? 255 : 150);
    gfx_round_outline(find_field.x, find_field.y, find_field.w, find_field.h, 16,
                      find_focused ? ACCENT_GLOW : GLASS_EDGE, find_focused ? 230 : 70);
    gfx_mask(find_field.x + 12, find_field.y + (find_field.h - glyph_search.h) / 2, &glyph_search, TEXT_DIM, 255);

    int ty = find_field.y + (find_field.h - font_ui.height) / 2;
    int end = gfx_text(&font_ui, find_field.x + 36, ty,
                       find_field.text[0] ? find_field.text : find_field.placeholder,
                       find_field.text[0] ? TEXT : TEXT_DIM);
    if (find_focused)
        gfx_fill((find_field.text[0] ? end : find_field.x + 36) + 1, find_field.y + 8, 2, find_field.h - 16, ACCENT_GLOW);
}

/* Search results: page and row names that start with (or contain) what was typed. */
#define MAX_FOUND 6
static int found_page[MAX_FOUND], found_section[MAX_FOUND];
static const char *found_name[MAX_FOUND];

static int contains_nocase(const char *text, const char *part)
{
    for (int i = 0; text[i]; i++)
    {
        int k = 0;
        while (part[k] && text[i + k])
        {
            char a = text[i + k], b = part[k];
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b)
                break;
            k++;
        }
        if (!part[k])
            return 1;
    }
    return 0;
}

static int find_results(void)
{
    int n = 0;

    if (!find_field.text[0])
        return 0;

    for (int p = 0; p < PAGE_COUNT && n < MAX_FOUND; p++)
        if (contains_nocase(pages[p].name, find_field.text))
        {
            found_page[n] = p; found_section[n] = SEC_NONE; found_name[n] = pages[p].name; n++;
        }

    for (int p = 0; p < PAGE_COUNT; p++)
    {
        int rows;
        const struct row *r = page_rows(p, &rows);

        for (int i = 0; i < rows && n < MAX_FOUND; i++)
            if (contains_nocase(r[i].title, find_field.text))
            {
                found_page[n] = p; found_section[n] = r[i].section; found_name[n] = r[i].title; n++;
            }
    }

    static const struct { const char *name; int page, section; } extra[] = {
        { "Account", PAGE_SYSTEM, SEC_ACCOUNT }, { "Password", PAGE_PRIVACY, SEC_ACCOUNT },
        { "Username", PAGE_SYSTEM, SEC_ACCOUNT }, { "Resolution", PAGE_SYSTEM, SEC_DISPLAY },
        { "Volume", PAGE_SYSTEM, SEC_SOUND }, { "Dark mode", PAGE_PERSONAL, SEC_APPEARANCE },
        { "Accent colour", PAGE_PERSONAL, SEC_APPEARANCE }, { "Clock", PAGE_PERSONAL, SEC_TIME },
        { "Weather", PAGE_PERSONAL, SEC_WEATHER }, { "City", PAGE_PERSONAL, SEC_WEATHER },
        { "Celsius", PAGE_PERSONAL, SEC_WEATHER }, { "Fahrenheit", PAGE_PERSONAL, SEC_WEATHER },
        { "Internet", PAGE_NETWORK, SEC_NONE }, { "IP address", PAGE_NETWORK, SEC_NONE },
        { "Memory", PAGE_ABOUT, SEC_NONE }, { "Version", PAGE_ABOUT, SEC_NONE },
    };
    for (unsigned i = 0; i < sizeof(extra) / sizeof(extra[0]) && n < MAX_FOUND; i++)
        if (contains_nocase(extra[i].name, find_field.text))
        {
            found_page[n] = extra[i].page; found_section[n] = extra[i].section; found_name[n] = extra[i].name; n++;
        }
    return n;
}

static void draw_find_results(void)
{
    int n = find_focused ? find_results() : 0;

    if (!find_focused || !find_field.text[0])
        return;

    int x = find_field.x, y = find_field.y + find_field.h + 6, w = find_field.w;
    int h = (n ? n * 34 : 34) + 12;

    ui_glass_strong(x, y, w, h, 12);
    if (!n)
        gfx_text(&font_ui, x + 16, y + 6 + (34 - font_ui.height) / 2, "No results", TEXT_DIM);
    for (int i = 0; i < n; i++)
    {
        int ry = y + 6 + i * 34;
        if (mouse_in(x + 6, ry, w - 12, 34))
            gfx_round_rect(x + 6, ry, w - 12, 34, 8, ACCENT, 255);
        gfx_text(&font_ui, x + 18, ry + (34 - font_ui.height) / 2, found_name[i],
                 mouse_in(x + 6, ry, w - 12, 34) ? WHITE : TEXT);
    }
}

static void page_header(struct area *a, int glyph, const char *title, const char *subtitle)
{
    gfx_round_gradient(a->x, a->y, 54, 54, 15, gfx_mix(ACCENT, 0xFFFFFF, 40), gfx_mix(ACCENT, 0x000000, 90), 255);
    ui_glow_outline(a->x, a->y, 54, 54, 15, ACCENT_GLOW);
    draw_glyph(glyph, a->x + 13, a->y + 13, 28, WHITE, gfx_mix(ACCENT, 0x000000, 40));
    gfx_text(&font_title, a->x + 72, a->y + 3, title, TEXT);
    gfx_text(&font_ui, a->x + 72, a->y + 31, subtitle, TEXT_DIM);
}

static void draw_hero(struct area *a, const char *status, const char *button)
{
    int x = a->x, y = a->y + 72, w = a->w, h = hero_h();
    struct image laptop;
    char text[48];

    gfx_round_gradient(x, y, w, h, 18, theme.light ? 0xDCE8FF : 0x123A8C, theme.light ? 0xF4F8FF : 0x081634, 255);
    ui_glow_outline(x, y, w, h, 18, ACCENT_GLOW);

    int tx = x + 30;
    if (pack_picture("laptop", &laptop) && w > 560)
    {
        gfx_image(x + 24, y + (h - laptop.h) / 2, &laptop);
        tx = x + 24 + laptop.w + 24;
    }
    else
        gfx_image(x + 30, y + 30, &logo_medium);

    gfx_text_spaced(&font_brand, tx, y + 26, "MATRIX OS", TEXT, 6);
    int bw = button ? gfx_text_width(&font_ui_bold, button) + 40 : 0;
    str_copy(text, "Version " MATRIX_VERSION " (Build " MATRIX_BUILD ")", sizeof(text));
    if (button && tx + gfx_text_width(&font_ui, text) + 20 > x + w - bw - 28)
        str_copy(text, "Version " MATRIX_VERSION, sizeof(text));
    gfx_text(&font_ui, tx, y + 60, text, TEXT);

    gfx_circle(tx + 10, y + 99, 10, SUCCESS, 255);
    gfx_mask(tx + 10 - glyph_check.w / 2, y + 99 - glyph_check.h / 2, &glyph_check, WHITE, 255);
    gfx_text(&font_ui, tx + 30, y + 99 - font_ui.height / 2, status, TEXT);

    if (button && w > 600)
    {
        int bx = x + w - bw - 28, by = y + (h - 42) / 2;
        int hover = mouse_in(bx, by, bw, 42);
        gfx_round_rect(bx, by, bw, 42, 21, hover ? gfx_mix(ACCENT, 0xFFFFFF, 40) : ACCENT, 255);
        ui_glow_outline(bx, by, bw, 42, 21, ACCENT_GLOW);
        gfx_text_centered(&font_ui_bold, bx + bw / 2, by + (42 - font_ui_bold.height) / 2, button, WHITE, 0);
    }
}

static int hero_button_hit(struct area *a, const char *button)
{
    int w = a->w, bw = gfx_text_width(&font_ui_bold, button) + 40;
    return w > 600 && mouse_in(a->x + w - bw - 28, a->y + 72 + (hero_h() - 42) / 2, bw, 42);
}

static void draw_rows(struct area *a, const struct row *rows, int n)
{
    for (int i = 0; i < n; i++)
    {
        int y = row_y(a, i), hover = mouse_in(a->x, y, a->w, ROW_H);
        color_t bg = theme.light ? 0xFFFFFF : 0x0E1A36;

        card(a->x, y, a->w, ROW_H);
        if (hover)
            ui_hover(a->x, y, a->w, ROW_H, 14, 22);
        draw_glyph(rows[i].glyph, a->x + 24, y + (ROW_H - 30) / 2, 30, TEXT, bg);
        gfx_text(&font_ui_bold, a->x + 76, y + 12, rows[i].title, TEXT);
        gfx_text(&font_small, a->x + 76, y + 34, rows[i].subtitle, TEXT_DIM);
        chevron(a->x + a->w - 30, y + ROW_H / 2, hover ? TEXT : TEXT_DIM);
    }
}

/* A card of "name   value" lines. */
static void info_card(int x, int y, int w, const char *const *names, const char *const *values, int n)
{
    card(x, y, w, 20 + n * 40);
    for (int i = 0; i < n; i++)
    {
        int ry = y + 10 + i * 40;
        if (i)
            gfx_fill(x + 18, ry, w - 36, 1, theme.divider);
        gfx_text(&font_ui, x + 20, ry + (40 - font_ui.height) / 2, names[i], TEXT);
        gfx_text(&font_ui, x + w - 20 - gfx_text_width(&font_ui, values[i]), ry + (40 - font_ui.height) / 2,
                 values[i], TEXT_DIM);
    }
}

static void ip_text(char *out, int max, unsigned int ip)
{
    char num[4];
    out[0] = 0;
    for (int i = 3; i >= 0; i--)
    {
        str_number(num, (ip >> (i * 8)) & 255);
        str_append(out, num, max);
        if (i)
            str_append(out, ".", max);
    }
}

/* A toggle line in a card. */
static void toggle_card(int x, int y, int w, const char *title, const char *detail, int on)
{
    card(x, y, w, 66);
    gfx_text(&font_ui_bold, x + 20, y + 14, title, TEXT);
    gfx_text(&font_small, x + 20, y + 38, detail, TEXT_DIM);
    ui_toggle(x + w - 74, y + 20, on);
}

static void draw_page(struct area *a)
{
    struct app_net_info net;
    char v1[40], v2[40], v3[40], v4[40];

    page_header(a, pages[page].glyph, pages[page].name, pages[page].subtitle);
    net_info(&net);

    int y = a->y + 72, n;
    const struct row *rows = page_rows(page, &n);

    switch (page)
    {
    case PAGE_SYSTEM:
        draw_hero(a, "Your system is up to date.", "Check for Updates");
        draw_rows(a, rows, n);
        break;

    case PAGE_PERSONAL:
        draw_rows(a, rows, n);
        break;

    case PAGE_UPDATE:
        draw_hero(a, page_message ? "Checked just now: no updates." : "Your system is up to date.", "Check Now");
        y += hero_h() + 18;
        gfx_text(&font_small, a->x + 4, y, "MATRIX OS updates are installed from a new disk image while MATRIX OS is closed.", TEXT_DIM);
        gfx_text(&font_small, a->x + 4, y + 20, "Your files and your account are kept.", TEXT_DIM);
        break;

    case PAGE_WIFI:
        toggle_card(a->x, y, a->w, "Wi-Fi", "This computer has no Wi-Fi card: it connects with a network cable.", 0);
        y += 82;
        {
            const char *names[2] = { "Wired network (Ethernet)", "Network card" };
            const char *values[2] = { net.connected ? "Connected" : net.card ? "Connecting..." : "Not connected",
                                      net.card ? "Intel PRO/1000" : "None found" };
            info_card(a->x, y, a->w, names, values, 2);
        }
        break;

    case PAGE_BLUETOOTH:
        toggle_card(a->x, y, a->w, "Bluetooth", "No Bluetooth adapter was found on this computer.", 0);
        break;

    case PAGE_NETWORK:
    {
        ip_text(v1, sizeof(v1), net.ip);
        ip_text(v2, sizeof(v2), net.gateway);
        ip_text(v3, sizeof(v3), net.dns);
        str_copy(v4, net.connected ? "Connected" : net.card ? "Connecting..." : "No network card", sizeof(v4));
        const char *names[4] = { "Status", "IP address", "Router", "DNS server" };
        const char *values[4] = { v4, net.connected ? v1 : "-", net.connected ? v2 : "-", net.connected ? v3 : "-" };
        info_card(a->x, y, a->w, names, values, 4);
        break;
    }

    case PAGE_MCLOUD:
        card(a->x, y, a->w, 110);
        draw_glyph(G_CLOUD, a->x + 26, y + 26, 56, ACCENT_GLOW, theme.light ? 0xFFFFFF : 0x0E1A36);
        gfx_text(&font_ui_bold, a->x + 104, y + 30, "Mcloud is coming soon", TEXT);
        gfx_text(&font_small, a->x + 104, y + 56, "Keep your Documents, Pictures and Notes on every device.", TEXT_DIM);
        break;

    case PAGE_NOTIFY:
        toggle_card(a->x, y, a->w, "Sounds", "Startup, login, screenshot and message sounds", settings_get(SET_SOUNDS));
        y += 82;
        toggle_card(a->x, y, a->w, "Show the date in the menu bar", "Next to the clock, top right", settings_get(SET_SHOW_DATE));
        break;

    case PAGE_FOCUS:
        toggle_card(a->x, y, a->w, "Do Not Disturb", "Silences system sounds until you turn it off", !settings_get(SET_SOUNDS));
        break;

    case PAGE_SCREEN_TIME:
    {
        unsigned int minutes = timer_ticks() / TIMER_HZ / 60;
        str_number(v1, minutes / 60);
        str_append(v1, " h ", sizeof(v1));
        str_number(v2, minutes % 60);
        str_append(v1, v2, sizeof(v1));
        str_append(v1, " min", sizeof(v1));
        card(a->x, y, a->w, 110);
        gfx_text(&font_small, a->x + 24, y + 20, "ON SINCE MATRIX OS STARTED", TEXT_DIM);
        gfx_text(&font_display, a->x + 22, y + 40, v1, TEXT);
        break;
    }

    case PAGE_PRIVACY:
    {
        card(a->x, y, a->w, ROW_H);
        draw_glyph(G_LOCK, a->x + 24, y + (ROW_H - 30) / 2, 30, TEXT, theme.light ? 0xFFFFFF : 0x0E1A36);
        gfx_text(&font_ui_bold, a->x + 76, y + 12, "Password", TEXT);
        gfx_text(&font_small, a->x + 76, y + 34, "Change the password you log in with", TEXT_DIM);
        chevron(a->x + a->w - 30, y + ROW_H / 2, TEXT_DIM);
        y += ROW_H + 8;
        card(a->x, y, a->w, ROW_H);
        draw_glyph(G_PERSON, a->x + 24, y + (ROW_H - 30) / 2, 30, TEXT, 0);
        gfx_text(&font_ui_bold, a->x + 76, y + 12, "Lock Screen", TEXT);
        gfx_text(&font_small, a->x + 76, y + 34, "Ask for your password before anyone can use MATRIX OS", TEXT_DIM);
        chevron(a->x + a->w - 30, y + ROW_H / 2, TEXT_DIM);
        y += ROW_H + 8;
        {
            char text[64], num[12];
            int n = cookies_count();
            card(a->x, y, a->w, ROW_H);
            draw_glyph(G_GLOBE, a->x + 24, y + (ROW_H - 30) / 2, 30, TEXT, theme.light ? 0xFFFFFF : 0x0E1A36);
            gfx_text(&font_ui_bold, a->x + 76, y + 12, "Website data", TEXT);
            str_number(num, (unsigned int)n);
            str_copy(text, num, sizeof(text));
            str_append(text, n == 1 ? " cookie: sites use them to keep you logged in" : " cookies: sites use them to keep you logged in", sizeof(text));
            gfx_text(&font_small, a->x + 76, y + 34, text, TEXT_DIM);
            ui_button(a->x + a->w - 120, y + (ROW_H - 34) / 2, 100, 34, "Clear", 0);
        }
        y += ROW_H + 20;
        gfx_text(&font_small, a->x + 4, y, "Passwords are stored as a salted SHA-256 hash, never as text.", TEXT_DIM);
        break;
    }

    case PAGE_ABOUT:
    {
        struct area b = { a->x, a->y + 72, a->w, a->h - 72 };
        draw_about(&b);
        break;
    }
    }
}

/* ---------- Weather ---------- */

static struct text_field city_field = { 0, "Search for a city...", "", 40, 0, 0, 0, 0, 0, 0, 0 };
static int city_focused;

static void weather_layout(struct area *a)
{
    city_field.x = a->x;
    city_field.y = a->y + 150;
    city_field.w = a->w - 2 * 118 - 20;
    city_field.h = 38;
}

static void draw_weather_section(struct area *a)
{
    section_title(a, "Weather");
    weather_layout(a);

    /* Where it is now. */
    card(a->x, a->y + 44, a->w, 72);
    draw_glyph(G_SUN, a->x + 20, a->y + 64, 32, ACCENT, theme.field);
    gfx_text(&font_small, a->x + 70, a->y + 58, "The weather widget shows", TEXT_DIM);
    gfx_text(&font_title, a->x + 70, a->y + 78, weather_place(), TEXT);

    /* Find a place. */
    gfx_text(&font_small, a->x, a->y + 128, "Change the city", TEXT_DIM);
    field_draw(&city_field, city_focused);
    ui_small_button(city_field.x + city_field.w + 10, city_field.y + 3, 108, 32, "Search", city_field.text[0] != 0);
    ui_small_button(city_field.x + city_field.w + 128, city_field.y + 3, 118, 32, "Use my location", 1);

    int y = city_field.y + 52, st = weather_search_status();
    if (st == 1)
        gfx_text(&font_ui, a->x, y, "Searching...", TEXT_DIM);
    else if (st == 3)
        gfx_text(&font_ui, a->x, y, "No places found with that name.", TEXT_DIM);
    else if (st == 4)
        gfx_text(&font_ui, a->x, y, "Couldn't reach the weather service. Check the internet connection.", DANGER);
    for (int i = 0; i < weather_result_count(); i++)
    {
        int ry = y + i * 50;
        ui_hover(a->x, ry, a->w, 46, 12, 12);
        gfx_text(&font_ui_bold, a->x + 14, ry + 6, weather_result_name(i), TEXT);
        gfx_text(&font_small, a->x + 14, ry + 26, weather_result_detail(i), TEXT_DIM);
        chevron(a->x + a->w - 20, ry + 23, TEXT_DIM);
    }

    /* Units. */
    int uy = a->y + a->h - 60;
    gfx_text(&font_ui_bold, a->x, uy + 4, "Temperature", TEXT);
    gfx_text(&font_small, a->x, uy + 26, "How the widget shows it", TEXT_DIM);
    for (int i = 0; i < 2; i++)
    {
        int bx = a->x + a->w - 250 + i * 126, on = weather_celsius() == (i == 0);
        gfx_round_rect(bx, uy + 4, 120, 36, 18, on ? ACCENT : theme.field, 255);
        gfx_text_centered(&font_ui, bx + 60, uy + 22 - font_ui.height / 2, i == 0 ? "Celsius" : "Fahrenheit",
                          on ? WHITE : TEXT, 0);
    }
}

/* The section opened from a row: a back button, then the section itself. */
static void draw_section(struct area *a)
{
    int hover = mouse_in(a->x - 4, a->y - 4, 160, 30);
    gfx_line(a->x + 7, a->y + 4, a->x + 1, a->y + 10, 2, hover ? TEXT : TEXT_DIM, 255);
    gfx_line(a->x + 1, a->y + 10, a->x + 7, a->y + 16, 2, hover ? TEXT : TEXT_DIM, 255);
    gfx_text(&font_ui, a->x + 18, a->y + 10 - font_ui.height / 2,
             section == SEC_ACCOUNT && page != PAGE_PRIVACY ? "Back" : pages[page].name,
             hover ? TEXT : TEXT_DIM);

    struct area b = { a->x, a->y + 40, a->w, a->h - 40 };

    switch (section)
    {
    case SEC_WALLPAPER:  draw_wallpaper(&b); break;
    case SEC_APPEARANCE: draw_appearance(&b); break;
    case SEC_ACCOUNT:    draw_account(&b); break;
    case SEC_TIME:       draw_time(&b); break;
    case SEC_MOUSE:      draw_mouse(&b); break;
    case SEC_WEATHER:    draw_weather_section(&b); break;
    case SEC_DISPLAY:    draw_display(&b); break;
    case SEC_SOUND:      draw_sound(&b); break;
    case SEC_STORAGE:    draw_storage(&b); break;
    case SEC_POWER:      draw_power(&b); break;
    case SEC_MULTITASK:  draw_multitask(&b); break;
    }
}

void settings_draw(struct window *w)
{
    struct area a;

    draw_nav(w);

    content_area(w, &a);
    gfx_set_clip(a.x - 8, a.y - 8, a.w + 16, a.h + 16);
    if (section != SEC_NONE)
        draw_section(&a);
    else
        draw_page(&a);
    gfx_reset_clip();

    /* The search box sits in the title bar. */
    gfx_set_clip(w->x + 1, w->y + 1, w->w - 2, w->h - 2);
    draw_find(w);
    draw_find_results();
    gfx_reset_clip();
}

/* The area that holds a section's own controls (below the back button). */
static void section_area(struct window *w, struct area *b)
{
    content_area(w, b);
    b->y += 40;
    b->h -= 40;
}

static void open_section(int s)
{
    section = s;
    focus = -1;
    message = 0;

    if (s == SEC_ACCOUNT)
    {
        field_set(&name_field, account_username());
        field_clear(&pw_current);
        field_clear(&pw_new);
        field_clear(&pw_confirm);
    }
}

/* The search box in the title bar takes clicks there. */
int settings_title_hit(struct window *w)
{
    find_layout(w);
    return mouse_in(find_field.x, find_field.y, find_field.w, find_field.h);
}

/* A click outside the sections' own controls: the sidebar, search, rows... -> 1 */
static int nav_press(struct window *w, struct area *a)
{
    /* Search results. */
    if (find_focused && find_field.text[0])
    {
        int n = find_results(), x = find_field.x, y = find_field.y + find_field.h + 6;

        for (int i = 0; i < n; i++)
            if (mouse_in(x + 6, y + 6 + i * 34, find_field.w - 12, 34))
            {
                open_page(found_page[i]);
                if (found_section[i] != SEC_NONE)
                    open_section(found_section[i]);
                find_focused = 0;
                field_clear(&find_field);
                return 1;
            }
    }

    find_layout(w);
    if (mouse_in(find_field.x, find_field.y, find_field.w, find_field.h))
    {
        find_focused = 1;
        focus = -1;
        field_click(&find_field, mouse_x);
        return 1;
    }
    find_focused = 0;

    if (mouse_in(w->x + 16, w->y + TITLE_BAR + 14, NAV_W - 32, PROFILE_H))
    {
        open_page(PAGE_SYSTEM);
        open_section(SEC_ACCOUNT);
        return 1;
    }

    for (int i = 0; i < PAGE_COUNT; i++)
        if (mouse_in(w->x + 14, nav_row_y(w, i), NAV_W - 28, NAV_ROW - 4))
        {
            open_page(i);
            return 1;
        }

    if (section != SEC_NONE)
    {
        if (mouse_in(a->x - 4, a->y - 4, 160, 30))
        {
            section = SEC_NONE;
            focus = -1;
            return 1;
        }
        return 0;
    }

    int n;
    const struct row *rows = page_rows(page, &n);

    for (int i = 0; i < n; i++)
        if (mouse_in(a->x, row_y(a, i), a->w, ROW_H))
        {
            open_section(rows[i].section);
            return 1;
        }

    int y = a->y + 72;

    switch (page)
    {
    case PAGE_SYSTEM:
        if (hero_button_hit(a, "Check for Updates"))
            open_page(PAGE_UPDATE), page_message = 1;
        break;
    case PAGE_UPDATE:
        if (hero_button_hit(a, "Check Now"))
            page_message = 1;
        break;
    case PAGE_NOTIFY:
        if (mouse_in(a->x, y, a->w, 66))
            settings_set(SET_SOUNDS, !settings_get(SET_SOUNDS));
        else if (mouse_in(a->x, y + 82, a->w, 66))
            settings_set(SET_SHOW_DATE, !settings_get(SET_SHOW_DATE));
        break;
    case PAGE_FOCUS:
        if (mouse_in(a->x, y, a->w, 66))
            settings_set(SET_SOUNDS, !settings_get(SET_SOUNDS));
        break;
    case PAGE_PRIVACY:
        if (mouse_in(a->x, y, a->w, ROW_H))
            open_section(SEC_ACCOUNT);
        else if (mouse_in(a->x, y + ROW_H + 8, a->w, ROW_H))
            desktop_lock_screen();
        else if (mouse_in(a->x + a->w - 120, y + 2 * (ROW_H + 8) + (ROW_H - 34) / 2, 100, 34))
            cookies_clear();
        break;
    }
    return 1;
}

/* ---------- Storage, Power, Multitasking ---------- */

static void draw_storage(struct area *a)
{
    char value[64], num[12];
    int files, max_files;
    unsigned int bytes, total;

    section_title(a, "Storage");
    matrixfs_stats(&files, &max_files, &bytes, &total);

    str_number(value, bytes / (1024 * 1024));
    str_append(value, ".", sizeof(value));
    str_number(num, bytes % (1024 * 1024) * 10 / (1024 * 1024));
    str_append(value, num, sizeof(value));
    str_append(value, " MB of ", sizeof(value));
    str_number(num, total / (1024 * 1024));
    str_append(value, num, sizeof(value));
    str_append(value, " MB used", sizeof(value));

    card(a->x, a->y + 48, a->w, 110);
    gfx_text(&font_ui_bold, a->x + 20, a->y + 66, "This PC", TEXT);
    gfx_text(&font_ui, a->x + a->w - 20 - gfx_text_width(&font_ui, value), a->y + 66, value, TEXT_DIM);
    usage_bar(a->x + 20, a->y + 100, a->w - 40, bytes / 1024, total / 1024);
    str_number(value, (unsigned int)files);
    str_append(value, files == 1 ? " item saved" : " items saved", sizeof(value));
    gfx_text(&font_small, a->x + 20, a->y + 124, value, TEXT_DIM);

    gfx_text(&font_small, a->x + 4, a->y + 180, "System files (apps, wallpapers and icons) are kept in the System folder.", TEXT_DIM);
    gfx_text(&font_small, a->x + 4, a->y + 200, "Files you delete go to the Trash first.", TEXT_DIM);

    int bx = a->x, by = a->y + 232;
    ui_button(bx, by, 150, 38, "Open Files", 1);
    ui_button(bx + 162, by, 150, 38, "Open Trash", 0);
}

static void draw_power(struct area *a)
{
    section_title(a, "Power");

    card(a->x, a->y + 48, a->w, 80);
    draw_glyph(G_BATTERY, a->x + 22, a->y + 73, 32, SUCCESS, 0);
    gfx_text(&font_ui_bold, a->x + 72, a->y + 62, "Plugged in", TEXT);
    gfx_text(&font_small, a->x + 72, a->y + 86, "This computer runs from the mains: the battery shows 100%.", TEXT_DIM);

    ui_button(a->x, a->y + 150, 150, 38, "Shut Down", 1);
    ui_button(a->x + 162, a->y + 150, 150, 38, "Restart", 0);
    ui_button(a->x + 324, a->y + 150, 150, 38, "Lock Screen", 0);
    ui_button(a->x + 486, a->y + 150, 150, 38, "Log Out", 0);
    gfx_text(&font_small, a->x + 4, a->y + 206,
             "Shut Down turns the computer off (ACPI). Your files are already saved.", TEXT_DIM);
}

static void draw_multitask(struct area *a)
{
    static const char *const tips[][2] = {
        { "Snap windows", "Drag a window to the left or right edge to fill half the screen, or to the top to fill it." },
        { "Switch windows", "Hold Alt and press Tab to pick another window." },
        { "Minimize", "The yellow button tucks a window into the dock; click its icon to bring it back." },
        { "Show Desktop", "Window > Show Desktop in the menu bar tucks every window away." },
    };

    section_title(a, "Multitasking");
    for (int i = 0; i < 4; i++)
    {
        int y = a->y + 48 + i * 74;
        card(a->x, y, a->w, 64);
        gfx_text(&font_ui_bold, a->x + 20, y + 12, tips[i][0], TEXT);
        gfx_text(&font_small, a->x + 20, y + 36, tips[i][1], TEXT_DIM);
    }
}

/* ---------- window ---------- */



void settings_event(struct window *w, struct event *e)
{
    struct area a, page_area;

    content_area(w, &page_area);
    section_area(w, &a);

    if (e->type == EVENT_MOVE || e->type == EVENT_RELEASE)
        return;

    desktop_request_redraw();

    if (e->type == EVENT_KEY)
    {
        if (find_focused)
        {
            if (e->key == 27)
            {
                find_focused = 0;
                field_clear(&find_field);
            }
            else if (field_key(&find_field, e->key) && find_results() > 0)
            {
                open_page(found_page[0]);
                if (found_section[0] != SEC_NONE)
                    open_section(found_section[0]);
                find_focused = 0;
                field_clear(&find_field);
            }
            return;
        }

        if (section == SEC_WEATHER && city_focused)
        {
            if (e->key == 27)
                city_focused = 0;
            else if (field_key(&city_field, e->key) && city_field.text[0])
                weather_search(city_field.text);
            return;
        }

        if (section != SEC_ACCOUNT || focus < 0 || !account_exists())
            return;

        if (e->key == '\t')
        {
            focus = (focus + 1) % 4;
            return;
        }

        if (e->key == 27)
        {
            focus = -1;
            return;
        }

        if (field_key(account_fields[focus], e->key))
        {
            if (focus == 0)
                do_rename();
            else if (focus < 3)
                focus++;
            else
                do_change_password();
        }
        return;
    }

    if (e->type != EVENT_PRESS)
        return;

    /* Sidebar, search, back, a page's rows and buttons. */
    if (section == SEC_NONE || mouse_x < page_area.x - 10 || mouse_y < page_area.y + 36 ||
        (find_focused && find_field.text[0]))
    {
        nav_press(w, &page_area);
        return;
    }

    switch (section)
    {
    case SEC_WALLPAPER:
        for (int i = 0; i < wallpaper_count(); i++)
        {
            int x, y;
            thumb_pos(&a, i, &x, &y);

            if (mouse_in(x, y, THUMB_W, THUMB_H) && i != wallpaper_current())
            {
                /* Show "Applying..." while it loads and scales. */
                applying = i;
                settings_draw(w);
                graphics_present();
                wallpaper_set(i);
                applying = -1;
                return;
            }
        }
        break;

    case SEC_APPEARANCE:
        for (int i = 0; i < 3; i++)
        {
            int x, y;
            mode_card_pos(&a, i, &x, &y);

            if (mouse_in(x, y, MODE_CARD_W, MODE_CARD_H))
                settings_set(SET_MODE, i);
        }

        for (int i = 0; i <= ACCENT_COUNT; i++)
        {
            int cx, cy;
            swatch_pos(&a, i, &cx, &cy);

            if (mouse_in(cx - 18, cy - 18, 36, 36))
                settings_set(SET_ACCENT, i);
        }
        break;

    case SEC_ACCOUNT:
        if (!account_exists())
            break;

        account_layout(&a);
        focus = -1;

        for (int i = 0; i <= ACCENT_COUNT; i++)
        {
            int cx = a.x + 13 + i * 32;

            if (mouse_in(cx - 14, a.y + AVATAR_ROW - 14, 28, 28))
                settings_set(SET_AVATAR, i);
        }

        for (int i = 0; i < 4; i++)
        {
            struct text_field *f = account_fields[i];

            if (mouse_in(f->x, f->y, f->w, f->h))
            {
                focus = i;
                field_click(f, mouse_x);
            }
        }

        if (mouse_in(name_field.x + name_field.w + 10, name_field.y, 74, 38))
            do_rename();
        else if (mouse_in(pw_confirm.x, pw_confirm.y + 54, pw_confirm.w, 38))
            do_change_password();
        else if (mouse_in(a.x, a.y + a.h - 42, 120, 38))
            desktop_logout();
        break;

    case SEC_WEATHER:
    {
        weather_layout(&a);
        city_focused = 0;
        int y = city_field.y + 52, uy = a.y + a.h - 60;
        if (mouse_in(city_field.x, city_field.y, city_field.w, city_field.h))
        {
            city_focused = 1;
            field_click(&city_field, mouse_x);
        }
        else if (mouse_in(city_field.x + city_field.w + 10, city_field.y, 108, 38) && city_field.text[0])
            weather_search(city_field.text);
        else if (mouse_in(city_field.x + city_field.w + 128, city_field.y, 118, 38))
            weather_locate();
        for (int i = 0; i < weather_result_count(); i++)
            if (mouse_in(a.x, y + i * 50, a.w, 46))
            {
                weather_choose(i);
                field_clear(&city_field);
                break;
            }
        for (int i = 0; i < 2; i++)
            if (mouse_in(a.x + a.w - 250 + i * 126, uy + 4, 120, 36))
                weather_set_celsius(i == 0);
        break;
    }

    case SEC_TIME:
        for (int i = 0; i < 3; i++)
        {
            int y;
            toggle_row_pos(&a, i, &y);

            if (mouse_in(a.x, y, a.w, 52))
            {
                int id = time_options[i].setting;
                settings_set(id, !settings_get(id));
            }
        }
        break;

    case SEC_DISPLAY:
        if (!graphics_can_change_mode())
            break;

        for (int i = 0; i < graphics_mode_count(); i++)
        {
            int x, y;
            res_pos(&a, i, &x, &y);

            if (mouse_in(x, y, RES_W, RES_H))
            {
                pick_resolution(i);
                return;
            }
        }
        break;

    case SEC_SOUND:
        sound_event(&a);
        break;

    case SEC_STORAGE:
        if (mouse_in(a.x, a.y + 232, 150, 38))
        {
            files_open_folder(FS_ROOT);
            window_open(APP_FILES);
        }
        else if (mouse_in(a.x + 162, a.y + 232, 150, 38))
        {
            int t = matrixfs_resolve(FS_ROOT, "/Trash");
            files_open_folder(t >= 0 ? t : FS_ROOT);
            window_open(APP_FILES);
        }
        break;

    case SEC_POWER:
        if (mouse_in(a.x, a.y + 150, 150, 38))
            power_off();
        else if (mouse_in(a.x + 162, a.y + 150, 150, 38))
            power_restart();
        else if (mouse_in(a.x + 324, a.y + 150, 150, 38))
            desktop_lock_screen();
        else if (mouse_in(a.x + 486, a.y + 150, 150, 38))
            desktop_logout();
        break;

    case SEC_MOUSE:
    {
        int hit = ui_segment_hit(a.x, a.y + 96, 330, 40, 3);

        if (hit >= 0)
            settings_set(SET_MOUSE_SPEED, hit);

        hit = ui_segment_hit(a.x, a.y + 216, 330, 40, 3);

        if (hit >= 0)
            settings_set(SET_SCROLL_SPEED, hit);
        break;
    }
    }
}


/* ========================================
   Matrix Hub: every app, ready to open
   ======================================== */

#define HUB_COLS 4
#define HUB_CELL_W 92
#define HUB_CELL_H 96

static int hub_items(int *items, int max)
{
    static const int builtin[3] = { APP_FILES, APP_TERMINAL, APP_SETTINGS };
    int n = 0;

    for (int i = 0; i < 3 && n < max; i++)
        items[n++] = builtin[i];

    for (int i = 0; i < app_count() && n < max; i++)
        items[n++] = 100 + i;

    return n;
}

static void hub_cell(struct window *w, int i, int *x, int *y)
{
    int grid_w = HUB_COLS * HUB_CELL_W;

    *x = w->x + (w->w - grid_w) / 2 + (i % HUB_COLS) * HUB_CELL_W;
    *y = w->y + TITLE_BAR + 70 + (i / HUB_COLS) * HUB_CELL_H;
}

static const char *item_name(int item)
{
    if (item >= 100)
        return app_name(item - 100);

    return item == APP_FILES ? "Files" : item == APP_TERMINAL ? "Terminal" : "Settings";
}

static int item_icon(int item)
{
    if (item >= 100)
        return icon_for_app(item - 100);

    return item == APP_FILES ? ICON_FILES : item == APP_TERMINAL ? ICON_TERMINAL : ICON_SETTINGS;
}

/* Tall enough for every app (rows of HUB_COLS) and the note under them. */
int hub_height(void)
{
    int items[16];
    int rows = (hub_items(items, 16) + HUB_COLS - 1) / HUB_COLS;

    return TITLE_BAR + 70 + rows * HUB_CELL_H + 44;
}

void hub_draw(struct window *w)
{
    int items[16];
    int n = hub_items(items, 16);

    gfx_image(w->x + 24, w->y + TITLE_BAR + 20, &logo_tiny);
    gfx_text(&font_title, w->x + 24 + logo_tiny.w + 12, w->y + TITLE_BAR + 16, "Apps", TEXT);

    for (int i = 0; i < n; i++)
    {
        int x, y;
        hub_cell(w, i, &x, &y);

        if (mouse_in(x, y - 6, HUB_CELL_W, HUB_CELL_H - 6))
            ui_hover(x + 4, y - 6, HUB_CELL_W - 8, HUB_CELL_H - 8, 14, 22);

        draw_app_icon(item_icon(items[i]), x + (HUB_CELL_W - 52) / 2, y, 52);
        gfx_text_centered(&font_small, x + HUB_CELL_W / 2, y + 60, item_name(items[i]), TEXT, 0);
    }

    gfx_text(&font_small, w->x + 24, w->y + w->h - 32,
             "Apps run on their own: if one crashes, only that app closes.", TEXT_FAINT);
}

void hub_event(struct window *w, struct event *e)
{
    int items[16];
    int n = hub_items(items, 16);

    if (e->type != EVENT_PRESS)
        return;

    for (int i = 0; i < n; i++)
    {
        int x, y;
        hub_cell(w, i, &x, &y);

        if (mouse_in(x, y - 6, HUB_CELL_W, HUB_CELL_H - 6))
        {
            launch_item(items[i]);
            return;
        }
    }
}
