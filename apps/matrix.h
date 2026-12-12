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
        name, icon, 0, { 0, 0 }                                          \
    }

/* The same, for an app that needs more than 4MB of memory (up to 32MB). */
#define APP_WITH_MEMORY(name, icon, megabytes)                           \
    __attribute__((section(".header"), used))                           \
    const struct app_header app_header = {                              \
        APP_MAGIC, APP_ABI_VERSION, (unsigned int)_start,                \
        (unsigned int)__image_size, (unsigned int)__memory_end,          \
        name, icon, (megabytes) * 1024u * 1024u, { 0, 0 }                \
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

static inline void line(int x1, int y1, int x2, int y2, int width, u32 rgb, int alpha)
{ syscall5(SYS_LINE, XY(x1, y1), XY(x2, y2), width, argb(rgb, alpha), 0); }

/* Timer events (EVENT_APP_TIMER) every `t` ticks; 0 turns them off. */
static inline void set_timer(int t) { syscall5(SYS_TIMER, t, 0, 0, 0, 0); }

/* Sound through the PC speaker. */
/* Up to 4 voices play at once (voice 0..3), e.g. melody + bass. */
static inline void sound_play(int voice, const struct app_note *n, int count) { syscall5(SYS_SOUND_PLAY, (u32)n, count, voice, 0, 0); }
static inline void sound_stop(int voice) { syscall5(SYS_SOUND_PLAY, 0, 0, voice, 0, 0); }
static inline int sound_status(int voice) { return syscall5(SYS_SOUND_STATUS, voice, 0, 0, 0, 0); }

/* Pictures (the wallpaper collection). */
static inline int image_count(void) { return syscall5(SYS_IMAGE_COUNT, 0, 0, 0, 0, 0); }
static inline void image_name(int i, char *buf, int size) { syscall5(SYS_IMAGE_NAME, i, (u32)buf, size, 0, 0); }
static inline void image_draw(int i, int x, int y, int w, int h, int quick)
{ syscall5(SYS_IMAGE_DRAW, i, XY(x, y), XY(w, h), quick, 0); }
static inline u32 image_size(int i) { return (u32)syscall5(SYS_IMAGE_SIZE, i, 0, 0, 0, 0); }
static inline int set_wallpaper(int i) { return syscall5(SYS_SET_WALLPAPER, i, 0, 0, 0, 0); }
static inline int current_wallpaper(void) { return syscall5(SYS_WALLPAPER, 0, 0, 0, 0, 0); }

/* Files, by full path ("/Documents/notes.txt"). */
static inline int file_read(const char *path, void *buf, int size) { return syscall5(SYS_FILE_READ, (u32)path, (u32)buf, size, 0, 0); }
static inline int file_write(const char *path, const void *data, int size) { return syscall5(SYS_FILE_WRITE, (u32)path, (u32)data, size, 0, 0); }
static inline int file_info(const char *path) { return syscall5(SYS_FILE_INFO, (u32)path, 0, 0, 0, 0); }
static inline int file_list(const char *folder, int n, char name[64]) { return syscall5(SYS_FILE_LIST, (u32)folder, n, (u32)name, 0, 0); }

/* The internet (http:// pages). A fetch runs in the background; the app
   gets EVENT_APP_NET (key = id) when it's finished. */
static inline int net_fetch(const char *url) { return syscall5(SYS_NET_FETCH, (u32)url, 0, 0, 0, 0); }
/* Pictures from files (apps/lib/image.c): PNG, JPEG, GIF and BMP. */
enum { PIC_UNKNOWN, PIC_PNG, PIC_JPEG, PIC_GIF, PIC_BMP, PIC_WEBP, PIC_SVG };
struct pic { int w, h; u32 *pixels; };     /* 0xAARRGGBB */
int pic_kind(const unsigned char *data, u32 length);
/* Decode a picture file; bigger than max_w x max_h (0 = any) is shrunk to fit. 1 = ok. */
int pic_decode(const void *file, u32 length, struct pic *out, int max_w, int max_h);
int pic_info(const void *file, u32 length, int *w, int *h);
int pic_load(const char *path, struct pic *out, int max_w, int max_h);   /* from a file */
int pic_name(const char *name);         /* .png .jpg .jpeg .gif .bmp? */

/* Memory: a stack. mem_mark() remembers where it is; mem_release(mark) frees everything since. */
void *mem_alloc(u32 bytes);
u32 mem_mark(void);
void mem_release(u32 mark);
u32 mem_free(void);

/* Memory the app has, and pictures (0xAARRGGBB pixels, sw x sh) drawn scaled into a box. */
static inline u32 memory_size(void) { return (u32)syscall5(SYS_MEMORY, 0, 0, 0, 0, 0); }
static inline void picture(const u32 *pixels, int sw, int sh, int x, int y, int w, int h)
{ syscall5(SYS_PICTURE, (u32)pixels, XY(x, y), XY(w, h), XY(sw, sh), 0); }

/* https: 1 = the site is who it says (reason: the authority that vouched for it),
   0 = couldn't be confirmed (reason: why), -1 = not https */
static inline int cookie_get(const char *url, char *out, int size)
{ return syscall5(SYS_COOKIE_GET, (u32)url, (u32)out, size, 0, 0); }
static inline int cookie_set(const char *url, const char *line)
{ return syscall5(SYS_COOKIE_SET, (u32)url, (u32)line, 0, 0, 0); }
static inline int net_security(int id, char *reason, int size)
{ return syscall5(SYS_NET_SECURITY, id, (u32)reason, size, 0, 0); }
static inline int net_allow(const char *host)
{ return syscall5(SYS_NET_ALLOW, (u32)host, 0, 0, 0, 0); }

/* A system sound: "notification", "error", "button_click", "app_open" ... */
static inline int system_sound(const char *name) { return syscall5(SYS_SYSTEM_SOUND, (u32)name, 0, 0, 0, 0); }

/* Send a form (POST): data is name=value&name2=value2 */
static inline int net_post(const char *url, const char *data) { return syscall5(SYS_NET_FETCH, (u32)url, (u32)data, 0, 0, 0); }
static inline int net_result(int id, struct app_fetch_info *info, char *buf, int size)
{ return syscall5(SYS_NET_RESULT, id, (u32)info, (u32)buf, size, 0); }
static inline void net_info(struct app_net_info *info) { syscall5(SYS_NET_INFO, (u32)info, 0, 0, 0, 0); }

/* The clipboard, shared with every app. */
static inline void clipboard_set(const char *text, int length) { syscall5(SYS_CLIPBOARD_SET, (u32)text, length, 0, 0, 0); }
static inline int clipboard_get(char *buf, int size) { return syscall5(SYS_CLIPBOARD_GET, (u32)buf, size, 0, 0, 0); }

/* What the app was opened with (a file path), "" if nothing. */
static inline int get_arg(char *buf, int size) { return syscall5(SYS_GET_ARG, (u32)buf, size, 0, 0, 0); }
static inline int file_delete(const char *path) { return syscall5(SYS_FILE_DELETE, (u32)path, 0, 0, 0, 0); }
static inline int folder_create(const char *path) { return syscall5(SYS_FOLDER_CREATE, (u32)path, 0, 0, 0, 0); }
/* Open a file in the app made for it (like double-clicking it in Files). */
static inline int open_file(const char *path) { return syscall5(SYS_OPEN, (u32)path, 0, 0, 0, 0); }

/* 4.9: a window the desktop can resize and snap. It sends EVENT_APP_RESIZE
   (x = width, y = height); call window() with that size and redraw. */
static inline void window_resizable(int min_w, int min_h) { syscall5(SYS_WINDOW_RESIZABLE, min_w, min_h, 0, 0, 0); }
static inline int file_read_at(const char *path, void *buf, int size, u32 offset)
{ return syscall5(SYS_FILE_READ_AT, (u32)path, (u32)buf, size, offset, 0); }
static inline int run_app(const char *name) { return syscall5(SYS_RUN_APP, (u32)name, 0, 0, 0, 0); }
static inline int file_move(const char *path, const char *folder) { return syscall5(SYS_FILE_MOVE, (u32)path, (u32)folder, 0, 0, 0); }
/* Music: 16-bit samples (mono or stereo L,R), up to 32768 frames a call.
   1 = queued, 0 = no room yet (try again in a moment), -1 = no sound card. */
static inline int audio_play(const short *samples, int frames, int rate, int channels)
{ return syscall5(SYS_AUDIO_PLAY, (u32)samples, frames, (u32)rate | ((u32)channels << 24), 0, 0); }
static inline int audio_left(void) { return syscall5(SYS_AUDIO_STATUS, 0, 0, 0, 0, 0); }   /* frames still to play (at 44100) */
static inline void audio_stop(void) { syscall5(SYS_AUDIO_STOP, 0, 0, 0, 0, 0); }

/* ---------- helpers (matrix.c) ---------- */

void text_centered(int cx, int y, const char *s, u32 rgb, int font);
void text_right(int right_x, int y, const char *s, u32 rgb, int font);
u32 mix(u32 a, u32 b, int t);           /* t = 0 -> a, 255 -> b */

int str_len(const char *s);
int str_eq(const char *a, const char *b);
void str_number(char *out, int value);              /* "-12" */
void str_two(char *out, int value);                 /* "07" (0..99) */
int sin1000(int step60);                            /* sin(step * 6 deg) * 1000 */
int cos1000(int step60);
void button(int x, int y, int w, int h, const char *label, u32 fill, u32 ink, int hover);
int inside(int px, int py, int x, int y, int w, int h);
void str_copy(char *dst, const char *src, int max);
void str_append(char *dst, const char *src, int max);

/* 128-bit helpers, so apps can do exact maths without libraries. */
u64 mul_div_u64(u64 a, u64 b, u64 d, int *overflow);   /* a * b / d, rounded */

/* ---------- multi-line text editing (lib/textedit.c) ---------- */

struct textedit
{
    char *text;
    int length, max;
    int cursor, anchor;         /* the selection is between these */
    int scroll;                 /* first line shown */
    int readonly, changed, selecting;
    int *line_start, lines, laid_w;
    int x, y, w, h;             /* where it was last drawn */
    int want_x;
};

/* text needs max + 1 bytes, line_start max + 2 ints. */
void te_init(struct textedit *e, char *text, int max, int *line_start);
void te_set(struct textedit *e, const char *text, int length);
void te_draw(struct textedit *e, int x, int y, int w, int h, int focused, const struct app_theme *t);
int te_key(struct textedit *e, int key);         /* 1 if the text changed */
void te_press(struct textedit *e, int mx, int my);
void te_drag(struct textedit *e, int mx, int my);
void te_release(struct textedit *e);
void te_wheel(struct textedit *e, int wheel);

#endif
