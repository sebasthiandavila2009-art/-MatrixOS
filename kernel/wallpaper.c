/*
 * MatrixOS wallpapers
 *
 * Wallpaper packs are made by tools/make_wallpapers.py. The sharp one
 * (1280x720) is the file /System/Wallpapers.pack; a small copy
 * (576x324) is written to the disk image at sector WALLPAPER_SECTOR and
 * used when the file is missing. Pictures are scaled smoothly
 * (bilinear) to the screen size when they're loaded.
 *
 * Without a disk, MatrixOS draws a plain night-blue gradient instead.
 */
#include "../include/matrixos.h"

#define WALLPAPER_SECTOR 2048
#define MAX_WALLPAPERS   16

struct pack_header
{
    char magic[4];                  /* "MXWP" */
    unsigned int version;
    unsigned int count;
    unsigned int full_w, full_h;
    unsigned int thumb_w, thumb_h;
    struct
    {
        char name[16];
        unsigned int full_sector;
        unsigned int thumb_sector;
    } __attribute__((packed)) entries[MAX_WALLPAPERS];
} __attribute__((packed));

static unsigned char header_sector[1024];       /* header may span 2 sectors */
static struct pack_header *pack = (struct pack_header *)header_sector;
static int pack_ok = 0;
static int current = -1;
static int pack_file = -1;          /* MatrixFS file of the sharp pack, or -1 */
static unsigned int *screen_pixels = 0;
static unsigned int *thumbs[MAX_WALLPAPERS];

/* The accent colour that goes with each wallpaper, matched by name. */
void wallpaper_accent(color_t *accent, color_t *glow)
{
    static const struct { const char *name; color_t accent, glow; } themes[] = {
        { "Iridescent Blue", 0x2F7BFF, 0x6FB0FF },
        { "Blue Purple",     0x4C5BFF, 0x8E7BFF },
        { "Emerald Green",   0x1FA855, 0x4BE07E },
        { "Crimson Red",     0xD8283C, 0xFF5A4A },
        { "Twilight",        0x6A56D8, 0xB08CFF },
        { "Silver Dunes",    0x6E7F9E, 0xC9D3E6 },
        { "Sunset Coast",    0xE0603A, 0xFF9A6A },
        { "Ice White",       0x3E8EF0, 0x9CCBFF },
    };
    const char *name = current >= 0 ? wallpaper_name(current) : "";

    for (unsigned i = 0; i < sizeof(themes) / sizeof(themes[0]); i++)
    {
        const char *a = themes[i].name, *b = name;

        while (*a && *a == *b) { a++; b++; }

        if (*a == 0 && *b == 0)
        {
            *accent = themes[i].accent;
            *glow = themes[i].glow;
            return;
        }
    }

    *accent = 0x2F7BFF;
    *glow = 0x5AA2FF;
}

int wallpaper_count(void)
{
    return pack_ok ? (int)pack->count : 0;
}

const char *wallpaper_name(int index)
{
    if (!pack_ok || index < 0 || index >= (int)pack->count)
        return "";

    pack->entries[index].name[15] = 0;
    return pack->entries[index].name;
}

int wallpaper_current(void)
{
    return current;
}

const unsigned int *wallpaper_pixels(void)
{
    return screen_pixels;
}

static unsigned int sectors_for(unsigned int bytes)
{
    return (bytes + 511) / 512;
}

/* Read `count` sectors of the pack, starting `sector` sectors in. */
static int pack_read(unsigned int sector, unsigned int count, void *buf)
{
    if (pack_file >= 0)
        return matrixfs_read_at(pack_file, sector * 512, buf, count * 512) > 0;

    return ata_read(WALLPAPER_SECTOR + sector, count, buf);
}

static int header_ok(void)
{
    return pack->magic[0] == 'M' && pack->magic[1] == 'X' &&
           pack->magic[2] == 'W' && pack->magic[3] == 'P' &&
           pack->version == 1 && pack->count > 0 && pack->count <= MAX_WALLPAPERS &&
           pack->full_w <= 2048 && pack->full_h <= 2048 &&
           pack->thumb_w == WALLPAPER_THUMB_W && pack->thumb_h == WALLPAPER_THUMB_H;
}

/* Night-blue gradient used when there's no wallpaper pack. */
static void draw_fallback(void)
{
    for (int y = 0; y < screen_height; y++)
    {
        for (int x = 0; x < screen_width; x++)
        {
            int glow = 255 - (x + y) * 255 / (screen_width + screen_height);
            int r = 2 + glow / 40;
            int g = 6 + glow / 14;
            int b = 18 + glow / 4;
            screen_pixels[y * screen_width + x] = RGB(r, g, b);
        }
    }
}

/* Scale an RGB picture to the screen with bilinear filtering. */
static void scale_to_screen(const unsigned char *src, int sw, int sh)
{
    int dw = screen_width;
    int dh = screen_height;
    int *col_x = kmalloc(dw * sizeof(int));
    int *col_f = kmalloc(dw * sizeof(int));

    if (!col_x || !col_f)
    {
        kfree(col_x);
        kfree(col_f);
        draw_fallback();
        return;
    }

    /* Source position of each column, in 1/256ths of a pixel. */
    for (int x = 0; x < dw; x++)
    {
        int fx = ((2 * x + 1) * sw * 128) / dw - 128;

        if (fx < 0) fx = 0;
        if (fx > (sw - 1) * 256) fx = (sw - 1) * 256;
        col_x[x] = fx >> 8;
        col_f[x] = fx & 255;
    }

    for (int y = 0; y < dh; y++)
    {
        int fy = ((2 * y + 1) * sh * 128) / dh - 128;

        if (fy < 0) fy = 0;
        if (fy > (sh - 1) * 256) fy = (sh - 1) * 256;

        int y0 = fy >> 8;
        int y1 = y0 + 1 < sh ? y0 + 1 : y0;
        int wy = fy & 255;
        const unsigned char *row0 = src + y0 * sw * 3;
        const unsigned char *row1 = src + y1 * sw * 3;
        unsigned int *out = &screen_pixels[y * dw];

        for (int x = 0; x < dw; x++)
        {
            int x0 = col_x[x];
            int x1 = x0 + 1 < sw ? x0 + 1 : x0;
            int wx = col_f[x];
            unsigned int pixel = 0;

            for (int c = 0; c < 3; c++)
            {
                int top = row0[x0 * 3 + c] * (256 - wx) + row0[x1 * 3 + c] * wx;
                int bottom = row1[x0 * 3 + c] * (256 - wx) + row1[x1 * 3 + c] * wx;
                int v = (top * (256 - wy) + bottom * wy) >> 16;

                pixel = (pixel << 8) | (unsigned int)v;
            }

            out[x] = pixel;
        }
    }

    kfree(col_x);
    kfree(col_f);
}

static int load(int index)
{
    unsigned int bytes = pack->full_w * pack->full_h * 3;
    unsigned char *raw = kmalloc(sectors_for(bytes) * 512);

    if (!raw)
        return 0;

    if (!pack_read(pack->entries[index].full_sector, sectors_for(bytes), raw))
    {
        kfree(raw);
        return 0;
    }

    scale_to_screen(raw, (int)pack->full_w, (int)pack->full_h);
    kfree(raw);
    current = index;
    return 1;
}

void wallpaper_init(void)
{
    screen_pixels = kmalloc(screen_width * screen_height * 4);

    if (!screen_pixels)
        kernel_panic("NOT ENOUGH MEMORY FOR THE WALLPAPER", 0);

    pack_ok = 0;
    pack_file = matrixfs_resolve(0, "/System/Wallpapers.pack");

    if (pack_file >= 0 && !(matrixfs_read_at(pack_file, 0, header_sector, 1024) == 1024 && header_ok()))
        pack_file = -1;

    if (pack_file >= 0)
        pack_ok = 1;
    else if (ata_present() && ata_read(WALLPAPER_SECTOR, 2, header_sector) && header_ok())
        pack_ok = 1;

    int wanted = settings_get(SET_WALLPAPER);

    if (pack_ok)
    {
        if (wanted < 0 || wanted >= (int)pack->count)
            wanted = 0;

        if (load(wanted))
            return;

        pack_ok = 0;
    }

    draw_fallback();
}

int wallpaper_set(int index)
{
    if (!pack_ok || index < 0 || index >= (int)pack->count)
        return 0;

    if (!load(index))
        return 0;

    settings_set(SET_WALLPAPER, index);     /* also re-applies the theme */
    return 1;
}

/* Small preview for the Settings app (loaded the first time it's asked for). */
const unsigned int *wallpaper_thumbnail(int index)
{
    if (!pack_ok || index < 0 || index >= (int)pack->count)
        return 0;

    if (thumbs[index])
        return thumbs[index];

    unsigned int bytes = WALLPAPER_THUMB_W * WALLPAPER_THUMB_H * 3;
    unsigned char *raw = kmalloc(sectors_for(bytes) * 512);
    unsigned int *px = kmalloc(WALLPAPER_THUMB_W * WALLPAPER_THUMB_H * 4);

    if (!raw || !px ||
        !pack_read(pack->entries[index].thumb_sector, sectors_for(bytes), raw))
    {
        kfree(raw);
        kfree(px);
        return 0;
    }

    for (int i = 0; i < WALLPAPER_THUMB_W * WALLPAPER_THUMB_H; i++)
        px[i] = RGB(raw[i * 3], raw[i * 3 + 1], raw[i * 3 + 2]);

    kfree(raw);
    thumbs[index] = px;
    return px;
}

/* The screen changed size: rescale the wallpaper to fit. */
void wallpaper_resize(void)
{
    kfree(screen_pixels);
    screen_pixels = kmalloc(screen_width * screen_height * 4);

    if (!screen_pixels)
        kernel_panic("NOT ENOUGH MEMORY FOR THE WALLPAPER", 1);

    if (!pack_ok || current < 0 || !load(current))
        draw_fallback();
}

int wallpaper_size(int index, int *w, int *h)
{
    if (!pack_ok || index < 0 || index >= (int)pack->count)
        return 0;

    *w = (int)pack->full_w;
    *h = (int)pack->full_h;
    return 1;
}

/* Full-size pictures for the Photos app; the last one stays loaded. */
static unsigned int *full_cache = 0;
static int full_cache_index = -1;

static const unsigned int *full_picture(int index)
{
    if (index == full_cache_index && full_cache)
        return full_cache;

    unsigned int n = pack->full_w * pack->full_h;
    unsigned char *raw = kmalloc(sectors_for(n * 3) * 512);

    if (!full_cache)
        full_cache = kmalloc(n * 4);

    if (!raw || !full_cache ||
        !pack_read(pack->entries[index].full_sector, sectors_for(n * 3), raw))
    {
        kfree(raw);
        full_cache_index = -1;
        return 0;
    }

    for (unsigned int i = 0; i < n; i++)
        full_cache[i] = RGB(raw[i * 3], raw[i * 3 + 1], raw[i * 3 + 2]);

    kfree(raw);
    full_cache_index = index;
    return full_cache;
}

/* Draw wallpaper `index` scaled into a box (quick = from the thumbnail). */
int wallpaper_draw(int index, int x, int y, int w, int h, int quick)
{
    if (!pack_ok || index < 0 || index >= (int)pack->count)
        return 0;

    if (quick && w <= WALLPAPER_THUMB_W * 2)
    {
        const unsigned int *t = wallpaper_thumbnail(index);

        if (!t)
            return 0;

        gfx_scale(x, y, w, h, t, WALLPAPER_THUMB_W, WALLPAPER_THUMB_H);
        return 1;
    }

    const unsigned int *px = full_picture(index);

    if (!px)
        return 0;

    gfx_scale(x, y, w, h, px, (int)pack->full_w, (int)pack->full_h);
    return 1;
}
