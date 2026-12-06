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
       SEC_MOUSE, SEC_ABOUT, SEC_COUNT };

static const char *const section_names[SEC_COUNT] = {
    "Wallpaper", "Appearance", "Display", "Sound", "Account", "Date & Time", "Mouse", "About",
};

static int section = SEC_WALLPAPER;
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

#define NAV_W 184
#define THUMB_W WALLPAPER_THUMB_W
#define THUMB_H WALLPAPER_THUMB_H


/* ---------- layout ---------- */

struct area { int x, y, w, h; };

static void content_area(struct window *w, struct area *a)
{
    a->x = w->x + NAV_W + 28;
    a->y = w->y + TITLE_BAR + 20;
    a->w = w->w - NAV_W - 28 - 24;
    a->h = w->h - TITLE_BAR - 40;
}

static void nav_item(struct window *w, int i, int *x, int *y)
{
    *x = w->x + 12;
    *y = w->y + TITLE_BAR + 14 + i * 44;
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
    int gap = (a->w - 3 * THUMB_W) / 2;

    *x = a->x + (i % 3) * (THUMB_W + gap);
    *y = a->y + 48 + (i / 3) * (THUMB_H + 40);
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
    gfx_text(&font_small, left + logo_medium.w + 18, a->y + 32, "Version 4.8 - MatrixBook", TEXT_DIM);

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


/* ---------- window ---------- */

void settings_draw(struct window *w)
{
    struct area a;

    /* Section list. */
    gfx_fill(w->x + NAV_W + 8, w->y + TITLE_BAR + 1, 1, w->h - TITLE_BAR - 2, theme.divider);

    for (int i = 0; i < SEC_COUNT; i++)
    {
        int x, y;
        nav_item(w, i, &x, &y);

        if (i == section)
            gfx_round_rect(x, y, NAV_W - 12, 36, 10, ACCENT, 255);
        else if (mouse_in(x, y, NAV_W - 12, 36))
            ui_hover(x, y, NAV_W - 12, 36, 10, 22);

        gfx_text(i == section ? &font_ui_bold : &font_ui, x + 14, y + (36 - font_ui.height) / 2,
                 section_names[i], i == section ? WHITE : TEXT);
    }

    content_area(w, &a);
    gfx_set_clip(a.x - 6, a.y - 6, a.w + 12, a.h + 12);

    switch (section)
    {
    case SEC_WALLPAPER:  draw_wallpaper(&a); break;
    case SEC_APPEARANCE: draw_appearance(&a); break;
    case SEC_ACCOUNT:    draw_account(&a); break;
    case SEC_TIME:       draw_time(&a); break;
    case SEC_MOUSE:      draw_mouse(&a); break;
    case SEC_ABOUT:      draw_about(&a); break;
    case SEC_DISPLAY:    draw_display(&a); break;
    case SEC_SOUND:      draw_sound(&a); break;
    }

    gfx_reset_clip();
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

void settings_event(struct window *w, struct event *e)
{
    struct area a;

    content_area(w, &a);

    if (e->type == EVENT_MOVE || e->type == EVENT_RELEASE)
        return;

    desktop_request_redraw();

    if (e->type == EVENT_KEY)
    {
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

    for (int i = 0; i < SEC_COUNT; i++)
    {
        int x, y;
        nav_item(w, i, &x, &y);

        if (mouse_in(x, y, NAV_W - 12, 36))
        {
            open_section(i);
            return;
        }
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
