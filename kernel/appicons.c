/*
 * MatrixOS app icons
 *
 * Every app icon is a rounded tile plus a picture. The tile follows
 * the Appearance mode, like the MatrixOS icon set:
 *   Blue   glowing blue glass       Dark   dark glass
 *   Light  soft white tile with a shadow
 */
#include "../include/matrixos.h"

static void draw_tile(int x, int y, int size)
{
    int r = size * 24 / 100;

    switch (settings_get(SET_MODE))
    {
    case MODE_LIGHT:
        gfx_round_rect(x, y + 3, size, size, r, 0x000000, 28);           /* shadow */
        gfx_round_gradient(x, y, size, size, r, 0xFFFFFF, 0xE4E8EF, 255);
        gfx_round_outline(x, y, size, size, r, 0xB9C1CF, 150);
        break;

    case MODE_DARK:
        gfx_round_gradient(x, y, size, size, r, 0x343841, 0x16181C, 255);
        gfx_round_outline(x, y, size, size, r, 0xFFFFFF, 46);
        gfx_round_outline(x + 1, y + 1, size - 2, size - 2, r - 1, 0xFFFFFF, 14);
        break;

    default:    /* Blue */
        gfx_round_gradient(x, y, size, size, r, 0x173A80, 0x0A1A40, 255);
        gfx_round_outline(x - 1, y - 1, size + 2, size + 2, r + 1, theme.glow, 60);
        gfx_round_outline(x, y, size, size, r, theme.glow, 200);
        break;
    }
}

static void draw_centered(const struct image *img, int x, int y, int size)
{
    gfx_image(x + (size - img->w) / 2, y + (size - img->h) / 2, img);
}

void draw_app_icon(int kind, int x, int y, int size)
{
    int light = settings_get(SET_MODE) == MODE_LIGHT;

    draw_tile(x, y, size);

    switch (kind)
    {
    case ICON_HUB:
        if (light)
            gfx_image_tint(x + (size - logo_tile.w) / 2, y + (size - logo_tile.h) / 2,
                           &logo_tile, 0x1E2533);
        else
            draw_centered(&logo_tile, x, y, size);
        break;

    case ICON_FILES:
        draw_centered(&art_folder, x, y, size);
        break;

    case ICON_CALCULATOR:
        draw_centered(&art_calculator, x, y, size);
        break;

    case ICON_CLOCK:  draw_centered(&art_clock, x, y, size); break;
    case ICON_PHOTOS: draw_centered(&art_photos, x, y, size); break;
    case ICON_MUSIC:  draw_centered(&art_music, x, y, size); break;
    case ICON_WEB:    draw_centered(&art_web, x, y, size); break;
    case ICON_NOTES:  draw_centered(&art_notes, x, y, size); break;

    case ICON_SETTINGS:
        gfx_mask(x + (size - glyph_gear_big.w) / 2, y + (size - glyph_gear_big.h) / 2,
                 &glyph_gear_big, light ? 0x2A3242 : 0xC9D2E3, 255);
        break;

    case ICON_TERMINAL:
    {
        int pad = size / 5;
        int sx = x + pad, sy = y + size * 27 / 100;
        int sw = size - 2 * pad, sh = size * 46 / 100;

        gfx_round_rect(sx, sy, sw, sh, 4, 0x05080F, 255);
        gfx_round_outline(sx, sy, sw, sh, 4, light ? 0x9AA3B5 : 0x5A8CFF, 200);
        gfx_text(&font_mono, sx + 5, sy + (sh - font_mono.height) / 2, ">_", 0x6EF0A0);
        break;
    }

    default:
        gfx_round_rect(x + size / 4, y + size / 4, size / 2, size / 2, 6, theme.accent, 255);
        break;
    }
}

int icon_for_app(int app_index)
{
    switch (app_icon(app_index))
    {
    case APP_ICON_CALCULATOR: return ICON_CALCULATOR;
    case APP_ICON_CLOCK:      return ICON_CLOCK;
    case APP_ICON_PHOTOS:     return ICON_PHOTOS;
    case APP_ICON_MUSIC:      return ICON_MUSIC;
    case APP_ICON_WEB:        return ICON_WEB;
    case APP_ICON_NOTES:      return ICON_NOTES;
    default:                  return ICON_GENERIC;
    }
}

const struct image *app_small_art(int id)
{
    switch (id)
    {
    case APP_ICON_CLOCK:  return &art_clock_small;
    case APP_ICON_PHOTOS: return &art_photos_small;
    case APP_ICON_MUSIC:  return &art_music_small;
    case APP_ICON_WEB:    return &art_web_small;
    case APP_ICON_NOTES:  return &art_notes_small;
    default:              return &art_calculator_small;
    }
}
