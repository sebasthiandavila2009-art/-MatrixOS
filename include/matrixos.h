/*
 * MatrixOS shared kernel header
 *
 * One place for port I/O helpers and every function the kernel's
 * modules call in each other.
 */
#ifndef MATRIXOS_H
#define MATRIXOS_H

#include "matrix_abi.h"

/* Colours are 0xRRGGBB. */
typedef unsigned int color_t;

#define RGB(r, g, b) (((r) << 16) | ((g) << 8) | (b))

#define BLACK       0x000000
#define WHITE       0xFFFFFF
#define DANGER      0xFF5A6A
#define SUCCESS     0x4ADE80
#define WARNING     0xFBBF24

/*
 * The theme: every colour the interface uses, set by theme_apply()
 * from the Appearance settings (Blue / Dark / Light mode and the
 * accent colour). Drawing code uses these instead of fixed colours so
 * the whole system changes together.
 */
struct theme
{
    int light;                      /* 1 = light mode (dark text)    */
    color_t accent, glow;           /* highlights                    */
    color_t text, text_dim, text_faint;
    color_t panel;  int panel_alpha;    /* glass widgets, sidebar     */
    color_t window;                     /* window and card background */
    color_t edge;   int edge_alpha;     /* panel borders              */
    color_t field;                      /* text box background        */
    color_t hover;                      /* hover overlay colour       */
    color_t title_top, title_bottom;    /* window title bar gradient  */
    color_t divider;
    color_t dock;   int dock_alpha;
    color_t shadow; int shadow_alpha;
};

extern struct theme theme;

#define ACCENT      theme.accent
#define ACCENT_GLOW theme.glow
#define TEXT        theme.text
#define TEXT_DIM    theme.text_dim
#define TEXT_FAINT  theme.text_faint
#define GLASS       theme.panel
#define GLASS_EDGE  theme.edge

/* ---------- port I/O ---------- */

static inline unsigned char inb(unsigned short port)
{
    unsigned char value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void outb(unsigned short port, unsigned char value)
{
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline unsigned short inw(unsigned short port)
{
    unsigned short value;
    __asm__ volatile ("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void outw(unsigned short port, unsigned short value)
{
    __asm__ volatile ("outw %0, %1" : : "a"(value), "Nd"(port));
}

static inline unsigned int inl(unsigned short port)
{
    unsigned int value;
    __asm__ volatile ("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void outl(unsigned short port, unsigned int value)
{
    __asm__ volatile ("outl %0, %1" : : "a"(value), "Nd"(port));
}

static inline void io_wait(void)
{
    outb(0x80, 0);  /* unused port: gives old hardware time to settle */
}

static inline void cpu_idle(void)
{
    /* Enable interrupts and sleep until the next one arrives. */
    __asm__ volatile ("sti; hlt");
}

/* ---------- interrupts (idt.c) ---------- */

struct interrupt_frame
{
    unsigned int es, ds;
    unsigned int edi, esi, ebp, esp_dummy, ebx, edx, ecx, eax;
    unsigned int int_no, err_code;
    unsigned int eip, cs, eflags;
    unsigned int user_esp, user_ss;     /* only when coming from an app */
};

#define SYSCALL_VECTOR 0x30

typedef void (*irq_handler_t)(void);

void interrupts_init(void);
void irq_install_handler(int irq, irq_handler_t handler);
void irq_unmask(int irq);

/* ---------- PCI (pci.c) ---------- */

unsigned int pci_read(int bus, int dev, int fn, int offset);
void pci_write(int bus, int dev, int fn, int offset, unsigned int value);
int pci_find(unsigned short vendor, unsigned short device, int *bus, int *dev, int *fn);

/* ---------- network (drivers/e1000.c, net.c) ---------- */

void power_off(void);                          /* ACPI shut down (drivers/power.c) */
void power_restart(void);
void serial_init(void);                         /* COM1 log (drivers/serial.c) */
void serial_write(const char *text);

/* gzip / deflate (kernel/inflate.c): -> new buffer, its length or -1 */
int inflate_any(const unsigned char *in, int length, unsigned char **out, int limit);

/* Website cookies (kernel/cookies.c) */
void cookies_set(const char *host, const char *path, int secure, const char *line, int from_script);
int cookies_header(const char *host, const char *path, int secure, int for_script, char *out, int max);
void cookies_tick(void);
void cookies_clear(void);
int cookies_count(void);
int cookies_for_url(const char *url, char *out, int max);     /* document.cookie */
void cookies_set_for_url(const char *url, const char *line);

int nic_init(void);
int nic_present(void);
const char *nic_name(void);
void nic_mac(unsigned char out[6]);
int nic_link_up(void);
void nic_debug(unsigned int out[10]);
int net_dhcp_state(int *tries);
int nic_send(const void *frame, int length);
int nic_receive(void *buf, int max);            /* length, 0 = none, -1 = skipped */

void net_init(void);
void net_poll(void);                            /* call often */
void net_info(struct app_net_info *out);
int net_ping(unsigned int ip);                  /* ticks, or -1 (waits up to 2s) */
int net_resolve(const char *name, unsigned int *ip);
int net_fetch(const char *url, const char *post, int owner); /* post = form data or 0; owner = pid + 1 */
int net_fetch_security(int id, char *reason, int max);
void net_allow_site(const char *host);
int net_fetch_result(int id, struct app_fetch_info *info, char *buf, int max);
void net_fetch_cancel(int owner);
int net_fetch_busy(void);                       /* an app is fetching */

/* ---------- sound (drivers/sound.c) ---------- */

#define SOUND_VOICES 4

void sound_init(void);
const char *sound_device(void);             /* "Sound Blaster 16", "PC speaker" */
int sound_play(int voice, const struct app_note *notes, int count, int owner);
void sound_stop_owner(int owner);           /* an app closed */
int sound_status(int voice);                /* note index playing, -1 = none */
void sound_tick(void);                      /* timer: 100 times a second */
void sound_chime(int which);                /* SOUND_* system sounds */
int sound_effect(const char *name);
int sound_stream(const short *samples, int count, int rate, int channels, int owner); /* queue PCM -> 1 */
int sound_stream_left(int owner);           /* samples still queued (per channel) */
void sound_stream_stop(int owner);
unsigned int png_encode(const unsigned int *pixels, int w, int h, unsigned char **out);   /* png.c */         /* a recorded system sound, e.g. "app_open" */
enum { SOUND_STARTUP, SOUND_ALARM, SOUND_TEST };

/* ---------- CPU: GDT, TSS, paging (cpu.c) ---------- */

#define KERNEL_CS 0x08
#define KERNEL_DS 0x10
#define USER_DS   0x1B
#define USER_CS   0x2B

struct tss
{
    unsigned int prev, esp0, ss0, esp1, ss1, esp2, ss2;
    unsigned int cr3, eip, eflags, eax, ecx, edx, ebx, esp, ebp, esi, edi;
    unsigned int es, cs, ss, ds, fs, gs, ldt;
    unsigned short trap, iomap_base;
} __attribute__((packed));

void cpu_init(void);
void paging_init(void);
void paging_map_app(unsigned int physical, unsigned int size);

/* ---------- apps / processes (proc.c) ---------- */

#define MAX_PROCS 6
#define MAX_APPS  8

struct kernel_context { unsigned int ebx, esi, edi, ebp, esp, eip; };

int app_count(void);
const char *app_name(int index);
int app_icon(int index);
void apps_init(void);                       /* finds the apps on disk */
void fpu_init(void);                        /* the x87 maths unit, for apps */
void proc_fpu_trap(void);
int proc_launch(int app_index);             /* -> pid, or -1 */
int proc_launch_arg(int app_index, const char *arg);
int app_find(const char *name);             /* installed app by name, -1 if none */
int open_path(const char *path);            /* open a file in its app (files.c): 0 = done */
const char *app_for_file(const char *name); /* "Web", "Photos", "Notes" or 0 */
int proc_for_app(int app_index);            /* running pid, or -1 */
void proc_kill(int pid);
int proc_alive(int pid);
void proc_send_event(int pid, const struct app_event *e);
void proc_run_ready(void);                  /* run apps that have work */
int proc_window(int pid, int *w, int *h, const char **title, const unsigned int **pixels);
int proc_take_dirty(void);                  /* 1 if an app redrew */
unsigned int proc_take_dirty_mask(void);    /* which apps redrew (bit = pid) */
void proc_broadcast_redraw(void);
const char *proc_last_crash(void);          /* message to show, or 0 */
void syscall_dispatch(struct interrupt_frame *f);
void proc_fault(struct interrupt_frame *f);
void proc_timer(struct interrupt_frame *f);
int proc_app(int pid);                      /* installed app index of a pid */
int proc_resizable(int pid, int *min_w, int *min_h);
void proc_resize(int pid, int w, int h);       /* asks the app to resize (EVENT_APP_RESIZE) */

/* ---------- timer (timer.c) ---------- */

#define TIMER_HZ 100

void timer_init(void);
unsigned int timer_ticks(void);
unsigned int timer_ms(void);           /* milliseconds since boot (1000 interrupts a second) */
void timer_sleep(unsigned int ticks);

/* ---------- real-time clock (rtc.c) ---------- */

void rtc_read(int *hour, int *minute, int *second);
void rtc_read_date(int *year, int *month, int *day);
int day_of_week(int year, int month, int day);       /* 0 = Sunday */
int days_in_month(int year, int month);

/* ---------- memory (memory.c) ---------- */

void memory_init(void);
void *kmalloc(unsigned int size);
void *kzalloc(unsigned int size);
void *kmalloc_aligned(unsigned int size, unsigned int align, void **raw);
void kfree(void *pointer);
unsigned int memory_total_kb(void);
void memory_heap_stats(unsigned int *used, unsigned int *free_bytes);
int memory_a20_enabled(void);

/* ---------- disk (drivers/ata.c) ---------- */

int ata_init(void);
int ata_present(void);
unsigned int ata_sector_count(void);
int ata_through_bios(void);                 /* a USB stick, through the BIOS */
int ata_read(unsigned int lba, unsigned int count, void *buffer);
int ata_write(unsigned int lba, unsigned int count, const void *buffer);

/* ---------- graphics (drivers/graphics.c) ---------- */

struct glyph
{
    unsigned char w, h;
    signed char xoff, yoff;
    unsigned char advance;
    unsigned int offset;
};

struct font
{
    int height;
    int ascent;
    const struct glyph *glyphs;     /* characters 32..130 (127+ = symbols) */
    const unsigned char *data;      /* 8-bit coverage */
};

struct image                        /* full colour, 0xAARRGGBB */
{
    int w, h;
    const unsigned int *px;
};

struct mask                         /* one colour, 8-bit alpha */
{
    int w, h;
    const unsigned char *a;
};

extern int screen_width;
extern int screen_height;

int graphics_init(void);
const char *graphics_driver(void);          /* "Bochs/QEMU display" or "VESA" */
int graphics_can_change_mode(void);
int graphics_set_mode(int w, int h);        /* 1 = done; everything resizes */
int graphics_mode_count(void);              /* resolutions Settings offers */
void graphics_mode(int index, int *w, int *h);
void graphics_apply_saved_mode(void);       /* at boot, from SET_RESOLUTION */
void desktop_screen_changed(void);          /* re-layout after a mode change */
void wallpaper_resize(void);
void webpages_install(void);
int wallpaper_draw(int index, int x, int y, int w, int h, int quick);
int wallpaper_size(int index, int *w, int *h);
void gfx_line(int x1, int y1, int x2, int y2, int width, color_t c, int alpha);
void gfx_scale(int x, int y, int w, int h, const unsigned int *src, int sw, int sh);
void gfx_picture(int x, int y, int w, int h, const unsigned int *src, int sw, int sh);   /* with alpha */
unsigned int *gfx_backbuffer(void);
void gfx_target(unsigned int *buffer, int w, int h);    /* draw into a surface */
void gfx_target_screen(void);
void gfx_blit(int x, int y, int w, int h, const unsigned int *pixels);
void gfx_blit_rounded(int x, int y, int w, int h, const unsigned int *pixels, int r);
void gfx_target_at(unsigned int *buffer, int w, int h, int x, int y);   /* a picture standing for part of the screen */
void gfx_set_clip(int x, int y, int w, int h);
void gfx_reset_clip(void);
color_t gfx_mix(color_t a, color_t b, int t);

void gfx_fill(int x, int y, int w, int h, color_t c);
void gfx_blend(int x, int y, int w, int h, color_t c, int alpha);
void gfx_gradient_v(int x, int y, int w, int h, color_t top, color_t bottom, int alpha);
void gfx_round_rect(int x, int y, int w, int h, int r, color_t c, int alpha);
void gfx_round_outline(int x, int y, int w, int h, int r, color_t c, int alpha);
void gfx_circle(int cx, int cy, int r, color_t c, int alpha);
void gfx_image(int x, int y, const struct image *img);
void gfx_image_alpha(int x, int y, const struct image *img, int alpha);
void gfx_image_tint(int x, int y, const struct image *img, color_t c);
void gfx_round_gradient(int x, int y, int w, int h, int r, color_t top, color_t bottom, int alpha);
void gfx_mask(int x, int y, const struct mask *m, color_t c, int alpha);
void gfx_copy_screen(const unsigned int *pixels);
void gfx_pixels(int x, int y, int w, int h, const unsigned int *pixels);

int gfx_text(const struct font *f, int x, int y, const char *text, color_t c);
int gfx_text_spaced(const struct font *f, int x, int y, const char *text, color_t c, int spacing);
int gfx_text_width(const struct font *f, const char *text);
int gfx_text_width_spaced(const struct font *f, const char *text, int spacing);
void gfx_text_centered(const struct font *f, int center_x, int y, const char *text, color_t c, int spacing);

void graphics_present(void);
void graphics_present_rect(int x, int y, int w, int h);     /* just this part of the screen */
void gfx_set_base_clip(int x, int y, int w, int h);         /* screen drawing stays inside this */
void gfx_clear_base_clip(void);
int gfx_visible(int x, int y, int w, int h);                /* any of it inside the clip? */
void gfx_restore(const unsigned int *full);                 /* copy the clipped part of a full-screen picture */
void cursor_show(int x, int y);
void cursor_hide(void);

#define MATRIX_VERSION "5.0"
#define MATRIX_BUILD   "2026.12.08"

/* Fonts (kernel/fonts.c) and artwork (kernel/icons.c), generated by tools/. */
extern const struct font font_ui, font_ui_bold, font_small, font_title,
                         font_clock, font_mono, font_brand, font_brand_large,
                         font_display;
extern const struct image logo_huge, logo_card, logo_medium, logo_small, logo_tiny;
extern const struct image icon_folder, icon_folder_small, icon_file_small,
                          art_folder, art_calculator, art_calculator_small, logo_tile,
                          art_clock, art_clock_small, art_photos, art_photos_small,
                          art_music, art_music_small, art_web, art_web_small,
                          art_notes, art_notes_small;
extern const struct mask glyph_home, glyph_folder, glyph_terminal, glyph_gear,
                         glyph_power, glyph_search, glyph_left, glyph_right,
                         glyph_close, glyph_check, glyph_gear_big;

/* App icons (kernel/appicons.c): a tile that follows the mode + art. */
enum { ICON_HUB, ICON_FILES, ICON_TERMINAL, ICON_SETTINGS, ICON_CALCULATOR, ICON_GENERIC,
       ICON_CLOCK, ICON_PHOTOS, ICON_MUSIC, ICON_WEB, ICON_NOTES, ICON_SNAKE, ICON_VIDEOS,
       ICON_MAIL, ICON_CALENDAR, ICON_MCLOUD, ICON_TRASH };

void draw_app_icon(int kind, int x, int y, int size);
int pack_picture(const char *name, struct image *out);   /* a picture from /System/Icons.pack */
int icon_for_app(int app_index);           /* installed app -> ICON_* */
const struct image *app_small_art(int app_icon_id);   /* APP_ICON_* -> 22px picture */
void draw_app_small(int app_icon_id, int x, int y);   /* the 22px picture, drawn */

/* ---------- wallpapers (kernel/wallpaper.c) ---------- */

#define WALLPAPER_THUMB_W 160
#define WALLPAPER_THUMB_H 90

int wallpaper_count(void);
const char *wallpaper_name(int index);
int wallpaper_current(void);
int wallpaper_set(int index);                 /* loads it and saves the choice */
const unsigned int *wallpaper_pixels(void);   /* screen-sized */
const unsigned int *wallpaper_thumbnail(int index);
void wallpaper_init(void);

/* ---------- settings (kernel/settings.c) and theme (kernel/theme.c) ---------- */

enum setting_id
{
    SET_WALLPAPER,      /* index into the wallpaper pack         */
    SET_MODE,           /* 0 Blue, 1 Dark, 2 Light               */
    SET_ACCENT,         /* 0 follows wallpaper, 1.. ACCENT_COUNT */
    SET_CLOCK_24H,      /* 0 = 12-hour, 1 = 24-hour              */
    SET_SECONDS,        /* show seconds                          */
    SET_SHOW_DATE,      /* date in the top bar                   */
    SET_MOUSE_SPEED,    /* 0 slow, 1 normal, 2 fast              */
    SET_SCROLL_SPEED,   /* 0 slow, 1 normal, 2 fast              */
    SET_AVATAR,         /* 0 = accent colour, 1.. = preset       */
    SET_RESOLUTION,     /* index into the resolution list        */
    SET_VOLUME,         /* 0..10                                  */
    SET_SOUNDS,         /* system sounds (startup chime) on       */
    SET_WIDGETS,        /* home-screen widgets shown (WIDGET_* bits) */
    SET_COUNT
};

enum { MODE_BLUE, MODE_DARK, MODE_LIGHT };

#define ACCENT_COUNT 7      /* presets after "auto" */

void settings_load(void);

/* The weather widget's place and units (desktop.c), for Settings. */
const char *weather_place(void);
int weather_celsius(void);
void weather_set_celsius(int on);
void weather_search(const char *place);
void weather_locate(void);
int weather_search_status(void);
int weather_result_count(void);
const char *weather_result_name(int i);
const char *weather_result_detail(int i);
void weather_choose(int i);
int settings_get(int id);
void settings_set(int id, int value);       /* saves and applies */

void theme_apply(void);
extern int theme_version;                   /* changes on every theme_apply */
const char *accent_name(int index);         /* 0 = "Auto" */
color_t accent_color(int index);            /* 0 = from the wallpaper */
color_t avatar_color(void);
void wallpaper_accent(color_t *accent, color_t *glow);

/* "11:24 PM" / "23:24" / with seconds, following the settings. */
void format_clock(char *out, int hour, int minute, int second);

/* ---------- input (drivers/keyboard.c, drivers/mouse.c) ---------- */

void keyboard_init(void);
char keyboard_get_char(void);
void keyboard_watch(void);                      /* wake a silent keyboard again */
void keyboard_wake(void);                       /* end of boot: keyboard, send keys */
void keyboard_debug(char *out, int max);        /* numbers for finding keyboard trouble */
void mouse_take_byte(unsigned char value);      /* a mouse byte found by the keyboard driver */
void keyboard_take_byte(unsigned char value);   /* a key byte found by the mouse driver */

void mouse_init(void);
int mouse_get_packet(int *dx, int *dy, int *dz, unsigned char *buttons);

/* ---------- filesystem (kernel/matrixfs.c) ---------- */

/* Files and folders are numbered; 0 is the top folder ("/"). */
#define FS_ROOT     0
#define FS_NAME_MAX 64

void matrixfs_init(void);
int matrixfs_list(int dir, int *results, int max_results);
int matrixfs_find(int dir, const char *name);
int matrixfs_resolve(int start, const char *path);   /* "a/b", "/x", ".." */
int matrixfs_is_directory(int index);
int matrixfs_is_protected(int index);
const char *matrixfs_name(int index);
int matrixfs_parent(int index);
void matrixfs_path(int index, char *out, int max);
const char *matrixfs_read(int index);                /* text, NUL-terminated */
int matrixfs_size(int index);
int matrixfs_read_at(int index, unsigned int offset, void *buf, unsigned int max);   /* -> bytes */
int matrixfs_create_file(int dir, const char *name, const char *data);
int matrixfs_create_directory(int dir, const char *name);
int matrixfs_delete(int index);                      /* folders: with contents */
int matrixfs_rename(int index, const char *new_name);
int matrixfs_move(int index, int folder);            /* into another folder -> 1 */
int matrixfs_write(int index, const char *data);
int matrixfs_write_bytes(int index, const void *data, unsigned int size);
int matrixfs_disk_status(void);
void matrixfs_stats(int *used, int *max_entries, unsigned int *bytes_used, unsigned int *bytes_total);

/* ---------- SHA-256 (sha256.c) ---------- */

struct sha256_context
{
    unsigned int state[8];
    unsigned long long length;
    unsigned char buffer[64];
    unsigned int buffered;
};

void sha256_init(struct sha256_context *ctx);
void sha256_update(struct sha256_context *ctx, const void *data, unsigned int size);
void sha256_final(struct sha256_context *ctx, unsigned char digest[32]);

/* ---------- user account (account.c) ---------- */

#define ACCOUNT_NAME_MAX     12
#define ACCOUNT_PASSWORD_MAX 24

int account_persistent(void);
int account_load(void);
int account_exists(void);
const char *account_username(void);
int account_create(const char *username, const char *password);
int account_check_password(const char *password);
int account_rename(const char *username);
int account_change_password(const char *current, const char *new_password);
void account_add_entropy(unsigned int value);

/* ---------- kernel.c ---------- */

void kernel_panic(const char *message, unsigned int code);

#endif
