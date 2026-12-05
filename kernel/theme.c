/*
 * MatrixOS theme
 *
 * Turns the Appearance settings (mode + accent colour) into the colours
 * the whole interface draws with. See struct theme in matrixos.h.
 */
#include "../include/matrixos.h"

struct theme theme;
int theme_version = 0;

static const struct { const char *name; color_t accent, glow; } accents[ACCENT_COUNT + 1] = {
    { "Auto",   0,        0        },     /* follows the wallpaper */
    { "Blue",   0x2F7BFF, 0x5AA2FF },
    { "Purple", 0x7C4DFF, 0xA88BFF },
    { "Pink",   0xD6339A, 0xFF6CC8 },
    { "Red",    0xD8283C, 0xFF5A6A },
    { "Orange", 0xE8700F, 0xFFA552 },
    { "Green",  0x16A35A, 0x4ADE80 },
    { "Silver", 0x6E7F9E, 0xC9D3E6 },
};

const char *accent_name(int index)
{
    return (index >= 0 && index <= ACCENT_COUNT) ? accents[index].name : "";
}

color_t accent_color(int index)
{
    if (index <= 0 || index > ACCENT_COUNT)
    {
        color_t a, g;
        wallpaper_accent(&a, &g);
        return a;
    }

    return accents[index].accent;
}

color_t avatar_color(void)
{
    int a = settings_get(SET_AVATAR);

    return a == 0 ? theme.accent : accents[a].accent;
}

void theme_apply(void)
{
    int mode = settings_get(SET_MODE);

    theme_version++;
    int accent = settings_get(SET_ACCENT);

    if (mode == MODE_LIGHT)
    {
        theme.light = 1;
        theme.text = 0x141824;
        theme.text_dim = 0x4E5668;
        theme.text_faint = 0x8A92A4;
        theme.panel = 0xF4F6FA;     theme.panel_alpha = 205;
        theme.window = 0xF7F8FB;
        theme.edge = 0x8A94AA;      theme.edge_alpha = 90;
        theme.field = 0xFFFFFF;
        theme.hover = 0x000000;
        theme.title_top = 0xFFFFFF; theme.title_bottom = 0xEEF1F6;
        theme.divider = 0xD5DAE4;
        theme.dock = 0xEEF1F7;      theme.dock_alpha = 215;
        theme.shadow = 0x000000;    theme.shadow_alpha = 45;
    }
    else if (mode == MODE_DARK)
    {
        theme.light = 0;
        theme.text = 0xF2F4F8;
        theme.text_dim = 0xA6ABB5;
        theme.text_faint = 0x70757F;
        theme.panel = 0x16181D;     theme.panel_alpha = 185;
        theme.window = 0x17191E;
        theme.edge = 0xFFFFFF;      theme.edge_alpha = 38;
        theme.field = 0x0B0C0F;
        theme.hover = 0xFFFFFF;
        theme.title_top = 0x2A2D34; theme.title_bottom = 0x17191E;
        theme.divider = 0x2C2F36;
        theme.dock = 0x111317;      theme.dock_alpha = 210;
        theme.shadow = 0x000000;    theme.shadow_alpha = 80;
    }
    else    /* Blue */
    {
        theme.light = 0;
        theme.text = 0xFFFFFF;
        theme.text_dim = 0xA9B4CC;
        theme.text_faint = 0x6F7C98;
        theme.panel = 0x0B1428;     theme.panel_alpha = 165;
        theme.window = 0x0A1224;
        theme.edge = 0x8FB4FF;      theme.edge_alpha = 58;
        theme.field = 0x060B18;
        theme.hover = 0xFFFFFF;
        theme.title_top = 0x1A2A50; theme.title_bottom = 0x0A1224;
        theme.divider = 0x24345A;
        theme.dock = 0x081430;      theme.dock_alpha = 200;
        theme.shadow = 0x000000;    theme.shadow_alpha = 70;
    }

    if (accent > 0 && accent <= ACCENT_COUNT)
    {
        theme.accent = accents[accent].accent;
        theme.glow = accents[accent].glow;
    }
    else
    {
        wallpaper_accent(&theme.accent, &theme.glow);
    }
}

void format_clock(char *out, int hour, int minute, int second)
{
    int h = hour;
    int n = 0;

    if (!settings_get(SET_CLOCK_24H))
    {
        h = hour % 12;
        if (h == 0)
            h = 12;
    }

    if (h >= 10 || settings_get(SET_CLOCK_24H))
        out[n++] = (char)('0' + h / 10);
    out[n++] = (char)('0' + h % 10);
    out[n++] = ':';
    out[n++] = (char)('0' + minute / 10);
    out[n++] = (char)('0' + minute % 10);

    if (settings_get(SET_SECONDS))
    {
        out[n++] = ':';
        out[n++] = (char)('0' + second / 10);
        out[n++] = (char)('0' + second % 10);
    }

    if (!settings_get(SET_CLOCK_24H))
    {
        out[n++] = ' ';
        out[n++] = hour < 12 ? 'A' : 'P';
        out[n++] = 'M';
    }

    out[n] = 0;
}
