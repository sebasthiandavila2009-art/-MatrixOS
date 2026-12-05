/*
 * MatrixOS app SDK
 *
 * Everything an app needs to talk to MatrixOS: system call wrappers,
 * drawing helpers and a few string / maths functions (apps can't use
 * the kernel's code, they only get what's here).
 *
 * An app looks like:
 *
 *     APP("Calculator", APP_ICON_CALCULATOR);
 *
 *     int main(void)
 *     {
 *         window(320, 480, "Calculator");
 *         for (;;) {
 *             struct app_event e;
 *             wait_event(&e);
 *             ... draw ..., then present();
 *         }
 *     }
 */
#ifndef MATRIX_H
#define MATRIX_H

#include "../include/matrix_abi.h"

typedef unsigned int u32;
typedef unsigned long long u64;

/* Puts the app header (name, icon, entry point) at the start of the file. */
extern char _start[], __image_size[], __memory_end[];

#define APP(name, icon)                                                  \
    __attribute__((section(".header"), used))                           \
    const struct app_header app_header = {                              \
        APP_MAGIC, APP_ABI_VERSION, (unsigned int)_start,                \
        (unsigned int)__image_size, (unsigned int)__memory_end,          \
        name, icon, { 0, 0, 0 }                                          \
    }

/* ---------- system calls ---------- */

static inline int syscall5(int n, u32 a, u32 b, u32 c, u32 d, u32 e)
{
    int result;
    __asm__ volatile ("int $0x30"
                      : "=a"(result)
                      : "a"(n), "b"(a), "c"(b), "d"(c), "S"(d), "D"(e)
                      : "memory");
    return result;
}

#define XY(x, y) (((u32)(x) & 0xFFFF) | ((u32)(y) << 16))

static inline void exit_app(void) { syscall5(SYS_EXIT, 0, 0, 0, 0, 0); }
static inline int window(int w, int h, const char *title) { return syscall5(SYS_WINDOW, w, h, (u32)title, 0, 0); }
static inline int wait_event(struct app_event *e) { return syscall5(SYS_WAIT_EVENT, (u32)e, 0, 0, 0, 0); }
static inline void present(void) { syscall5(SYS_PRESENT, 0, 0, 0, 0, 0); }
static inline void get_theme(struct app_theme *t) { syscall5(SYS_THEME, (u32)t, 0, 0, 0, 0); }
static inline void get_time(struct app_time *t) { syscall5(SYS_TIME, (u32)t, 0, 0, 0, 0); }
static inline u32 ticks(void) { return (u32)syscall5(SYS_TICKS, 0, 0, 0, 0, 0); }

/* Colours are 0xRRGGBB; alpha 0..255 (255 = solid). */
static inline u32 argb(u32 rgb, int alpha) { return ((u32)alpha << 24) | (rgb & 0xFFFFFF); }

static inline void fill(int x, int y, int w, int h, u32 rgb, int alpha)
{ syscall5(SYS_FILL, x, y, w, h, argb(rgb, alpha)); }

static inline void round_rect(int x, int y, int w, int h, int r, u32 rgb, int alpha)
{ syscall5(SYS_ROUND_RECT, XY(x, y), XY(w, h), r, argb(rgb, alpha), 0); }

static inline void circle(int cx, int cy, int r, u32 rgb, int alpha)
{ syscall5(SYS_CIRCLE, XY(cx, cy), r, argb(rgb, alpha), 0, 0); }

static inline int text(int x, int y, const char *s, u32 rgb, int font)
{ return syscall5(SYS_TEXT, XY(x, y), (u32)s, argb(rgb, 255), font, 0); }

static inline int text_width(const char *s, int font) { return syscall5(SYS_TEXT_WIDTH, (u32)s, font, 0, 0, 0); }
static inline int font_height(int font) { return syscall5(SYS_FONT_HEIGHT, font, 0, 0, 0, 0); }

/* ---------- helpers (matrix.c) ---------- */

void text_centered(int cx, int y, const char *s, u32 rgb, int font);
void text_right(int right_x, int y, const char *s, u32 rgb, int font);
u32 mix(u32 a, u32 b, int t);           /* t = 0 -> a, 255 -> b */

int str_len(const char *s);
void str_copy(char *dst, const char *src, int max);
void str_append(char *dst, const char *src, int max);

/* 128-bit helpers, so apps can do exact maths without libraries. */
u64 mul_div_u64(u64 a, u64 b, u64 d, int *overflow);   /* a * b / d, rounded */

#endif
