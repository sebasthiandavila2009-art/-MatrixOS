// MatrixOS Graphics Driver
// Version 0.3 - Double buffering, palette, images, cursor
//
// Everything is drawn into an off-screen back buffer first, then
// graphics_present() copies the finished frame to the VGA screen in
// one go. That removes flicker (you never see a half-drawn frame).
//
// The mouse cursor is drawn straight onto the VGA screen, never into
// the back buffer, so moving it only means copying a few pixels back
// from the back buffer - no full redraw needed.

#include "../include/matrixos.h"

#define CURSOR_SIZE 9

static volatile unsigned char *const vga = (volatile unsigned char *)0xA0000;
static unsigned char backbuffer[SCREEN_WIDTH * SCREEN_HEIGHT] __attribute__((aligned(4)));

static int cursor_x = 0;
static int cursor_y = 0;
static int cursor_visible = 0;

static void set_palette(unsigned char index, unsigned char r, unsigned char g, unsigned char b)
{
    /* VGA DAC: write the index, then R, G, B (each 0..63). */
    outb(0x3C8, index);
    outb(0x3C9, r);
    outb(0x3C9, g);
    outb(0x3C9, b);
}

/*
 * Set the grey ramp (16..31) at a brightness from 0 to 100%.
 * The logo is drawn only with these colours, so this fades it in
 * without redrawing anything.
 */
void graphics_logo_brightness(int percent)
{
    for (int i = 0; i < 16; i++)
    {
        unsigned char v = (unsigned char)(i * 63 * percent / (15 * 100));
        set_palette(GRAY_BASE + i, v, v, v);
    }
}

void graphics_init(void)
{
    graphics_logo_brightness(100);

    /* 32..47: deep navy -> MatrixOS blue, for backgrounds. */
    for (int i = 0; i < 16; i++)
    {
        set_palette(NIGHT_BASE + i,
                    (unsigned char)(1 + i / 3),
                    (unsigned char)(2 + i * 2 / 3),
                    (unsigned char)(8 + i * 2));
    }

    graphics_clear(BLACK);
    graphics_present();
}

void graphics_put_pixel(int x, int y, unsigned char color)
{
    if (x < 0 || x >= SCREEN_WIDTH ||
        y < 0 || y >= SCREEN_HEIGHT)
    {
        return;
    }

    backbuffer[y * SCREEN_WIDTH + x] = color;
}

void graphics_clear(unsigned char color)
{
    unsigned int fill = color * 0x01010101u;
    unsigned int *p = (unsigned int *)backbuffer;

    for (int i = 0; i < SCREEN_WIDTH * SCREEN_HEIGHT / 4; i++)
        p[i] = fill;
}

void graphics_rectangle(
    int x,
    int y,
    int width,
    int height,
    unsigned char color)
{
    /* Clip to the screen once, then fill whole rows. */
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + width > SCREEN_WIDTH ? SCREEN_WIDTH : x + width;
    int y1 = y + height > SCREEN_HEIGHT ? SCREEN_HEIGHT : y + height;

    for (int py = y0; py < y1; py++)
    {
        unsigned char *row = &backbuffer[py * SCREEN_WIDTH];

        for (int px = x0; px < x1; px++)
            row[px] = color;
    }
}

/* Draw a palette image; pixels equal to 0xFF are transparent. */
void graphics_image(int x, int y, int width, int height, const unsigned char *pixels)
{
    for (int row = 0; row < height; row++)
    {
        for (int col = 0; col < width; col++)
        {
            unsigned char c = pixels[row * width + col];

            if (c != 0xFF)
                graphics_put_pixel(x + col, y + row, c);
        }
    }
}

void graphics_present(void)
{
    const unsigned int *src = (const unsigned int *)backbuffer;
    volatile unsigned int *dst = (volatile unsigned int *)vga;

    for (int i = 0; i < SCREEN_WIDTH * SCREEN_HEIGHT / 4; i++)
        dst[i] = src[i];

    /* The copy wiped the cursor off the screen - put it back. */
    if (cursor_visible)
        cursor_show(cursor_x, cursor_y);
}

/* Arrow: 'X' = black outline, 'o' = white fill. */
static const char *const arrow[CURSOR_SIZE] = {
    "X        ",
    "XX       ",
    "XoX      ",
    "XooX     ",
    "XoooX    ",
    "XooooX   ",
    "XoooXXX  ",
    "XoXoX    ",
    "XX XX    ",
};

/* Put back the screen pixels under the cursor from the back buffer. */
void cursor_hide(void)
{
    if (!cursor_visible)
        return;

    for (int y = 0; y < CURSOR_SIZE; y++)
    {
        for (int x = 0; x < CURSOR_SIZE; x++)
        {
            int px = cursor_x + x;
            int py = cursor_y + y;

            if (px >= 0 && px < SCREEN_WIDTH && py >= 0 && py < SCREEN_HEIGHT)
                vga[py * SCREEN_WIDTH + px] = backbuffer[py * SCREEN_WIDTH + px];
        }
    }

    cursor_visible = 0;
}

void cursor_show(int new_x, int new_y)
{
    cursor_hide();

    cursor_x = new_x;
    cursor_y = new_y;

    for (int y = 0; y < CURSOR_SIZE; y++)
    {
        for (int x = 0; x < CURSOR_SIZE; x++)
        {
            int px = cursor_x + x;
            int py = cursor_y + y;
            char c = arrow[y][x];

            if (c == ' ' || px < 0 || px >= SCREEN_WIDTH ||
                py < 0 || py >= SCREEN_HEIGHT)
                continue;

            vga[py * SCREEN_WIDTH + px] = c == 'X' ? BLACK : WHITE;
        }
    }

    cursor_visible = 1;
}
