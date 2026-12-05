/*
 * MatrixOS Settings app and Matrix Hub (about this MatrixBook)
 */
#include "../include/ui.h"

#define THUMB_W WALLPAPER_THUMB_W
#define THUMB_H WALLPAPER_THUMB_H
#define THUMB_GAP 22
#define THUMBS_PER_ROW 3

static int applying = -1;


/* ========================================
   Settings
   ======================================== */

static void thumb_pos(struct window *w, int i, int *x, int *y)
{
    int row_w = THUMBS_PER_ROW * THUMB_W + (THUMBS_PER_ROW - 1) * THUMB_GAP;
    int left = w->x + (w->w - row_w) / 2;

    *x = left + (i % THUMBS_PER_ROW) * (THUMB_W + THUMB_GAP);
    *y = w->y + TITLE_BAR + 52 + (i / THUMBS_PER_ROW) * (THUMB_H + 36);
}

static int logout_button(struct window *w, int *x, int *y)
{
    *x = w->x + w->w - 24 - 110;
    *y = w->y + w->h - 24 - 38;
    return 1;
}

void settings_draw(struct window *w)
{
    int count = wallpaper_count();
    int left = w->x + 24;

    gfx_text(&font_title, left, w->y + TITLE_BAR + 16, "Wallpaper", WHITE);

    if (count == 0)
    {
        gfx_text(&font_ui, left, w->y + TITLE_BAR + 56,
                 "No wallpapers on this disk.", TEXT_DIM);
    }

    for (int i = 0; i < count; i++)
    {
        int x, y;
        const unsigned int *thumb = wallpaper_thumbnail(i);
        int current = i == wallpaper_current();

        thumb_pos(w, i, &x, &y);

        if (thumb)
            gfx_pixels(x, y, THUMB_W, THUMB_H, thumb);
        else
            gfx_fill(x, y, THUMB_W, THUMB_H, 0x10203F);

        /* Round the corners by painting the window colour over them. */
        gfx_round_outline(x - 1, y - 1, THUMB_W + 2, THUMB_H + 2, 10, 0x0A1224, 255);
        gfx_round_outline(x, y, THUMB_W, THUMB_H, 9, 0x0A1224, 255);

        if (current)
        {
            ui_glow_outline(x - 3, y - 3, THUMB_W + 6, THUMB_H + 6, 12, ACCENT_GLOW);
            gfx_circle(x + THUMB_W - 16, y + 16, 11, ACCENT, 255);
            gfx_mask(x + THUMB_W - 23, y + 9, &glyph_check, WHITE, 255);
        }
        else if (mouse_in(x, y, THUMB_W, THUMB_H))
        {
            gfx_round_outline(x - 2, y - 2, THUMB_W + 4, THUMB_H + 4, 11, 0xFFFFFF, 140);
        }

        if (i == applying)
        {
            gfx_blend(x, y, THUMB_W, THUMB_H, 0x000000, 140);
            gfx_text_centered(&font_small, x + THUMB_W / 2, y + THUMB_H / 2 - 7,
                              "Applying...", WHITE, 0);
        }

        gfx_text_centered(current ? &font_ui_bold : &font_ui, x + THUMB_W / 2,
                          y + THUMB_H + 9, wallpaper_name(i), current ? WHITE : TEXT_DIM, 0);
    }

    /* Account. */
    int ay = w->y + w->h - 24 - 38;
    char initial[2];
    str_initial(initial, account_username());

    gfx_fill(w->x + 24, ay - 18, w->w - 48, 1, 0x24345A);
    gfx_circle(left + 19, ay + 19, 19, ACCENT, 255);
    gfx_text_centered(&font_ui_bold, left + 19, ay + 19 - font_ui_bold.height / 2, initial, WHITE, 0);
    gfx_text(&font_ui_bold, left + 50, ay + 2, account_username(), WHITE);
    gfx_text(&font_small, left + 50, ay + 22,
             account_exists() ? "Signed in on this MatrixBook" : "Guest (nothing is saved)", TEXT_DIM);

    int bx, by;
    logout_button(w, &bx, &by);
    ui_button(bx, by, 110, 38, "Log out", 0);
}

void settings_event(struct window *w, struct event *e)
{
    if (e->type == EVENT_MOVE)
        return;

    desktop_request_redraw();

    if (e->type != EVENT_PRESS)
        return;

    int bx, by;
    logout_button(w, &bx, &by);

    if (mouse_in(bx, by, 110, 38))
    {
        desktop_logout();
        return;
    }

    for (int i = 0; i < wallpaper_count(); i++)
    {
        int x, y;
        thumb_pos(w, i, &x, &y);

        if (mouse_in(x, y, THUMB_W, THUMB_H) && i != wallpaper_current())
        {
            /* Show "Applying..." while it loads and scales. */
            applying = i;
            desktop_request_redraw();
            settings_draw(w);
            graphics_present();

            wallpaper_set(i);
            applying = -1;
            return;
        }
    }
}


/* ========================================
   Matrix Hub
   ======================================== */

static void info_row(int x, int y, int w, const char *label, const char *value)
{
    gfx_text(&font_ui, x, y, label, TEXT_DIM);
    gfx_text(&font_ui, x + w - gfx_text_width(&font_ui, value), y, value, WHITE);
}

void hub_draw(struct window *w)
{
    int cx = w->x + w->w / 2;
    int y = w->y + TITLE_BAR + 24;
    char value[40], num[12];
    int left = w->x + 40, width = w->w - 80;

    gfx_image(cx - logo_card.w / 2, y, &logo_card);
    gfx_text_centered(&font_brand, cx, y + logo_card.h + 18, "MATRIX OS", WHITE, 5);
    gfx_text_centered(&font_small, cx, y + logo_card.h + 44, "Version 4.0", TEXT_DIM, 0);

    int ry = y + logo_card.h + 80;

    str_number(value, (unsigned int)screen_width);
    str_append(value, " x ", sizeof(value));
    str_number(num, (unsigned int)screen_height);
    str_append(value, num, sizeof(value));
    info_row(left, ry, width, "Display", value);

    str_number(value, memory_total_kb() / 1024);
    str_append(value, " MB", sizeof(value));
    info_row(left, ry + 28, width, "Memory", value);

    if (ata_present())
    {
        str_number(value, ata_sector_count() / 2048);
        str_append(value, " MB", sizeof(value));
    }
    else
        str_copy(value, "None", sizeof(value));
    info_row(left, ry + 56, width, "Disk", value);

    info_row(left, ry + 84, width, "Account", account_username());
}

void hub_event(struct window *w, struct event *e)
{
    (void)w;
    (void)e;
}
