/*
 * MatrixOS app icons
 *
 * The icons are pictures from /System/Icons.pack (made by
 * tools/make_icon_pack.py from assets/icons): 128x128 with transparency,
 * shrunk smoothly to the size asked for and kept. The Calendar icon is
 * blank in the pack; the month and day are written on it here.
 *
 * Without the pack, each icon is drawn as a rounded tile plus a small
 * picture that follows the Appearance mode.
 */
#include "../include/matrixos.h"

/* ---------- the icon pack ---------- */

#define PACK_MAX   24
#define CACHE_MAX  48

static unsigned int *pack_data;         /* the whole pack */
static unsigned int pack_bytes;
static int pack_count, pack_size, pack_tried;

struct pack_entry { char name[16]; unsigned int offset, w, h; };

static struct { int kind, size; unsigned int *px; } cache[CACHE_MAX];
static int cache_used;

static int load_pack(void)
{
    if (pack_tried)
        return pack_data != 0;

    pack_tried = 1;

    int f = matrixfs_resolve(0, "/System/Icons.pack");
    int bytes = f >= 0 ? matrixfs_size(f) : 0;

    if (bytes < 16 || bytes > 8 * 1024 * 1024)
        return 0;

    unsigned int *data = kmalloc((unsigned int)bytes);

    if (!data)
        return 0;

    unsigned char *head = (unsigned char *)data;

    if (matrixfs_read_at(f, 0, data, (unsigned int)bytes) != bytes)
    {
        kfree(data);
        return 0;
    }

    int count = (int)data[2], size = (int)data[3];

    if (head[0] != 'M' || head[1] != 'X' || head[2] != 'I' || head[3] != 'C' ||
        data[1] != 2 || count <= 0 || count > PACK_MAX || size < 16 || size > 256 ||
        16 + count * (int)sizeof(struct pack_entry) > bytes)
    {
        kfree(data);
        return 0;
    }

    /* Every picture must be inside the file. */
    struct pack_entry *e = (struct pack_entry *)(head + 16);
    for (int i = 0; i < count; i++)
        if (e[i].w > 1024 || e[i].h > 1024 || (e[i].offset & 3) ||
            e[i].offset + e[i].w * e[i].h * 4 > (unsigned int)bytes)
        {
            kfree(data);
            return 0;
        }

    pack_data = data;
    pack_bytes = (unsigned int)bytes;
    pack_count = count;
    pack_size = size;
    return 1;
}

static struct pack_entry *pack_entry(int i)
{
    return (struct pack_entry *)((unsigned char *)pack_data + 16) + i;
}

/* A picture from the pack by name, at its own size (0 if there isn't one). */
int pack_picture(const char *name, struct image *out)
{
    if (!load_pack())
        return 0;

    for (int i = 0; i < pack_count; i++)
    {
        struct pack_entry *e = pack_entry(i);

        int k = 0;
        while (k < 15 && e->name[k] && e->name[k] == name[k])
            k++;
        if (k < 16 && e->name[k] == name[k])
        {
            out->w = (int)e->w;
            out->h = (int)e->h;
            out->px = pack_data + e->offset / 4;
            return 1;
        }
    }
    return 0;
}

/* Shrink icon `kind` to size x size (area average, premultiplied alpha). */
static unsigned int *scaled_icon(int kind, int size)
{
    for (int i = 0; i < cache_used; i++)
        if (cache[i].kind == kind && cache[i].size == size)
            return cache[i].px;

    if (!load_pack() || kind < 0 || kind >= pack_count || size <= 0 || size > pack_size ||
        (int)pack_entry(kind)->w != pack_size || (int)pack_entry(kind)->h != pack_size)
        return 0;

    unsigned int *out = kmalloc(size * size * 4);

    if (!out)
        return 0;

    const unsigned int *src = pack_data + pack_entry(kind)->offset / 4;
    int n = pack_size;

    for (int y = 0; y < size; y++)
    {
        int y0 = y * n / size, y1 = (y + 1) * n / size;

        if (y1 <= y0) y1 = y0 + 1;

        for (int x = 0; x < size; x++)
        {
            int x0 = x * n / size, x1 = (x + 1) * n / size;
            unsigned int a = 0, r = 0, g = 0, b = 0, count = 0;

            if (x1 <= x0) x1 = x0 + 1;

            for (int sy = y0; sy < y1; sy++)
            {
                const unsigned int *row = src + sy * n;

                for (int sx = x0; sx < x1; sx++)
                {
                    unsigned int p = row[sx], pa = p >> 24;

                    a += pa;
                    r += ((p >> 16) & 255) * pa;
                    g += ((p >> 8) & 255) * pa;
                    b += (p & 255) * pa;
                    count++;
                }
            }

            unsigned int pixel = 0;

            if (a)
                pixel = ((a / count) << 24) | ((r / a) << 16) | ((g / a) << 8) | (b / a);

            out[y * size + x] = pixel;
        }
    }

    if (cache_used == CACHE_MAX)
    {
        kfree(cache[0].px);
        for (int i = 1; i < CACHE_MAX; i++)
            cache[i - 1] = cache[i];
        cache_used--;
    }

    cache[cache_used].kind = kind;
    cache[cache_used].size = size;
    cache[cache_used].px = out;
    cache_used++;
    return out;
}

/* The month and day on the Calendar icon. */
static void calendar_text(int x, int y, int size)
{
    static const char *months[] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                     "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
    int year, month, day;
    char num[3];

    rtc_read_date(&year, &month, &day);
    if (month < 1 || month > 12) month = 1;

    num[0] = day >= 10 ? (char)('0' + day / 10) : (char)('0' + day % 10);
    num[1] = day >= 10 ? (char)('0' + day % 10) : 0;
    num[2] = 0;

    const struct font *top = size >= 80 ? &font_ui_bold : &font_small;
    const struct font *big = size >= 100 ? &font_display : size >= 44 ? &font_title : &font_ui_bold;
    const char *m = months[month - 1];
    int head = size * 31 / 100;         /* the red band */

    gfx_text(top, x + (size - gfx_text_width(top, m)) / 2,
             y + (head - top->height) / 2 + 1, m, 0xFFFFFF);
    gfx_text(big, x + (size - gfx_text_width(big, num)) / 2 + 1,
             y + head + (size - head - big->height) / 2, num, 0x111318);
    if (size >= 44)
        gfx_text(big, x + (size - gfx_text_width(big, num)) / 2,
                 y + head + (size - head - big->height) / 2, num, 0x111318);
}

/* Draw from the pack -> 1, or 0 when there's no picture for it. */
static int draw_pack_icon(int kind, int x, int y, int size)
{
    unsigned int *px = scaled_icon(kind, size);

    if (!px)
        return 0;

    struct image img = { size, size, px };

    gfx_image(x, y, &img);
    if (kind == ICON_CALENDAR)
        calendar_text(x, y, size);
    return 1;
}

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
    if (draw_pack_icon(kind, x, y, size))
        return;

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

    case ICON_VIDEOS:
    {
        /* A film frame with a play button. */
        int u = size / 10;
        gfx_round_rect(x + 2 * u, y + 3 * u, size - 4 * u, size - 6 * u, u, 0x7B4DFF, 255);
        gfx_round_rect(x + 2 * u, y + 3 * u, size - 4 * u, (size - 6 * u) / 2, u, 0x9B74FF, 120);
        for (int k = 0; k < 4; k++)
        {
            gfx_blend(x + 3 * u + k * 2 * u, y + 3 * u + u / 3, u, u / 2 + 1, 0x2A1470, 200);
            gfx_blend(x + 3 * u + k * 2 * u, y + size - 3 * u - u, u, u / 2 + 1, 0x2A1470, 200);
        }
        int cx = x + size / 2, cy = y + size / 2;
        for (int c = 0; c < 2 * u; c++)
        {
            int half = 2 * u * (2 * u - c) / (4 * u);
            gfx_fill(cx - u + c, cy - half, 1, half * 2 + 1, 0xFFFFFF);
        }
        break;
    }

    case ICON_SNAKE:
    {
        /* A green snake curling around a red apple. */
        int u = size / 10;
        int cx = x + size / 2, cy = y + size / 2;
        gfx_line(x + 2 * u, cy + 2 * u, cx - u, cy + 2 * u, u * 2 - 1, 0x2FBF63, 255);
        gfx_line(cx - u, cy + 2 * u, cx - u, cy - 2 * u, u * 2 - 1, 0x36D06E, 255);
        gfx_line(cx - u, cy - 2 * u, x + size - 3 * u, cy - 2 * u, u * 2 - 1, 0x3FE07A, 255);
        gfx_circle(x + size - 3 * u, cy - 2 * u, u + 1, 0x4CF08A, 255);
        gfx_circle(x + size - 3 * u + u / 2, cy - 2 * u - u / 3, u / 3 + 1, 0xFFFFFF, 255);
        gfx_circle(x + size - 3 * u, cy + 2 * u, u + u / 2, 0xE8364A, 255);
        gfx_circle(x + size - 3 * u + u / 2, cy + 2 * u - u - 1, u / 2, 0x36C86A, 255);
        break;
    }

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

/* The little picture in a window's title bar. */
static int kind_of(int id)
{
    switch (id)
    {
    case APP_ICON_CALCULATOR: return ICON_CALCULATOR;
    case APP_ICON_CLOCK:      return ICON_CLOCK;
    case APP_ICON_PHOTOS:     return ICON_PHOTOS;
    case APP_ICON_MUSIC:      return ICON_MUSIC;
    case APP_ICON_WEB:        return ICON_WEB;
    case APP_ICON_NOTES:      return ICON_NOTES;
    case APP_ICON_SNAKE:      return ICON_SNAKE;
    case APP_ICON_VIDEOS:     return ICON_VIDEOS;
    default:                  return ICON_GENERIC;
    }
}

int icon_for_app(int app_index)
{
    return kind_of(app_icon(app_index));
}

void draw_app_small(int id, int x, int y)
{
    if (draw_pack_icon(kind_of(id), x, y, 22))
        return;

    if (id == APP_ICON_VIDEOS)
    {
        gfx_round_rect(x + 2, y + 4, 18, 14, 3, 0x7B4DFF, 255);
        for (int c = 0; c < 6; c++)
            gfx_fill(x + 9 + c, y + 11 - (6 - c) / 2, 1, (6 - c) + 1, 0xFFFFFF);
        return;
    }

    if (id == APP_ICON_SNAKE)
    {
        gfx_line(x + 3, y + 15, x + 10, y + 15, 4, 0x2FBF63, 255);
        gfx_line(x + 10, y + 15, x + 10, y + 7, 4, 0x36D06E, 255);
        gfx_line(x + 10, y + 7, x + 17, y + 7, 4, 0x3FE07A, 255);
        gfx_circle(x + 17, y + 7, 3, 0x4CF08A, 255);
        gfx_circle(x + 17, y + 16, 4, 0xE8364A, 255);
        return;
    }

    gfx_image(x, y, app_small_art(id));
}
