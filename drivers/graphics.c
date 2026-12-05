// MatrixOS Graphics Driver
// Version 1.0 - VESA linear framebuffer, 32-bit colour
//
// Stage 2 picks a VESA mode (1280x720 if the card has it) and leaves
// the details at VIDEO_INFO. Everything is drawn into a back buffer in
// memory (0xRRGGBB per pixel) and graphics_present() copies finished
// frames to the screen, so you never see half-drawn frames.
//
// The mouse cursor is drawn straight onto the screen, never into the
// back buffer, so moving it only means restoring a few pixels.
//
// All drawing respects a clip rectangle (gfx_set_clip), which windows
// use to keep their contents inside their borders.

#include "../include/matrixos.h"

#define VIDEO_INFO 0x8400

struct video_info
{
    unsigned int magic;             /* 'MXVB' */
    unsigned int framebuffer;
    unsigned short width;
    unsigned short height;
    unsigned short pitch;
    unsigned char bpp;
    unsigned char boot_drive;
} __attribute__((packed));

int screen_width = 0;
int screen_height = 0;

static unsigned char *framebuffer = 0;
static int pitch = 0;
static int bytes_per_pixel = 4;
static unsigned int *backbuffer = 0;

/* Where drawing goes: normally the back buffer, or an app's surface. */
static unsigned int *target = 0;
static int target_w = 0;
static int target_h = 0;

static int clip_x0, clip_y0, clip_x1, clip_y1;

#define CURSOR_W 12
#define CURSOR_H 19
static int cursor_x = 0;
static int cursor_y = 0;
static int cursor_visible = 0;


/* ---------- fast copies ---------- */

static inline void copy32(void *dst, const void *src, unsigned int count)
{
    __asm__ volatile ("rep movsl"
                      : "+D"(dst), "+S"(src), "+c"(count) : : "memory");
}

static inline void fill32(void *dst, unsigned int value, unsigned int count)
{
    __asm__ volatile ("rep stosl"
                      : "+D"(dst), "+c"(count) : "a"(value) : "memory");
}


/* ---------- setup ---------- */

int graphics_init(void)
{
    struct video_info *info = (struct video_info *)VIDEO_INFO;

    /* The bytes 'M','X','V','B' read as a little-endian number. */
    if (info->magic != 0x4256584D)
        return 0;

    framebuffer = (unsigned char *)info->framebuffer;
    screen_width = info->width;
    screen_height = info->height;
    pitch = info->pitch;
    bytes_per_pixel = info->bpp / 8;

    backbuffer = kmalloc(screen_width * screen_height * 4);

    if (!backbuffer)
        return 0;

    gfx_target_screen();
    gfx_fill(0, 0, screen_width, screen_height, BLACK);
    graphics_present();
    return 1;
}

unsigned int *gfx_backbuffer(void)
{
    return backbuffer;
}

void gfx_target(unsigned int *buffer, int w, int h)
{
    target = buffer;
    target_w = w;
    target_h = h;
    gfx_reset_clip();
}

void gfx_target_screen(void)
{
    gfx_target(backbuffer, screen_width, screen_height);
}


/* ---------- clipping ---------- */

void gfx_set_clip(int x, int y, int w, int h)
{
    clip_x0 = x < 0 ? 0 : x;
    clip_y0 = y < 0 ? 0 : y;
    clip_x1 = x + w > target_w ? target_w : x + w;
    clip_y1 = y + h > target_h ? target_h : y + h;
}

void gfx_reset_clip(void)
{
    clip_x0 = 0;
    clip_y0 = 0;
    clip_x1 = target_w;
    clip_y1 = target_h;
}

/* Clip a rectangle; returns 0 if nothing is left. */
static int clip(int *x, int *y, int *w, int *h)
{
    int x0 = *x < clip_x0 ? clip_x0 : *x;
    int y0 = *y < clip_y0 ? clip_y0 : *y;
    int x1 = *x + *w > clip_x1 ? clip_x1 : *x + *w;
    int y1 = *y + *h > clip_y1 ? clip_y1 : *y + *h;

    if (x1 <= x0 || y1 <= y0)
        return 0;

    *x = x0;
    *y = y0;
    *w = x1 - x0;
    *h = y1 - y0;
    return 1;
}

static inline int in_clip(int x, int y)
{
    return x >= clip_x0 && x < clip_x1 && y >= clip_y0 && y < clip_y1;
}


/* ---------- colour maths ---------- */

/* Mix src over dst with alpha 0..255. */
static inline unsigned int blend(unsigned int dst, unsigned int src, int alpha)
{
    unsigned int a = (unsigned int)alpha + (alpha >> 7);   /* 0..256 */
    unsigned int inv = 256 - a;
    unsigned int rb = (((src & 0xFF00FF) * a + (dst & 0xFF00FF) * inv) >> 8) & 0xFF00FF;
    unsigned int g = (((src & 0x00FF00) * a + (dst & 0x00FF00) * inv) >> 8) & 0x00FF00;
    return rb | g;
}

static inline void plot(int x, int y, color_t c, int alpha)
{
    if (alpha <= 0 || !in_clip(x, y))
        return;

    unsigned int *p = &target[y * target_w + x];
    *p = alpha >= 255 ? c : blend(*p, c, alpha);
}

/* t = 0 gives a, t = 255 gives b. */
color_t gfx_mix(color_t a, color_t b, int t)
{
    return blend(a, b, t);
}


/* ---------- rectangles ---------- */

void gfx_fill(int x, int y, int w, int h, color_t c)
{
    if (!clip(&x, &y, &w, &h))
        return;

    for (int row = 0; row < h; row++)
        fill32(&target[(y + row) * target_w + x], c, w);
}

void gfx_blend(int x, int y, int w, int h, color_t c, int alpha)
{
    if (alpha >= 255)
    {
        gfx_fill(x, y, w, h, c);
        return;
    }

    if (alpha <= 0 || !clip(&x, &y, &w, &h))
        return;

    for (int row = 0; row < h; row++)
    {
        unsigned int *p = &target[(y + row) * target_w + x];

        for (int i = 0; i < w; i++)
            p[i] = blend(p[i], c, alpha);
    }
}

void gfx_gradient_v(int x, int y, int w, int h, color_t top, color_t bottom, int alpha)
{
    for (int row = 0; row < h; row++)
    {
        color_t c = blend(top, bottom, h > 1 ? row * 255 / (h - 1) : 0);
        gfx_blend(x, y + row, w, 1, c, alpha);
    }
}

/*
 * How much of pixel (px, py) is inside a rounded rectangle, in 16ths.
 * Sampled on a 4x4 grid so the corners are smooth. Positions are
 * worked out in eighths of a pixel to stay in integer maths.
 */
static int round_coverage(int px, int py, int x, int y, int w, int h, int r)
{
    int cx, cy;

    if (r <= 0)
        return (px >= x && px < x + w && py >= y && py < y + h) ? 16 : 0;

    if (px < x + r)
        cx = x + r;
    else if (px >= x + w - r)
        cx = x + w - r;
    else
        return 16;

    if (py < y + r)
        cy = y + r;
    else if (py >= y + h - r)
        cy = y + h - r;
    else
        return 16;

    int covered = 0;
    int limit = (r * 8) * (r * 8);

    for (int sy = 0; sy < 4; sy++)
    {
        int dy = (py - cy) * 8 + sy * 2 + 1;

        for (int sx = 0; sx < 4; sx++)
        {
            int dx = (px - cx) * 8 + sx * 2 + 1;

            if (dx * dx + dy * dy <= limit)
                covered++;
        }
    }

    return covered;
}

void gfx_round_rect(int x, int y, int w, int h, int r, color_t c, int alpha)
{
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;

    /* Middle band: plain rows. */
    gfx_blend(x, y + r, w, h - 2 * r, c, alpha);

    /* Top and bottom bands: straight part plus antialiased corners. */
    for (int row = 0; row < r; row++)
    {
        int ys[2] = { y + row, y + h - 1 - row };

        for (int k = 0; k < 2; k++)
        {
            int py = ys[k];

            gfx_blend(x + r, py, w - 2 * r, 1, c, alpha);

            for (int px = x; px < x + r; px++)
                plot(px, py, c, alpha * round_coverage(px, py, x, y, w, h, r) / 16);

            for (int px = x + w - r; px < x + w; px++)
                plot(px, py, c, alpha * round_coverage(px, py, x, y, w, h, r) / 16);
        }
    }
}

/* A 1-pixel antialiased border around a rounded rectangle. */
void gfx_round_outline(int x, int y, int w, int h, int r, color_t c, int alpha)
{
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;

    /* Straight edges. */
    gfx_blend(x + r, y, w - 2 * r, 1, c, alpha);
    gfx_blend(x + r, y + h - 1, w - 2 * r, 1, c, alpha);
    gfx_blend(x, y + r, 1, h - 2 * r, c, alpha);
    gfx_blend(x + w - 1, y + r, 1, h - 2 * r, c, alpha);

    /* Corners: outer shape minus the shape 1px further in. */
    for (int row = 0; row < r; row++)
    {
        for (int col = 0; col < r; col++)
        {
            int corners[4][2] = {
                { x + col, y + row },
                { x + w - 1 - col, y + row },
                { x + col, y + h - 1 - row },
                { x + w - 1 - col, y + h - 1 - row },
            };

            for (int k = 0; k < 4; k++)
            {
                int px = corners[k][0];
                int py = corners[k][1];
                int outer = round_coverage(px, py, x, y, w, h, r);
                int inner = round_coverage(px, py, x + 1, y + 1, w - 2, h - 2, r - 1);
                int cov = outer - inner;

                if (cov > 0)
                    plot(px, py, c, alpha * cov / 16);
            }
        }
    }
}

void gfx_circle(int cx, int cy, int r, color_t c, int alpha)
{
    gfx_round_rect(cx - r, cy - r, r * 2, r * 2, r, c, alpha);
}


/* ---------- images and masks ---------- */

void gfx_image_alpha(int x, int y, const struct image *img, int alpha)
{
    for (int row = 0; row < img->h; row++)
    {
        int py = y + row;

        if (py < clip_y0 || py >= clip_y1)
            continue;

        for (int col = 0; col < img->w; col++)
        {
            unsigned int p = img->px[row * img->w + col];
            int a = (int)(p >> 24) * alpha / 255;

            if (a)
                plot(x + col, py, p & 0xFFFFFF, a);
        }
    }
}

/* Draw an image's shape in one colour (its alpha channel only). */
void gfx_image_tint(int x, int y, const struct image *img, color_t c)
{
    for (int row = 0; row < img->h; row++)
        for (int col = 0; col < img->w; col++)
        {
            int a = (int)(img->px[row * img->w + col] >> 24);

            if (a)
                plot(x + col, y + row, c, a);
        }
}

/* Rounded rectangle filled with a top-to-bottom gradient. */
void gfx_round_gradient(int x, int y, int w, int h, int r, color_t top, color_t bottom, int alpha)
{
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;

    for (int row = 0; row < h; row++)
    {
        color_t c = blend(top, bottom, h > 1 ? row * 255 / (h - 1) : 0);
        int py = y + row;

        if (row >= r && row < h - r)
        {
            gfx_blend(x, py, w, 1, c, alpha);
            continue;
        }

        gfx_blend(x + r, py, w - 2 * r, 1, c, alpha);

        for (int px = x; px < x + r; px++)
            plot(px, py, c, alpha * round_coverage(px, py, x, y, w, h, r) / 16);

        for (int px = x + w - r; px < x + w; px++)
            plot(px, py, c, alpha * round_coverage(px, py, x, y, w, h, r) / 16);
    }
}

void gfx_image(int x, int y, const struct image *img)
{
    gfx_image_alpha(x, y, img, 255);
}

void gfx_mask(int x, int y, const struct mask *m, color_t c, int alpha)
{
    for (int row = 0; row < m->h; row++)
    {
        for (int col = 0; col < m->w; col++)
        {
            int a = m->a[row * m->w + col];

            if (a)
                plot(x + col, y + row, c, a * alpha / 255);
        }
    }
}

/* Copy a full-screen picture (e.g. the wallpaper) into the back buffer. */
void gfx_copy_screen(const unsigned int *pixels)
{
    copy32(backbuffer, pixels, screen_width * screen_height);
}

/* Copy an opaque 0xRRGGBB picture (e.g. an app's window) quickly. */
void gfx_blit(int x, int y, int w, int h, const unsigned int *pixels)
{
    int cx = x, cy = y, cw = w, ch = h;

    if (!clip(&cx, &cy, &cw, &ch))
        return;

    for (int row = 0; row < ch; row++)
        copy32(&target[(cy + row) * target_w + cx],
               &pixels[(cy - y + row) * w + (cx - x)], cw);
}

/* Draw a raw 0xRRGGBB picture of any size. */
void gfx_pixels(int x, int y, int w, int h, const unsigned int *pixels)
{
    for (int row = 0; row < h; row++)
    {
        for (int col = 0; col < w; col++)
            plot(x + col, y + row, pixels[row * w + col], 255);
    }
}


/* ---------- text ---------- */

static const struct glyph *glyph_of(const struct font *f, char ch)
{
    unsigned char c = (unsigned char)ch;

    if (c < 32 || c > 130)
        c = '?';

    /* Characters a font doesn't have come out empty; show '?' instead. */
    if (c > 126 && f->glyphs[c - 32].advance == 0)
        c = '?';

    return &f->glyphs[c - 32];
}

int gfx_text_width_spaced(const struct font *f, const char *text, int spacing)
{
    int w = 0;
    int n = 0;

    for (; *text; text++, n++)
        w += glyph_of(f, *text)->advance + spacing;

    return n ? w - spacing : 0;
}

int gfx_text_width(const struct font *f, const char *text)
{
    return gfx_text_width_spaced(f, text, 0);
}

/* (x, y) is the top-left of the line. Returns the x after the text. */
int gfx_text_spaced(const struct font *f, int x, int y, const char *text,
                    color_t c, int spacing)
{
    for (; *text; text++)
    {
        const struct glyph *g = glyph_of(f, *text);
        const unsigned char *a = &f->data[g->offset];

        for (int row = 0; row < g->h; row++)
        {
            for (int col = 0; col < g->w; col++)
            {
                int alpha = a[row * g->w + col];

                if (alpha)
                    plot(x + g->xoff + col, y + g->yoff + row, c, alpha);
            }
        }

        x += g->advance + spacing;
    }

    return x;
}

int gfx_text(const struct font *f, int x, int y, const char *text, color_t c)
{
    return gfx_text_spaced(f, x, y, text, c, 0);
}

void gfx_text_centered(const struct font *f, int center_x, int y,
                       const char *text, color_t c, int spacing)
{
    gfx_text_spaced(f, center_x - gfx_text_width_spaced(f, text, spacing) / 2,
                    y, text, c, spacing);
}


/* ---------- putting it on the screen ---------- */

static void present_rows(int x, int y, int w, int h)
{
    for (int row = y; row < y + h; row++)
    {
        unsigned int *src = &backbuffer[row * screen_width + x];
        unsigned char *dst = framebuffer + row * pitch + x * bytes_per_pixel;

        if (bytes_per_pixel == 4)
        {
            copy32(dst, src, w);
        }
        else
        {
            for (int i = 0; i < w; i++)
            {
                dst[i * 3] = src[i] & 0xFF;
                dst[i * 3 + 1] = (src[i] >> 8) & 0xFF;
                dst[i * 3 + 2] = (src[i] >> 16) & 0xFF;
            }
        }
    }
}

void graphics_present(void)
{
    present_rows(0, 0, screen_width, screen_height);

    if (cursor_visible)
        cursor_show(cursor_x, cursor_y);
}


/* ---------- mouse cursor ---------- */

/* 'X' = dark outline, 'o' = white fill. */
static const char *const arrow[CURSOR_H] = {
    "X           ",
    "XX          ",
    "XoX         ",
    "XooX        ",
    "XoooX       ",
    "XooooX      ",
    "XoooooX     ",
    "XooooooX    ",
    "XoooooooX   ",
    "XooooooooX  ",
    "XoooooooooX ",
    "XooooooXXXXX",
    "XoooXooX    ",
    "XooX XooX   ",
    "XoX  XooX   ",
    "XX    XooX  ",
    "X     XooX  ",
    "       XooX ",
    "        XX  ",
};

static void screen_put(int x, int y, unsigned int c)
{
    if (x < 0 || y < 0 || x >= screen_width || y >= screen_height)
        return;

    unsigned char *p = framebuffer + y * pitch + x * bytes_per_pixel;

    if (bytes_per_pixel == 4)
        *(unsigned int *)p = c;
    else
    {
        p[0] = c & 0xFF;
        p[1] = (c >> 8) & 0xFF;
        p[2] = (c >> 16) & 0xFF;
    }
}

void cursor_hide(void)
{
    if (!cursor_visible)
        return;

    cursor_visible = 0;

    int w = CURSOR_W, h = CURSOR_H;

    if (cursor_x + w > screen_width) w = screen_width - cursor_x;
    if (cursor_y + h > screen_height) h = screen_height - cursor_y;

    if (w > 0 && h > 0)
        present_rows(cursor_x, cursor_y, w, h);
}

void cursor_show(int x, int y)
{
    cursor_hide();

    cursor_x = x;
    cursor_y = y;

    for (int row = 0; row < CURSOR_H; row++)
    {
        for (int col = 0; col < CURSOR_W; col++)
        {
            char c = arrow[row][col];

            if (c == 'X')
                screen_put(x + col, y + row, 0x0A0F1E);
            else if (c == 'o')
                screen_put(x + col, y + row, 0xFFFFFF);
        }
    }

    cursor_visible = 1;
}
