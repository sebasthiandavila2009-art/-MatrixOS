/*
 * MatrixOS shared kernel header
 *
 * One place for port I/O helpers and every function the kernel's
 * modules call in each other.
 */
#ifndef MATRIXOS_H
#define MATRIXOS_H

#define SCREEN_WIDTH  320
#define SCREEN_HEIGHT 200

/* EGA colours (palette 0..15, set by the BIOS). */
#define BLACK      0
#define BLUE       1
#define RED        4
#define LIGHT_GRAY 7
#define GRAY       8
#define LIGHT_BLUE 9
#define GREEN      10   /* bright green, used for terminal text */
#define LIGHT_RED  12
#define WHITE      15

/* Custom palette ramps programmed by graphics_init(). */
#define GRAY_BASE  16   /* 16..31: black -> white            */
#define NIGHT_BASE 32   /* 32..47: deep navy -> MatrixOS blue */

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
    unsigned int edi, esi, ebp, esp_dummy, ebx, edx, ecx, eax;
    unsigned int int_no, err_code;
    unsigned int eip, cs, eflags;
};

typedef void (*irq_handler_t)(void);

void interrupts_init(void);
void irq_install_handler(int irq, irq_handler_t handler);

/* ---------- timer (timer.c) ---------- */

#define TIMER_HZ 100

void timer_init(void);
unsigned int timer_ticks(void);
void timer_sleep(unsigned int ticks);

/* ---------- real-time clock (rtc.c) ---------- */

void rtc_read(int *hour, int *minute, int *second);

/* ---------- memory (memory.c) ---------- */

void memory_init(void);
void *kmalloc(unsigned int size);
void *kzalloc(unsigned int size);
void kfree(void *pointer);
unsigned int memory_total_kb(void);
void memory_heap_stats(unsigned int *used, unsigned int *free_bytes);
int memory_a20_enabled(void);

/* ---------- disk (drivers/ata.c) ---------- */

int ata_init(void);
int ata_present(void);
unsigned int ata_sector_count(void);
int ata_read(unsigned int lba, unsigned int count, void *buffer);
int ata_write(unsigned int lba, unsigned int count, const void *buffer);

/* ---------- graphics (drivers/graphics.c) ---------- */

void graphics_init(void);
void graphics_put_pixel(int x, int y, unsigned char color);
void graphics_clear(unsigned char color);
void graphics_rectangle(int x, int y, int width, int height, unsigned char color);
void graphics_image(int x, int y, int width, int height, const unsigned char *pixels);
void graphics_present(void);
void graphics_logo_brightness(int percent);

void cursor_show(int x, int y);
void cursor_hide(void);

/* ---------- input (drivers/keyboard.c, drivers/mouse.c) ---------- */

void keyboard_init(void);
char keyboard_get_char(void);

void mouse_init(void);
int mouse_get_packet(int *dx, int *dy, unsigned char *buttons);

/* ---------- filesystem (kernel/matrixfs.c) ---------- */

void matrixfs_init(void);
int matrixfs_list(const char *parent, int *results, int max_results);
int matrixfs_is_directory(int index);
const char *matrixfs_name(int index);
const char *matrixfs_parent(int index);
const char *matrixfs_read(int index);
int matrixfs_find(const char *parent, const char *name);
int matrixfs_create_file(const char *parent, const char *name, const char *data);
int matrixfs_create_directory(const char *parent, const char *name);
int matrixfs_delete(int index);
int matrixfs_rename(int index, const char *new_name);
int matrixfs_write(int index, const char *data);
int matrixfs_size(int index);
int matrixfs_disk_status(void);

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
void account_add_entropy(unsigned int value);

/* ---------- kernel.c ---------- */

void kernel_panic(const char *message, unsigned int code);

#endif
