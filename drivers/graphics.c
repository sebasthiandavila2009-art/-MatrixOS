// MatrixOS Graphics Driver
// Version 3.0 - Bochs/QEMU display adapter + VESA, 32-bit colour
//
// 3.0: drawing can be limited to the part of the screen that changed
// (gfx_set_base_clip + graphics_present_rect), text and pictures are drawn
// with their clipping worked out once instead of per pixel, and the mouse
// pointer is a smooth, shadowed arrow that doesn't flicker when the screen
// under it is redrawn.
//
// Stage 2 picks a VESA mode (1280x720 if the card has it) and leaves
// the details at VIDEO_INFO. If the graphics card is the Bochs/QEMU
// display adapter (QEMU's standard VGA, also VirtualBox), MatrixOS
// drives it directly and can change the resolution at any time.
//
// Everything is drawn into a back buffer in memory (0xRRGGBB per pixel).
// graphics_present() compares it with a copy of what's already on the
// screen and only sends the pixels that changed, so a blinking cursor
// or a ticking clock costs a few hundred pixels, not a whole frame.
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
static unsigned int *front = 0;         /* what's on the screen now */
static int full_present = 1;            /* next present: send everything */

/* Bochs/QEMU display adapter ("DISPI" registers). */
#define DISPI_INDEX   0x1CE
#define DISPI_DATA    0x1CF
#define DISPI_ID      0
#define DISPI_XRES    1
#define DISPI_YRES    2
#define DISPI_BPP     3
#define DISPI_ENABLE  4
#define DISPI_VIRT_W  6
#define DISPI_VIRT_H  7
#define DISPI_X_OFF   8
#define DISPI_Y_OFF   9
#define DISPI_ENABLED 0x01
#define DISPI_LFB     0x40
#define DISPI_KEEP    0x80              /* don't clear video memory */
#define VRAM_LIMIT    (16u * 1024 * 1024)

static int bga = 0;

static const short modes[][2] = {
    { 1024, 768 }, { 1280, 720 }, { 1280, 800 }, { 1366, 768 },
    { 1440, 900 }, { 1600, 900 }, { 1920, 1080 },
};
#define MODE_COUNT ((int)(sizeof(modes) / sizeof(modes[0])))

/* Where drawing goes: normally the back buffer, or an app's surface. */
static unsigned int *target = 0;
static int target_w = 0;
static int target_h = 0;

static int clip_x0, clip_y0, clip_x1, clip_y1;
static int org_x = 0, org_y = 0;            /* where the target's top-left is on the screen */

/* The part of the screen being redrawn: drawing on the screen never goes outside it. */
static int base_on = 0, base_x0, base_y0, base_x1, base_y1;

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

    /* The Bochs/QEMU adapter: find it on PCI and check it answers. */
    int bus, dev, fn;

    if (pci_find(0x1234, 0x1111, &bus, &dev, &fn) || pci_find(0x80EE, 0xBEEF, &bus, &dev, &fn))
    {
        outw(DISPI_INDEX, DISPI_ID);
        unsigned short id = inw(DISPI_DATA);
        unsigned int bar = pci_read(bus, dev, fn, 0x10) & 0xFFFFFFF0;

        if (id >= 0xB0C0 && id <= 0xB0C5 && bar)
        {
            bga = 1;
            framebuffer = (unsigned char *)bar;
        }
    }

    backbuffer = kmalloc(screen_width * screen_height * 4);
    front = kmalloc(screen_width * screen_height * 4);

    if (!backbuffer || !front)
        return 0;

    gfx_target_screen();
    gfx_fill(0, 0, screen_width, screen_height, BLACK);
    graphics_present();
    return 1;
}

const char *graphics_driver(void)
{
    return bga ? "Bochs/QEMU display adapter" : "VESA (BIOS mode)";
}

int graphics_can_change_mode(void)
{
    return bga;
}

int graphics_mode_count(void)
{
    return MODE_COUNT;
}

void graphics_mode(int index, int *w, int *h)
{
    if (index < 0 || index >= MODE_COUNT)
        index = 1;

    *w = modes[index][0];
    *h = modes[index][1];
}

static void dispi(int reg, int value)
{
    outw(DISPI_INDEX, (unsigned short)reg);
    outw(DISPI_DATA, (unsigned short)value);
}

/*
 * Switch the screen to w x h. Only with the Bochs/QEMU adapter. The
 * caller re-lays out the desktop and wallpaper afterwards.
 */
int graphics_set_mode(int w, int h)
{
    if (!bga || w < 640 || h < 480 || (unsigned int)(w * h * 4) > VRAM_LIMIT)
        return 0;

    if (w == screen_width && h == screen_height && bytes_per_pixel == 4)
        return 1;

    unsigned int *new_back = kmalloc(w * h * 4);
    unsigned int *new_front = kmalloc(w * h * 4);

    if (!new_back || !new_front)
    {
        kfree(new_back);
        kfree(new_front);
        return 0;
    }

    dispi(DISPI_ENABLE, 0);
    dispi(DISPI_XRES, w);
    dispi(DISPI_YRES, h);
    dispi(DISPI_BPP, 32);
    dispi(DISPI_VIRT_W, w);
    dispi(DISPI_VIRT_H, h);
    dispi(DISPI_X_OFF, 0);
    dispi(DISPI_Y_OFF, 0);
    dispi(DISPI_ENABLE, DISPI_ENABLED | DISPI_LFB);

    /* Did the card take it? */
    outw(DISPI_INDEX, DISPI_XRES);
    int got_w = inw(DISPI_DATA);
    outw(DISPI_INDEX, DISPI_YRES);
    int got_h = inw(DISPI_DATA);

    if (got_w != w || got_h != h)
    {
        kfree(new_back);
        kfree(new_front);

        /* Put the old mode back. */
        dispi(DISPI_ENABLE, 0);
        dispi(DISPI_XRES, screen_width);
        dispi(DISPI_YRES, screen_height);
        dispi(DISPI_BPP, bytes_per_pixel * 8);
        dispi(DISPI_ENABLE, DISPI_ENABLED | DISPI_LFB);
        full_present = 1;
        return 0;
    }

    kfree(backbuffer);
    kfree(front);
    backbuffer = new_back;
    front = new_front;
    screen_width = w;
    screen_height = h;
    pitch = w * 4;
    bytes_per_pixel = 4;
    cursor_visible = 0;
    full_present = 1;

    gfx_target_screen();
    gfx_fill(0, 0, w, h, BLACK);
    return 1;
}

void graphics_apply_saved_mode(void)
{
    int w, h;

    if (!bga)
        return;

    graphics_mode(settings_get(SET_RESOLUTION), &w, &h);
    graphics_set_mode(w, h);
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
    org_x = org_y = 0;
    gfx_reset_clip();
}

/* Draw into a w x h picture that stands for the part of the screen at (x, y):
   everything is drawn with screen coordinates, as if on the screen itself. */
void gfx_target_at(unsigned int *buffer, int w, int h, int x, int y)
{
    target = (unsigned int *)((unsigned int)buffer - (unsigned int)(y * w + x) * 4u);
    target_w = w;
    target_h = h;
    org_x = x;
    org_y = y;
    gfx_reset_clip();
}

void gfx_target_screen(void)
{
    gfx_target(backbuffer, screen_width, screen_height);
}


/* ---------- clipping ---------- */

void gfx_set_clip(int x, int y, int w, int h)
{
    gfx_reset_clip();
    if (x > clip_x0) clip_x0 = x;
    if (y > clip_y0) clip_y0 = y;
    if (x + w < clip_x1) clip_x1 = x + w;
    if (y + h < clip_y1) clip_y1 = y + h;
}

void gfx_reset_clip(void)
{
    clip_x0 = org_x;
    clip_y0 = org_y;
    clip_x1 = org_x + target_w;
    clip_y1 = org_y + target_h;

    if (base_on)
    {
        if (base_x0 > clip_x0) clip_x0 = base_x0;
        if (base_y0 > clip_y0) clip_y0 = base_y0;
        if (base_x1 < clip_x1) clip_x1 = base_x1;
        if (base_y1 < clip_y1) clip_y1 = base_y1;
    }
}

/* Limit all drawing on the screen to this rectangle (until gfx_clear_base_clip). */
void gfx_set_base_clip(int x, int y, int w, int h)
{
    base_on = 1;
    base_x0 = x;
    base_y0 = y;
    base_x1 = x + w;
    base_y1 = y + h;
    gfx_reset_clip();
}

void gfx_clear_base_clip(void)
{
    base_on = 0;
    gfx_reset_clip();
}

/* Is any of this rectangle inside the clip? (To skip drawing early.) */
int gfx_visible(int x, int y, int w, int h)
{
    return x < clip_x1 && y < clip_y1 && x + w > clip_x0 && y + h > clip_y0;
}

/* Copy the clipped part of a full-screen picture into the target. */
void gfx_restore(const unsigned int *full)
{
    for (int row = clip_y0; row < clip_y1; row++)
        copy32(&target[row * target_w + clip_x0], &full[row * target_w + clip_x0], clip_x1 - clip_x0);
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

    /* Clearly inside or outside the curve: no need to sample. */
    {
        int ddx = (px - cx) * 8 + 4, ddy = (py - cy) * 8 + 4;
        int d2 = ddx * ddx + ddy * ddy;
        int in = r * 8 - 7, out = r * 8 + 7;
        if (in > 0 && d2 <= in * in)
            return 16;
        if (d2 >= out * out)
            return 0;
    }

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
    if (!gfx_visible(x, y, w, h) || alpha <= 0)
        return;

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

            if (py < clip_y0 || py >= clip_y1)
                continue;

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
    if (!gfx_visible(x, y, w, h) || alpha <= 0)
        return;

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
    int c0 = x < clip_x0 ? clip_x0 - x : 0, c1 = x + img->w > clip_x1 ? clip_x1 - x : img->w;
    int r0 = y < clip_y0 ? clip_y0 - y : 0, r1 = y + img->h > clip_y1 ? clip_y1 - y : img->h;

    for (int row = r0; row < r1; row++)
    {
        unsigned int *out = &target[(y + row) * target_w + x];
        const unsigned int *src = &img->px[row * img->w];

        for (int col = c0; col < c1; col++)
        {
            unsigned int p = src[col];
            int a = (int)(p >> 24) * alpha / 255;

            if (a >= 255)
                out[col] = p & 0xFFFFFF;
            else if (a)
                out[col] = blend(out[col], p & 0xFFFFFF, a);
        }
    }
}

/* Draw an image's shape in one colour (its alpha channel only). */
void gfx_image_tint(int x, int y, const struct image *img, color_t c)
{
    if (!gfx_visible(x, y, img->w, img->h))
        return;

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
    if (!gfx_visible(x, y, w, h) || alpha <= 0)
        return;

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
    int c0 = x < clip_x0 ? clip_x0 - x : 0, c1 = x + m->w > clip_x1 ? clip_x1 - x : m->w;
    int r0 = y < clip_y0 ? clip_y0 - y : 0, r1 = y + m->h > clip_y1 ? clip_y1 - y : m->h;

    for (int row = r0; row < r1; row++)
    {
        unsigned int *p = &target[(y + row) * target_w + x];
        const unsigned char *src = &m->a[row * m->w];

        for (int col = c0; col < c1; col++)
            if (src[col])
            {
                int a = src[col] * alpha / 255;
                p[col] = a >= 255 ? c : blend(p[col], c, a);
            }
    }
}

/* Copy a full-screen picture (e.g. the wallpaper) into the back buffer. */
void gfx_copy_screen(const unsigned int *pixels)
{
    gfx_restore(pixels);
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

/* A window's picture, with its rounded corners (radius r) blended over what's behind. */
void gfx_blit_rounded(int x, int y, int w, int h, const unsigned int *pixels, int r)
{
    int cx = x, cy = y, cw = w, ch = h;

    if (!clip(&cx, &cy, &cw, &ch))
        return;

    for (int row = cy; row < cy + ch; row++)
    {
        const unsigned int *src = &pixels[(row - y) * w];
        unsigned int *dst = &target[row * target_w];
        int corner_row = row < y + r || row >= y + h - r;

        if (!corner_row)
        {
            copy32(&dst[cx], &src[cx - x], cw);
            continue;
        }

        int a0 = cx, a1 = cx + cw;
        int m0 = x + r > a0 ? x + r : a0, m1 = x + w - r < a1 ? x + w - r : a1;
        if (m1 > m0)
            copy32(&dst[m0], &src[m0 - x], m1 - m0);
        for (int px = a0; px < a1; px++)
        {
            if (px >= m0 && px < m1)
                continue;
            int cov = round_coverage(px, row, x, y, w, h, r);
            if (cov >= 16)
                dst[px] = src[px - x];
            else if (cov > 0)
                dst[px] = blend(dst[px], src[px - x], cov * 16 - (cov > 8 ? 1 : 0));
        }
    }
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


/* ---------- lines and scaled pictures ---------- */

static unsigned int isqrt(unsigned int v)
{
    unsigned int r = 0, bit = 1u << 30;

    while (bit > v)
        bit >>= 2;

    while (bit)
    {
        if (v >= r + bit)
        {
            v -= r + bit;
            r = (r >> 1) + bit;
        }
        else
            r >>= 1;

        bit >>= 2;
    }

    return r;
}

/* A smooth line `width` pixels thick with round ends. */
void gfx_line(int x1, int y1, int x2, int y2, int width, color_t c, int alpha)
{
    if (width < 1)
        width = 1;

    /* Work in 1/16ths of a pixel; pixel centres are at +8. */
    int ax = x1 * 16 + 8, ay = y1 * 16 + 8, bx = x2 * 16 + 8, by = y2 * 16 + 8;
    int half = width * 8;                       /* radius, 1/16 px */
    int dx = bx - ax, dy = by - ay;
    int len2 = dx * dx + dy * dy;
    int len = (int)isqrt((unsigned int)len2);
    long long inv = len2 > 0 ? (4096LL << 20) / len2 : 0;      /* t = dot * inv >> 20 */

    int minx = (x1 < x2 ? x1 : x2) - width, maxx = (x1 > x2 ? x1 : x2) + width;
    int miny = (y1 < y2 ? y1 : y2) - width, maxy = (y1 > y2 ? y1 : y2) + width;

    if (miny < clip_y0) miny = clip_y0;
    if (maxy >= clip_y1) maxy = clip_y1 - 1;
    if (minx < clip_x0) minx = clip_x0;
    if (maxx >= clip_x1) maxx = clip_x1 - 1;

    for (int py = miny; py <= maxy; py++)
    {
        int cy = py * 16 + 8 - ay;
        int x_lo = minx, x_hi = maxx;

        /* Only the pixels near the line on this row. */
        if (dy != 0 && len > 0)
        {
            /* |cx*dy - cy*dx| <= (half + 8) * len */
            long long reach = (long long)(half + 16) * len;
            long long a0 = (long long)cy * dx - reach, a1 = (long long)cy * dx + reach;
            long long lo = dy > 0 ? a0 : a1, hi = dy > 0 ? a1 : a0;
            int cx_lo = (int)(lo / dy), cx_hi = (int)(hi / dy);
            if (cx_lo > cx_hi) { int t = cx_lo; cx_lo = cx_hi; cx_hi = t; }
            int p_lo = (cx_lo + ax - 8) / 16 - 1, p_hi = (cx_hi + ax - 8) / 16 + 1;
            if (p_lo > x_lo) x_lo = p_lo;
            if (p_hi < x_hi) x_hi = p_hi;
        }

        for (int px = x_lo; px <= x_hi; px++)
        {
            int cx = px * 16 + 8 - ax;
            int qx = cx, qy = cy;

            if (len2 > 0)
            {
                /* Closest point on the segment, t in 0..4096. */
                int dot = cx * dx + cy * dy;
                int t = dot <= 0 ? 0 : dot >= len2 ? 4096 : (int)(((long long)dot * inv) >> 20);

                qx = cx - dx * t / 4096;
                qy = cy - dy * t / 4096;
            }

            int d2 = qx * qx + qy * qy;
            int far = half + 8;
            if (d2 >= far * far)
                continue;
            int d = (int)isqrt((unsigned int)d2);
            int cover = half + 8 - d;           /* 16 = fully inside */

            if (cover > 16)
                cover = 16;

            plot(px, py, c, alpha * cover / 16);
        }
    }
}

/* Draw a 0xRRGGBB picture scaled smoothly into a w x h box. */
void gfx_scale(int x, int y, int w, int h, const unsigned int *src, int sw, int sh)
{
    if (w <= 0 || h <= 0 || sw <= 0 || sh <= 0)
        return;

    for (int row = 0; row < h; row++)
    {
        int ty = y + row;

        if (ty < clip_y0 || ty >= clip_y1)
            continue;

        int fy = ((2 * row + 1) * sh * 128) / h - 128;
        if (fy < 0) fy = 0;
        if (fy > (sh - 1) * 256) fy = (sh - 1) * 256;

        int y0 = fy >> 8, y1 = y0 + 1 < sh ? y0 + 1 : y0, wy = fy & 255;
        const unsigned int *r0 = &src[y0 * sw], *r1 = &src[y1 * sw];
        unsigned int *out = &target[ty * target_w];

        for (int col = 0; col < w; col++)
        {
            int tx = x + col;

            if (tx < clip_x0 || tx >= clip_x1)
                continue;

            int fx = ((2 * col + 1) * sw * 128) / w - 128;
            if (fx < 0) fx = 0;
            if (fx > (sw - 1) * 256) fx = (sw - 1) * 256;

            int x0 = fx >> 8, x1 = x0 + 1 < sw ? x0 + 1 : x0, wx = fx & 255;
            unsigned int pixel = 0;

            for (int shift = 16; shift >= 0; shift -= 8)
            {
                int a = (r0[x0] >> shift) & 255, b = (r0[x1] >> shift) & 255;
                int c = (r1[x0] >> shift) & 255, d = (r1[x1] >> shift) & 255;
                int top = a * (256 - wx) + b * wx;
                int bottom = c * (256 - wx) + d * wx;

                pixel = (pixel << 8) | (unsigned int)((top * (256 - wy) + bottom * wy) >> 16);
            }

            out[tx] = pixel;
        }
    }
}


/* An app's picture (0xAARRGGBB, alpha 255 = solid) scaled into a box, smooth
   (bilinear), with see-through pixels blended over what's there. */
void gfx_picture(int x, int y, int w, int h, const unsigned int *src, int sw, int sh)
{
    if (w <= 0 || h <= 0 || sw <= 0 || sh <= 0)
        return;

    int same = w == sw && h == sh;

    for (int row = 0; row < h; row++)
    {
        int ty = y + row;

        if (ty < clip_y0 || ty >= clip_y1)
            continue;

        int fy = same ? row * 256 : ((2 * row + 1) * sh * 128) / h - 128;
        if (fy < 0) fy = 0;
        if (fy > (sh - 1) * 256) fy = (sh - 1) * 256;

        int y0 = fy >> 8, y1 = y0 + 1 < sh ? y0 + 1 : y0, wy = fy & 255;
        const unsigned int *r0 = &src[y0 * sw], *r1 = &src[y1 * sw];
        unsigned int *out = &target[ty * target_w];

        for (int col = 0; col < w; col++)
        {
            int tx = x + col;

            if (tx < clip_x0 || tx >= clip_x1)
                continue;

            unsigned int pixel;

            if (same)
                pixel = r0[col];
            else
            {
                int fx = ((2 * col + 1) * sw * 128) / w - 128;
                if (fx < 0) fx = 0;
                if (fx > (sw - 1) * 256) fx = (sw - 1) * 256;

                int x0 = fx >> 8, x1 = x0 + 1 < sw ? x0 + 1 : x0, wx = fx & 255;
                unsigned int p00 = r0[x0], p01 = r0[x1], p10 = r1[x0], p11 = r1[x1];

                if (p00 == p01 && p00 == p10 && p00 == p11)
                    pixel = p00;
                else
                {
                    /* Weight colours by alpha so see-through pixels don't darken edges. */
                    int w00 = (256 - wx) * (256 - wy), w01 = wx * (256 - wy), w10 = (256 - wx) * wy, w11 = wx * wy;
                    unsigned int a00 = p00 >> 24, a01 = p01 >> 24, a10 = p10 >> 24, a11 = p11 >> 24;
                    unsigned int alpha = (a00 * w00 + a01 * w01 + a10 * w10 + a11 * w11) >> 16;

                    pixel = alpha << 24;
                    if (alpha)
                        for (int shift = 16; shift >= 0; shift -= 8)
                        {
                            unsigned int sum = ((p00 >> shift) & 255) * a00 * (unsigned)(w00 >> 8) +
                                               ((p01 >> shift) & 255) * a01 * (unsigned)(w01 >> 8) +
                                               ((p10 >> shift) & 255) * a10 * (unsigned)(w10 >> 8) +
                                               ((p11 >> shift) & 255) * a11 * (unsigned)(w11 >> 8);
                            unsigned int weight = a00 * (unsigned)(w00 >> 8) + a01 * (unsigned)(w01 >> 8) +
                                                  a10 * (unsigned)(w10 >> 8) + a11 * (unsigned)(w11 >> 8);
                            unsigned int v = weight ? sum / weight : 0;
                            pixel |= (v > 255 ? 255 : v) << shift;
                        }
                }
            }

            unsigned int a = pixel >> 24;

            if (a == 255)
                out[tx] = pixel & 0xFFFFFF;
            else if (a)
            {
                unsigned int d = out[tx], blended = 0;

                for (int shift = 16; shift >= 0; shift -= 8)
                {
                    unsigned int sc = (pixel >> shift) & 255, dc = (d >> shift) & 255;
                    blended |= ((sc * a + dc * (255 - a)) / 255) << shift;
                }
                out[tx] = blended;
            }
        }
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
    /* The whole line outside the clip: just measure it. */
    if (y >= clip_y1 || y + f->height + 8 <= clip_y0 || x >= clip_x1)
        return x + gfx_text_width_spaced(f, text, spacing) + (*text ? spacing : 0);

    for (; *text; text++)
    {
        const struct glyph *g = glyph_of(f, *text);
        const unsigned char *a = &f->data[g->offset];
        int gx = x + g->xoff, gy = y + g->yoff;

        /* Clip the glyph once, then draw its rows without checks. */
        int c0 = gx < clip_x0 ? clip_x0 - gx : 0;
        int c1 = gx + g->w > clip_x1 ? clip_x1 - gx : g->w;
        int r0 = gy < clip_y0 ? clip_y0 - gy : 0;
        int r1 = gy + g->h > clip_y1 ? clip_y1 - gy : g->h;

        for (int row = r0; row < r1; row++)
        {
            unsigned int *p = &target[(gy + row) * target_w + gx];
            const unsigned char *src = a + row * g->w;

            for (int col = c0; col < c1; col++)
            {
                int alpha = src[col];
                if (alpha)
                    p[col] = alpha >= 250 ? c : blend(p[col], c, alpha);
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

/* Send part of a row of `pixels` to the screen. */
static void send(int row, int x, int w, const unsigned int *pixels)
{
    const unsigned int *src = &pixels[row * screen_width + x];
    unsigned char *dst = framebuffer + row * pitch + x * bytes_per_pixel;

    if (bytes_per_pixel == 4)
    {
        copy32(dst, src, w);
        return;
    }

    for (int i = 0; i < w; i++)
    {
        dst[i * 3] = src[i] & 0xFF;
        dst[i * 3 + 1] = (src[i] >> 8) & 0xFF;
        dst[i * 3 + 2] = (src[i] >> 16) & 0xFF;
    }
}


/* Send the changed pixels inside a rectangle to the screen. */
static int cursor_overlaps(int x0, int y0, int x1, int y1);
static void cursor_draw(void);

void graphics_present_rect(int x, int y, int w, int h)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > screen_width) w = screen_width - x;
    if (y + h > screen_height) h = screen_height - y;
    if (full_present)
    {
        x = y = 0;
        w = screen_width;
        h = screen_height;
    }
    if (w <= 0 || h <= 0)
        return;

    int touched_cursor = 0;

    for (int row = y; row < y + h; row++)
    {
        unsigned int *b = &backbuffer[row * screen_width];
        unsigned int *f = &front[row * screen_width];
        int first = x, last = x + w - 1;

        if (!full_present)
        {
            /* Only the part of the row that changed. */
            while (first <= last && b[first] == f[first])
                first++;

            if (first > last)
                continue;

            while (b[last] == f[last])
                last--;
        }

        int n = last - first + 1;

        copy32(&f[first], &b[first], n);
        send(row, first, n, backbuffer);

        if (cursor_visible && cursor_overlaps(first, row, last + 1, row + 1))
            touched_cursor = 1;
    }

    full_present = 0;

    /* Put the pointer back where the new pixels went over it (no hide/show flicker). */
    if (touched_cursor)
        cursor_draw();
}

void graphics_present(void)
{
    graphics_present_rect(0, 0, screen_width, screen_height);
}


/* ---------- mouse cursor ---------- */

/*
 * A smooth arrow: worked out once from its outline (in 16ths of a pixel),
 * 4x4 samples per pixel, with a dark border and a soft shadow.
 */
#define CUR_W 22
#define CUR_H 28
static unsigned int cursor_img[CUR_W * CUR_H];      /* 0xAARRGGBB */
static int cursor_ready = 0;

static const short arrow_pts[][2] = {           /* the white part, in pixels * 16 */
    { 2 * 16, 2 * 16 }, { 2 * 16, 19 * 16 }, { 6 * 16, 15 * 16 + 8 }, { 9 * 16, 22 * 16 },
    { 12 * 16, 21 * 16 }, { 9 * 16 + 4, 14 * 16 }, { 14 * 16 + 8, 14 * 16 },
};
#define ARROW_N ((int)(sizeof(arrow_pts) / sizeof(arrow_pts[0])))

static int in_arrow(int px, int py)            /* px, py in 16ths */
{
    int inside = 0;

    for (int i = 0, j = ARROW_N - 1; i < ARROW_N; j = i++)
    {
        int xi = arrow_pts[i][0], yi = arrow_pts[i][1], xj = arrow_pts[j][0], yj = arrow_pts[j][1];

        if ((yi > py) != (yj > py) && px < xi + (xj - xi) * (py - yi) / (yj - yi))
            inside = !inside;
    }
    return inside;
}

/* Inside the arrow grown by `grow` 16ths (for the border). */
static int near_arrow(int px, int py, int grow)
{
    static const signed char dirs[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 },
                                            { 3, 3 }, { -3, 3 }, { 3, -3 }, { -3, -3 } };
    if (in_arrow(px, py))
        return 1;
    for (int d = 0; d < 8; d++)
    {
        int scale = d < 4 ? grow : grow * 2 / 3 / 3;
        if (in_arrow(px + dirs[d][0] * scale, py + dirs[d][1] * scale))
            return 1;
    }
    return 0;
}

static void cursor_build(void)
{
    static unsigned char fill_cov[CUR_W * CUR_H], edge_cov[CUR_W * CUR_H];

    for (int y = 0; y < CUR_H; y++)
        for (int x = 0; x < CUR_W; x++)
        {
            int f = 0, e = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++)
                {
                    int px = x * 16 + sx * 4 + 2, py = y * 16 + sy * 4 + 2;
                    f += in_arrow(px, py);
                    e += near_arrow(px, py, 22);
                }
            fill_cov[y * CUR_W + x] = (unsigned char)(f * 255 / 16);
            edge_cov[y * CUR_W + x] = (unsigned char)(e * 255 / 16);
        }

    for (int y = 0; y < CUR_H; y++)
        for (int x = 0; x < CUR_W; x++)
        {
            /* Shadow: the border shape, moved down a little and softened. */
            int sh = 0, n = 0;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++)
                {
                    int sx = x + dx - 1, sy = y + dy - 2;
                    if (sx >= 0 && sy >= 0 && sx < CUR_W && sy < CUR_H)
                        sh += edge_cov[sy * CUR_W + sx];
                    n++;
                }
            int shadow = sh / n * 70 / 255;
            int edge = edge_cov[y * CUR_W + x], fill = fill_cov[y * CUR_W + x];

            /* Shadow, then the dark border over it, then the white inside. */
            unsigned int c = 0x000000;
            int a = shadow;
            if (edge)
            {
                c = 0x0A0F1E;
                a = edge + a * (255 - edge) / 255;
            }
            if (fill)
            {
                /* White over (c, a): colour weighted by how much of each shows. */
                int below = a * (255 - fill) / 255, out = fill + below;
                unsigned int mixed = 0;
                for (int shift = 0; shift <= 16; shift += 8)
                {
                    int v = (255 * fill + (int)((c >> shift) & 255) * below) / (out ? out : 1);
                    mixed |= (unsigned int)(v > 255 ? 255 : v) << shift;
                }
                c = mixed;
                a = out;
            }
            cursor_img[y * CUR_W + x] = (unsigned int)a << 24 | (c & 0xFFFFFF);
        }
    cursor_ready = 1;
}

static int cursor_overlaps(int x0, int y0, int x1, int y1)
{
    return x0 < cursor_x + CUR_W && x1 > cursor_x && y0 < cursor_y + CUR_H && y1 > cursor_y;
}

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

/* Draw the pointer over what's on the screen (the front copy). */
static void cursor_draw(void)
{
    if (!cursor_ready)
        cursor_build();

    for (int row = 0; row < CUR_H; row++)
    {
        int y = cursor_y + row;
        if (y < 0 || y >= screen_height)
            continue;
        for (int col = 0; col < CUR_W; col++)
        {
            int x = cursor_x + col;
            unsigned int p = cursor_img[row * CUR_W + col];
            int a = (int)(p >> 24);
            if (x < 0 || x >= screen_width || !a)
                continue;
            unsigned int under = front[y * screen_width + x];
            screen_put(x, y, a >= 255 ? p & 0xFFFFFF : blend(under, p & 0xFFFFFF, a));
        }
    }
}

/* Put back what's on the screen under a rectangle (from the front copy). */
static void restore_rows(int x, int y, int w, int h)
{
    for (int row = y; row < y + h; row++)
        send(row, x, w, front);
}

void cursor_hide(void)
{
    if (!cursor_visible)
        return;

    cursor_visible = 0;

    int x = cursor_x, y = cursor_y, w = CUR_W, h = CUR_H;

    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > screen_width) w = screen_width - x;
    if (y + h > screen_height) h = screen_height - y;

    if (w > 0 && h > 0)
        restore_rows(x, y, w, h);
}

void cursor_show(int x, int y)
{
    x -= 2;                         /* the arrow's tip is 2 pixels in */
    y -= 2;

    if (cursor_visible && x == cursor_x && y == cursor_y)
        return;

    /* Only put back the pixels the old pointer covers and the new one doesn't
       (avoids a blink where they overlap). */
    if (cursor_visible)
    {
        int ox = cursor_x, oy = cursor_y;
        cursor_x = x;
        cursor_y = y;
        cursor_draw();
        for (int row = 0; row < CUR_H; row++)
        {
            int py = oy + row;
            if (py < 0 || py >= screen_height)
                continue;
            for (int col = 0; col < CUR_W; col++)
            {
                int px = ox + col;
                if (px < 0 || px >= screen_width)
                    continue;
                int nx = px - x, ny = py - y;
                if (nx >= 0 && ny >= 0 && nx < CUR_W && ny < CUR_H && (cursor_img[ny * CUR_W + nx] >> 24))
                    continue;
                if (cursor_img[row * CUR_W + col] >> 24)
                    screen_put(px, py, front[py * screen_width + px]);
            }
        }
        return;
    }

    cursor_x = x;
    cursor_y = y;
    cursor_draw();
    cursor_visible = 1;
}
