/*
 * MatrixOS boot splash and login screens
 *
 *   boot_splash()  black screen, logo fades in, loading bar
 *   login()        first boot: create an account
 *                  later boots: enter your password
 *                  no disk: guest login
 */
#include "../include/ui.h"

#define SPLASH_TICKS (TIMER_HZ * 5 / 2)


/* ========================================
   Boot splash
   ======================================== */

void boot_splash(void)
{
    unsigned int start = timer_ticks();
    int cx = screen_width / 2;
    int logo_y = screen_height / 2 - logo_huge.h - 20;
    int bar_w = 260;
    int bar_x = cx - bar_w / 2;
    int bar_y = screen_height / 2 + 80;
    int last_fill = -1;

    for (;;)
    {
        unsigned int elapsed = timer_ticks() - start;

        if (elapsed > SPLASH_TICKS)
            elapsed = SPLASH_TICKS;

        /* Logo and title fade in over the first 40%. */
        int fade = (int)(elapsed * 255 / (SPLASH_TICKS * 2 / 5));
        int fill = (int)(elapsed * bar_w / SPLASH_TICKS);

        if (fade > 255)
            fade = 255;

        if (fill != last_fill || fade < 255)
        {
            gfx_fill(0, 0, screen_width, screen_height, BLACK);
            gfx_image_alpha(cx - logo_huge.w / 2, logo_y, &logo_huge, fade);
            gfx_text_centered(&font_brand_large, cx, logo_y + logo_huge.h + 26,
                              "MATRIX OS", gfx_mix(BLACK, WHITE, fade), 10);

            gfx_round_rect(bar_x, bar_y, bar_w, 4, 2, 0xFFFFFF, 40);
            if (fill > 0)
                gfx_round_rect(bar_x, bar_y, fill, 4, 2, ACCENT_GLOW, 255);

            graphics_present();
            last_fill = fill;
        }

        if (elapsed >= SPLASH_TICKS)
            break;

        ui_wait();
    }

    timer_sleep(TIMER_HZ / 4);
    ui_input_reset();
}


/* ========================================
   Shared background: dimmed wallpaper + clock
   ======================================== */

static void draw_lock_background(void)
{
    int hour, minute, second, year, month, day;
    char text[48];

    gfx_copy_screen(wallpaper_pixels());
    gfx_blend(0, 0, screen_width, screen_height, 0x000000, 110);

    rtc_read(&hour, &minute, &second);
    rtc_read_date(&year, &month, &day);

    /* Big clock (AM/PM shown smaller underneath with the date). */
    format_clock(text, hour, minute, second);

    int n = str_len(text);
    int pm = n > 3 && text[n - 1] == 'M';

    if (pm)
        text[n - 3] = 0;

    gfx_text_centered(&font_clock, screen_width / 2, 44, text, WHITE, 0);

    char ampm[4] = "";

    if (pm)
    {
        ampm[0] = hour < 12 ? 'A' : 'P';
        ampm[1] = 'M';
    }

    str_copy(text, weekday_names[day_of_week(year, month, day)], sizeof(text));
    str_append(text, ", ", sizeof(text));
    str_append(text, month_names[month - 1], sizeof(text));
    str_append(text, " ", sizeof(text));
    char num[8];
    str_number(num, (unsigned int)day);
    str_append(text, num, sizeof(text));

    if (ampm[0])
    {
        str_append(text, "  ", sizeof(text));
        str_append(text, ampm, sizeof(text));
    }

    gfx_text_centered(&font_ui, screen_width / 2, 44 + font_clock.height + 2,
                      text, 0xD0D8E8, 0);
}

/* Changes when the clock needs redrawing (each second if seconds are shown). */
static int clock_minute(void)
{
    int h, m, s;

    rtc_read(&h, &m, &s);
    return settings_get(SET_SECONDS) ? m * 60 + s : m;
}


/* ========================================
   Generic form loop
   ======================================== */

struct form
{
    struct text_field *fields;
    int count;
    int focus;
    int bx, by, bw, bh;            /* the main button */
    const char *message;
    color_t message_color;
    void (*draw)(struct form *f);
};

/*
 * Run a form until it's submitted (Enter on the last field, or the
 * button). Returns 1 on submit.
 */
#ifdef KBD_DEBUG
static unsigned int login_keys_seen;
static unsigned char login_last_keys[4];
#endif

static int form_run(struct form *f)
{
    int redraw = 1;
    int last_minute = clock_minute();
    int hover = mouse_in(f->bx, f->by, f->bw, f->bh);

    cursor_show(mouse_x, mouse_y);

    for (;;)
    {
        struct event e;
        int submit = 0;

        while (ui_next_event(&e))
        {
            if (e.type == EVENT_MOVE)
            {
                int now = mouse_in(f->bx, f->by, f->bw, f->bh);

                if (now != hover)
                {
                    hover = now;
                    redraw = 1;
                }
            }
            else if (e.type == EVENT_PRESS)
            {
                if (mouse_in(f->bx, f->by, f->bw, f->bh))
                    submit = 1;

                for (int i = 0; i < f->count; i++)
                {
                    struct text_field *t = &f->fields[i];

                    if (mouse_in(t->x, t->y, t->w, t->h))
                    {
                        f->focus = i;
                        field_click(t, mouse_x);
                        redraw = 1;
                    }
                }
            }
            else if (e.type == EVENT_KEY)
            {
                redraw = 1;
#ifdef KBD_DEBUG
                login_keys_seen++;
                login_last_keys[login_keys_seen % 4] = (unsigned char)e.key;
#endif

                if (e.key == '\t')
                    f->focus = (f->focus + 1) % f->count;
                else if (field_key(&f->fields[f->focus], e.key))
                {
                    if (f->focus == f->count - 1)
                        submit = 1;
                    else
                        f->focus++;
                }
            }
        }

        if (submit)
            return 1;

        int minute = clock_minute();

        if (minute != last_minute)
        {
            last_minute = minute;
            redraw = 1;
        }

#ifdef KBD_DEBUG
        {
            static unsigned int next_dbg;
            if (timer_ticks() >= next_dbg)
            {
                next_dbg = timer_ticks() + TIMER_HZ / 2;
                redraw = 1;
            }
        }
#endif
        if (redraw)
        {
            f->draw(f);
#ifdef KBD_DEBUG
            {
                char dbg[300], n[12];
                keyboard_debug(dbg, sizeof(dbg));
                str_append(dbg, " seen ", sizeof(dbg));
                str_number(n, login_keys_seen);
                str_append(dbg, n, sizeof(dbg));
                str_append(dbg, " keys", sizeof(dbg));
                for (int k = 1; k <= 4; k++)
                {
                    unsigned char c = login_last_keys[(login_keys_seen + k) % 4];
                    str_append(dbg, " ", sizeof(dbg));
                    str_number(n, c);
                    str_append(dbg, n, sizeof(dbg));
                }
                str_append(dbg, " len ", sizeof(dbg));
                str_number(n, (unsigned int)str_len(f->fields[f->focus].text));
                str_append(dbg, n, sizeof(dbg));
                str_append(dbg, " focus ", sizeof(dbg));
                str_number(n, (unsigned int)f->focus);
                str_append(dbg, n, sizeof(dbg));
                gfx_fill(0, screen_height - 30, screen_width, 30, 0);
                gfx_text(&font_ui, 10, screen_height - 26, dbg, 0xFFFF66);
            }
#endif
            graphics_present();
            redraw = 0;
        }
        else
        {
            ui_wait();
        }
    }
}


/* ========================================
   First boot: create an account
   ======================================== */

#define SETUP_W 420
#define SETUP_H 430

static void draw_setup(struct form *f)
{
    int x = (screen_width - SETUP_W) / 2;
    int y = (screen_height - SETUP_H) / 2 + 20;

    gfx_copy_screen(wallpaper_pixels());
    gfx_blend(0, 0, screen_width, screen_height, 0x000000, 90);

    ui_glass_strong(x, y, SETUP_W, SETUP_H, 22);
    gfx_image(x + (SETUP_W - logo_medium.w) / 2, y + 26, &logo_medium);
    gfx_text_centered(&font_title, x + SETUP_W / 2, y + 74, "Welcome to MatrixOS", TEXT, 0);
    gfx_text_centered(&font_ui, x + SETUP_W / 2, y + 102,
                      "Create your account to get started", TEXT_DIM, 0);

    for (int i = 0; i < f->count; i++)
        field_draw(&f->fields[i], i == f->focus);

    ui_button(f->bx, f->by, f->bw, f->bh, "Create account", 1);

    if (f->message)
        gfx_text_centered(&font_small, x + SETUP_W / 2, f->by + f->bh + 12,
                          f->message, f->message_color, 0);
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

static void setup_screen(void)
{
    int x = (screen_width - SETUP_W) / 2;
    int y = (screen_height - SETUP_H) / 2 + 20;
    int fx = x + 40, fw = SETUP_W - 80;

    struct text_field fields[3] = {
        { "Username", "Pick a name", "", ACCOUNT_NAME_MAX, 0, fx, y + 160, fw, 40, 0, 0 },
        { "Password", "At least 4 characters", "", ACCOUNT_PASSWORD_MAX, 1, fx, y + 228, fw, 40, 0, 0 },
        { "Confirm password", "Type it again", "", ACCOUNT_PASSWORD_MAX, 1, fx, y + 296, fw, 40, 0, 0 },
    };

    struct form f = { fields, 3, 0, fx, y + 358, fw, 42, 0, DANGER, draw_setup };

    for (;;)
    {
        form_run(&f);

        if (!valid_username(fields[0].text))
        {
            f.message = "Username: letters, numbers, - and _ only";
            f.focus = 0;
        }
        else if (str_len(fields[1].text) < 4)
        {
            f.message = "The password needs at least 4 characters";
            f.focus = 1;
        }
        else if (!str_eq(fields[1].text, fields[2].text))
        {
            f.message = "The passwords don't match";
            field_clear(&fields[2]);
            f.focus = 2;
        }
        else
        {
            f.message = "Creating your account...";
            f.message_color = TEXT_DIM;
            draw_setup(&f);
            graphics_present();

            int ok = account_create(fields[0].text, fields[1].text);

            field_clear(&fields[1]);
            field_clear(&fields[2]);

            if (ok)
                return;

            f.message = "Couldn't save the account to disk";
            f.message_color = DANGER;
            f.focus = 1;
        }
    }
}


/* ========================================
   Every boot after that: password
   ======================================== */

#define LOGIN_W 360
#define LOGIN_H 300

static void draw_login(struct form *f)
{
    int x = (screen_width - LOGIN_W) / 2;
    int y = screen_height / 2 - 70;

    draw_lock_background();
    ui_glass_strong(x, y, LOGIN_W, LOGIN_H, 22);

    /* Avatar: circle with the first letter of the name. */
    int cx = x + LOGIN_W / 2;
    char initial[2];
    str_initial(initial, account_username());

    gfx_circle(cx, y + 50, 30, avatar_color(), 255);
    gfx_round_outline(cx - 30, y + 20, 60, 60, 30, 0xFFFFFF, 90);
    gfx_text_centered(&font_title, cx, y + 50 - font_title.height / 2, initial, WHITE, 0);

    gfx_text_centered(&font_title, cx, y + 92, account_username(), TEXT, 0);

    for (int i = 0; i < f->count; i++)
        field_draw(&f->fields[i], i == f->focus);

    ui_button(f->bx, f->by, f->bw, f->bh, "Log in", 1);

    if (f->message)
        gfx_text_centered(&font_small, cx, f->by + f->bh + 14, f->message,
                          f->message_color, 0);
}

static void password_screen(void)
{
    int x = (screen_width - LOGIN_W) / 2;
    int y = screen_height / 2 - 70;

    struct text_field field = { 0, "Password", "", ACCOUNT_PASSWORD_MAX, 1,
                                x + 40, y + 140, LOGIN_W - 80, 42, 0, 0 };
    struct form f = { &field, 1, 0, x + 40, y + 198, LOGIN_W - 80, 42,
                      0, DANGER, draw_login };

    for (;;)
    {
        form_run(&f);

        f.message = "Checking...";
        f.message_color = TEXT_DIM;
        draw_login(&f);
        graphics_present();

        int ok = account_check_password(field.text);
        field_clear(&field);

        if (ok)
            return;

        sound_effect("error");
        f.message = "Wrong password. Try again.";
        f.message_color = DANGER;
        timer_sleep(TIMER_HZ / 2);          /* slow down guessing */
        ui_input_reset();
    }
}


/* ========================================
   No disk: guest
   ======================================== */

static void draw_guest(struct form *f)
{
    int x = (screen_width - LOGIN_W) / 2;
    int y = screen_height / 2 - 70;
    int cx = x + LOGIN_W / 2;

    draw_lock_background();
    ui_glass_strong(x, y, LOGIN_W, 250, 22);
    gfx_image(cx - logo_card.w / 2, y + 30, &logo_card);
    gfx_text_centered(&font_title, cx, y + 96, "Guest", TEXT, 0);
    gfx_text_centered(&font_small, cx, y + 128, "No disk found, so files and", TEXT_DIM, 0);
    gfx_text_centered(&font_small, cx, y + 146, "accounts can't be saved.", TEXT_DIM, 0);
    ui_button(f->bx, f->by, f->bw, f->bh, "Continue as guest", 1);
}

static void guest_screen(void)
{
    int x = (screen_width - LOGIN_W) / 2;
    int y = screen_height / 2 - 70;
    struct text_field none = { 0, 0, "", 0, 0, -100, -100, 0, 0, 0, 0 };
    struct form f = { &none, 1, 0, x + 40, y + 180, LOGIN_W - 80, 42, 0, DANGER, draw_guest };

    form_run(&f);
}


/* Locked: ask for the password again (nothing else changes). */
void login_lock(void)
{
    ui_input_reset();
    password_screen();
    ui_input_reset();
}

void login(void)
{
    static int first = 1;

    mouse_x = screen_width / 2;
    mouse_y = screen_height / 2 + 120;
    ui_input_reset();

    /* The login sound once, when MatrixOS starts (logging out has its own). */
    if (first)
        sound_effect("login");
    first = 0;

    if (!account_persistent())
        guest_screen();
    else if (!account_exists())
        setup_screen();
    else
        password_screen();

    ui_input_reset();
}
