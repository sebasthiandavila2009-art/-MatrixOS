/*
 * MatrixOS apps (processes) and system calls
 *
 * Apps are separate programs stored on the disk in "app slots". Each
 * one runs in ring 3 (the CPU's user mode) inside its own 4MB of
 * memory, mapped at APP_BASE only while that app runs (see cpu.c), so
 * it can't read or damage the kernel or other apps.
 *
 * Apps are event driven: an app runs until it asks for its next event
 * (SYS_WAIT_EVENT). Then the kernel saves where it was and goes back to
 * the desktop; when something happens in the app's window, the kernel
 * hands the app the event and lets it run again.
 *
 * If an app crashes (CPU exception) or runs for too long without
 * waiting, only that app is closed and a message says why.
 */
#include "../include/ui.h"

#define APP_SLOT_SECTOR  13312      /* app slots on the disk (after the wallpapers) */
#define APP_SLOT_SECTORS 256        /* 128KB per app                  */
#define APP_SLOTS        8
#define QUEUE_SIZE       32
#define MAX_RUN_TICKS    (TIMER_HZ * 3)      /* "not responding" limit */
#define MAX_WINDOW_W     1920
#define MAX_WINDOW_H     1080

enum { PROC_FREE, PROC_READY, PROC_WAITING, PROC_RUNNING };

struct app_entry
{
    char name[24];
    int slot;                   /* >= 0: a disk slot; < 0: -1 - the file (/System/Apps) */
    int icon;
};

struct proc
{
    int state;
    int app;
    char name[24];
    void *memory_raw;               /* what kmalloc returned           */
    unsigned int memory;            /* 4MB-aligned physical address    */
    unsigned int size;              /* bytes of memory (4MB steps)     */
    struct interrupt_frame frame;   /* registers while not running     */
    unsigned int wait_ptr;          /* where to put the next event     */

    struct app_event queue[QUEUE_SIZE];
    int queue_head, queue_tail;

    int window_w, window_h;
    int resizable, min_w, min_h;    /* SYS_WINDOW_RESIZABLE */
    char title[32];
    unsigned int *surface;          /* window contents (kernel memory) */
    int dirty;

    unsigned int timer_interval;    /* SYS_TIMER, in ticks (0 = off)   */
    unsigned int timer_next;

    char arg[256];                  /* what it was opened with (a file) */

    unsigned char fpu[108];         /* its maths unit (x87) registers, FNSAVE */
    int fpu_used;
};

static struct app_entry apps[MAX_APPS];
static int installed = 0;

static struct proc procs[MAX_PROCS];
static int current = -1;                    /* pid running right now */
static struct kernel_context kernel_ctx;
static unsigned int run_started;
static int any_dirty = 0;
static unsigned int dirty_mask = 0;      /* which apps redrew (bit = pid) */
static char crash_message[80];
static int crash_pending = 0;

extern int app_enter(struct interrupt_frame *f, struct kernel_context *k);
extern void app_leave(struct kernel_context *k, int value) __attribute__((noreturn));

enum { LEAVE_WAITING = 1, LEAVE_EXITED, LEAVE_CRASHED, LEAVE_TIMEOUT };


/* ========================================
   Finding apps on the disk
   ======================================== */

/* Is this header something we can run? */
static int header_ok(const struct app_header *h, unsigned int max_image)
{
    unsigned int memory = h->memory > APP_SIZE ? h->memory : APP_SIZE;

    if (memory > APP_SIZE_MAX)
        memory = APP_SIZE_MAX;
    return h->magic == APP_MAGIC && h->version == APP_ABI_VERSION &&
           h->image_size >= sizeof(struct app_header) && h->image_size <= max_image &&
           h->image_size <= memory - 0x10000 &&
           h->memory_end > APP_BASE && h->memory_end <= APP_BASE + memory - 0x10000;
}

static int app_named(const char *name)
{
    for (int i = 0; i < installed; i++)
    {
        int k = 0;
        while (k < 23 && apps[i].name[k] == name[k] && name[k])
            k++;
        if (k == 23 || apps[i].name[k] == name[k])
            return i;
    }
    return -1;
}

static void add_app(const struct app_header *h, int slot)
{
    int i = app_named(h->name);

    if (i < 0)
    {
        if (installed >= MAX_APPS)
            return;
        i = installed++;
    }
    else if (slot >= 0)
        return;                 /* two slots with one name: the first */

    for (int k = 0; k < 23; k++)
        apps[i].name[k] = h->name[k];
    apps[i].name[23] = 0;
    apps[i].slot = slot;
    apps[i].icon = (int)h->icon;
}

/* Apps kept as files: /System/Apps/NAME.app, any size (MatrixOS 2.0). */
static void apps_from_files(void)
{
    int system = matrixfs_find(FS_ROOT, "System");
    int folder = system >= 0 ? matrixfs_find(system, "Apps") : -1;
    int all[64];
    int n = folder >= 0 ? matrixfs_list(folder, all, 64) : 0;
    struct app_header h;

    for (int i = 0; i < n; i++)
    {
        const char *name = matrixfs_name(all[i]);
        int len = 0;

        while (name[len])
            len++;
        if (matrixfs_is_directory(all[i]) || len < 5 || name[len - 4] != '.' ||
            name[len - 3] != 'a' || name[len - 2] != 'p' || name[len - 1] != 'p')
            continue;
        if (matrixfs_read_at(all[i], 0, &h, sizeof(h)) != (int)sizeof(h))
            continue;
        if (header_ok(&h, (unsigned int)matrixfs_size(all[i])))
            add_app(&h, -1 - all[i]);
    }
}

void apps_init(void)
{
    static unsigned char sector[512];

    installed = 0;

    for (int slot = 0; ata_present() && slot < APP_SLOTS && installed < MAX_APPS; slot++)
    {
        struct app_header *h = (struct app_header *)sector;

        if (!ata_read(APP_SLOT_SECTOR + slot * APP_SLOT_SECTORS, 1, sector))
            continue;

        if (!header_ok(h, APP_SLOT_SECTORS * 512))
            continue;

        add_app(h, slot);
    }

    /* Then /System/Apps: a file takes the place of the slot app of that name. */
    apps_from_files();

    /* The usual order in the dock, wherever each app came from. */
    static const char *const order[] = { "Calculator", "Clock", "Photos", "Music", "Web", "Notes", "Snake", "Videos" };
    for (int i = 0; i < installed; i++)
        for (int j = i + 1; j < installed; j++)
        {
            int a = 99, b = 99;
            for (int k = 0; k < 8; k++)
            {
                if (app_named(order[k]) == i) a = k;
                if (app_named(order[k]) == j) b = k;
            }
            if (b < a)
            {
                struct app_entry t = apps[i];
                apps[i] = apps[j];
                apps[j] = t;
            }
        }
}

int app_count(void) { return installed; }

const char *app_name(int index)
{
    return (index >= 0 && index < installed) ? apps[index].name : "";
}

int app_icon(int index)
{
    return (index >= 0 && index < installed) ? apps[index].icon : APP_ICON_GENERIC;
}


/* ========================================
   Starting and stopping
   ======================================== */

static void copy_name(char *dst, const char *src, int max)
{
    int i = 0;

    while (src[i] && i < max - 1)
    {
        dst[i] = src[i];
        i++;
    }

    dst[i] = 0;
}

int proc_for_app(int app_index)
{
    for (int i = 0; i < MAX_PROCS; i++)
        if (procs[i].state != PROC_FREE && procs[i].app == app_index)
            return i;

    return -1;
}

int proc_alive(int pid)
{
    return pid >= 0 && pid < MAX_PROCS && procs[pid].state != PROC_FREE;
}

/*
 * The x87 maths unit (for apps that use floating point, like the MP3
 * decoder). The kernel never uses it, so it's switched lazily: when a
 * different app runs, the CPU is told (CR0.TS) to trap on its first
 * maths instruction (#NM), and only then are the registers swapped.
 */
static int fpu_owner = -1;

static void fpu_trap_on(int on)
{
    unsigned int cr0;
    __asm__ volatile ("movl %%cr0, %0" : "=r"(cr0));
    cr0 = on ? cr0 | 8 : cr0 & ~8u;
    __asm__ volatile ("movl %0, %%cr0" : : "r"(cr0) : "memory");
}

void fpu_init(void)
{
    unsigned int cr0;
    __asm__ volatile ("movl %%cr0, %0" : "=r"(cr0));
    cr0 &= ~4u;                                 /* EM off: there is a maths unit */
    cr0 |= 2u | 0x20u;                          /* MP, NE */
    __asm__ volatile ("movl %0, %%cr0" : : "r"(cr0) : "memory");
    __asm__ volatile ("clts; fninit");
    fpu_owner = -1;
    fpu_trap_on(1);
}

/* #NM from an app: give it the maths unit. */
void proc_fpu_trap(void)
{
    __asm__ volatile ("clts");

    if (fpu_owner >= 0 && fpu_owner != current && procs[fpu_owner].state != PROC_FREE)
        __asm__ volatile ("fnsave %0" : "=m"(procs[fpu_owner].fpu));

    if (current >= 0)
    {
        struct proc *p = &procs[current];

        if (p->fpu_used)
            __asm__ volatile ("frstor %0" : : "m"(p->fpu));
        else
        {
            __asm__ volatile ("fninit");
            p->fpu_used = 1;
        }
        fpu_owner = current;
    }
}

static void release(struct proc *p)
{
    if (fpu_owner == (int)(p - procs))
        fpu_owner = -1;

    sound_stop_owner((int)(p - procs) + 1);
    net_fetch_cancel((int)(p - procs) + 1);

    kfree(p->surface);
    kfree(p->memory_raw);
    p->surface = 0;
    p->memory_raw = 0;
    p->state = PROC_FREE;
}

void proc_kill(int pid)
{
    if (!proc_alive(pid) || pid == current)
        return;

    release(&procs[pid]);
}

/* Installed app by name (upper/lower case doesn't matter), -1 if none. */
int app_find(const char *name)
{
    for (int i = 0; i < installed; i++)
    {
        const char *a = apps[i].name, *b = name;

        while (*a && *b)
        {
            char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a;
            char y = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;
            if (x != y)
                break;
            a++;
            b++;
        }

        if (!*a && !*b)
            return i;
    }

    return -1;
}

int proc_launch(int app_index)
{
    return proc_launch_arg(app_index, "");
}

int proc_launch_arg(int app_index, const char *arg)
{
    if (app_index < 0 || app_index >= installed)
        return -1;

    int pid = -1;

    for (int i = 0; i < MAX_PROCS; i++)
        if (procs[i].state == PROC_FREE)
            pid = i;

    if (pid < 0)
        return -1;

    struct proc *p = &procs[pid];
    static unsigned char sector[512];
    struct app_header first;

    int file = apps[app_index].slot < 0 ? -1 - apps[app_index].slot : -1;

    if (file >= 0)
    {
        if (matrixfs_read_at(file, 0, &first, sizeof(first)) != (int)sizeof(first))
            return -1;
    }
    else
    {
        if (!ata_read(APP_SLOT_SECTOR + apps[app_index].slot * APP_SLOT_SECTORS, 1, sector))
            return -1;
        first = *(struct app_header *)sector;
    }

    /* Memory: what the app asks for (in 4MB steps), or less if there isn't enough. */
    unsigned int size = first.memory > APP_SIZE ? (first.memory + APP_SIZE - 1) & ~(APP_SIZE - 1) : APP_SIZE;
    if (size > APP_SIZE_MAX)
        size = APP_SIZE_MAX;

    unsigned char *mem = 0;

    while (!mem)
    {
        mem = kmalloc_aligned(size, APP_SIZE, &p->memory_raw);
        if (!mem && size == APP_SIZE)
            return -1;
        if (!mem)
            size -= APP_SIZE;
    }

    unsigned int *words = (unsigned int *)mem;
    for (unsigned int i = 0; i < size / 4; i++)
        words[i] = 0;

    if (first.memory_end > APP_BASE + size - 0x10000 || first.image_size > size - 0x10000)
    {
        kfree(p->memory_raw);           /* not enough memory for this app */
        return -1;
    }

    if (file >= 0)
    {
        if (matrixfs_read_at(file, 0, mem, first.image_size) != (int)first.image_size)
        {
            kfree(p->memory_raw);
            return -1;
        }
    }
    else
    {
        unsigned int sectors = APP_SLOT_SECTORS;

        if (!ata_read(APP_SLOT_SECTOR + apps[app_index].slot * APP_SLOT_SECTORS, sectors, mem))
        {
            kfree(p->memory_raw);
            return -1;
        }

        /* Clear anything past the image (the slot may hold leftovers). */
        for (unsigned int i = first.image_size; i < sectors * 512; i++)
            mem[i] = 0;
    }

    p->state = PROC_READY;
    p->app = app_index;
    copy_name(p->name, apps[app_index].name, sizeof(p->name));
    copy_name(p->title, p->name, sizeof(p->title));
    p->memory = (unsigned int)mem;
    p->size = size;
    p->queue_head = p->queue_tail = 0;
    p->surface = 0;
    p->resizable = 0;
    p->fpu_used = 0;
    p->window_w = p->window_h = 0;
    p->dirty = 0;
    p->wait_ptr = 0;
    p->timer_interval = 0;
    copy_name(p->arg, arg ? arg : "", sizeof(p->arg));

    unsigned char *f = (unsigned char *)&p->frame;
    for (unsigned int i = 0; i < sizeof(p->frame); i++)
        f[i] = 0;

    p->frame.eip = first.entry;
    p->frame.user_esp = APP_BASE + size - 16;
    p->frame.eflags = 0x202;                    /* interrupts on */

    return pid;
}


/* ========================================
   Events
   ======================================== */

/* Can the app's window be resized (and how small)? */
int proc_resizable(int pid, int *min_w, int *min_h)
{
    if (!proc_alive(pid) || !procs[pid].resizable)
        return 0;
    *min_w = procs[pid].min_w;
    *min_h = procs[pid].min_h;
    return 1;
}

/* The desktop wants the app's window this size (the app answers with SYS_WINDOW). */
void proc_resize(int pid, int w, int h)
{
    if (!proc_alive(pid) || !procs[pid].resizable)
        return;
    if (w > MAX_WINDOW_W) w = MAX_WINDOW_W;
    if (h > MAX_WINDOW_H) h = MAX_WINDOW_H;
    if (w < procs[pid].min_w) w = procs[pid].min_w;
    if (h < procs[pid].min_h) h = procs[pid].min_h;

    struct proc *p = &procs[pid];

    /* Replace a resize that hasn't been handled yet. */
    for (int i = p->queue_head; i != p->queue_tail; i = (i + 1) % QUEUE_SIZE)
        if (p->queue[i].type == EVENT_APP_RESIZE)
        {
            p->queue[i].x = w;
            p->queue[i].y = h;
            return;
        }

    struct app_event e = { EVENT_APP_RESIZE, w, h, 0, 0 };
    proc_send_event(pid, &e);
}

void proc_send_event(int pid, const struct app_event *e)
{
    if (!proc_alive(pid))
        return;

    struct proc *p = &procs[pid];
    int next = (p->queue_tail + 1) % QUEUE_SIZE;

    /* Merge mouse moves so a slow app doesn't fall behind. */
    if (e->type == EVENT_APP_MOUSE_MOVE && p->queue_tail != p->queue_head)
    {
        int last = (p->queue_tail + QUEUE_SIZE - 1) % QUEUE_SIZE;

        if (p->queue[last].type == EVENT_APP_MOUSE_MOVE)
        {
            p->queue[last] = *e;
            return;
        }
    }

    if (next == p->queue_head)
        return;                                 /* full: drop it */

    p->queue[p->queue_tail] = *e;
    p->queue_tail = next;
}

void proc_broadcast_redraw(void)
{
    struct app_event e = { EVENT_APP_REDRAW, 0, 0, 0, 0 };

    for (int i = 0; i < MAX_PROCS; i++)
        if (procs[i].state != PROC_FREE)
            proc_send_event(i, &e);
}

static int pop_event(struct proc *p, struct app_event *out)
{
    if (p->queue_head == p->queue_tail)
        return 0;

    *out = p->queue[p->queue_head];
    p->queue_head = (p->queue_head + 1) % QUEUE_SIZE;
    return 1;
}


/* ========================================
   Running
   ======================================== */

static void set_crash(const char *name, const char *why)
{
    copy_name(crash_message, name, sizeof(crash_message));

    int n = 0;
    while (crash_message[n])
        n++;

    copy_name(crash_message + n, why, (int)sizeof(crash_message) - n);
    crash_pending = 1;
}

const char *proc_last_crash(void)
{
    if (!crash_pending)
        return 0;

    crash_pending = 0;
    return crash_message;
}

/* Run one app until it waits, exits or misbehaves. */
static void run(int pid)
{
    struct proc *p = &procs[pid];

    current = pid;
    p->state = PROC_RUNNING;
    run_started = timer_ticks();

    paging_map_app(p->memory, p->size);
    fpu_trap_on(fpu_owner != pid);              /* its own maths registers come when used */

    /* app_enter "returns" here through app_leave(). */
    __asm__ volatile ("cli");
    int reason = app_enter(&p->frame, &kernel_ctx);

    paging_map_app(0, 0);
    current = -1;
    __asm__ volatile ("sti");

    if (reason == LEAVE_EXITED)
        release(p);
    else if (reason == LEAVE_CRASHED)
    {
        set_crash(p->name, " stopped working and was closed.");
        release(p);
    }
    else if (reason == LEAVE_TIMEOUT)
    {
        set_crash(p->name, " stopped responding and was closed.");
        release(p);
    }
}

int proc_app(int pid)
{
    return proc_alive(pid) ? procs[pid].app : -1;
}

/* Queue a timer event when one is due (one at a time, never a backlog). */
static void check_timer(struct proc *p)
{
    unsigned int now = timer_ticks();

    if (!p->timer_interval || (int)(now - p->timer_next) < 0)
        return;

    p->timer_next = now + p->timer_interval;

    for (int i = p->queue_head; i != p->queue_tail; i = (i + 1) % QUEUE_SIZE)
        if (p->queue[i].type == EVENT_APP_TIMER)
            return;

    struct app_event e = { EVENT_APP_TIMER, 0, 0, 0, 0 };
    proc_send_event((int)(p - procs), &e);
}

void proc_run_ready(void)
{
    for (int pid = 0; pid < MAX_PROCS; pid++)
    {
        struct proc *p = &procs[pid];

        if (p->state == PROC_WAITING)
            check_timer(p);

        if (p->state == PROC_READY)
        {
            run(pid);
        }
        else if (p->state == PROC_WAITING && p->queue_head != p->queue_tail)
        {
            /* Hand over the event it's waiting for, then let it run. */
            struct app_event e;

            pop_event(p, &e);
            paging_map_app(p->memory, p->size);
            *(struct app_event *)p->wait_ptr = e;
            paging_map_app(0, 0);

            p->frame.eax = 1;
            p->state = PROC_READY;
            run(pid);
        }
    }
}

int proc_window(int pid, int *w, int *h, const char **title, const unsigned int **pixels)
{
    if (!proc_alive(pid) || !procs[pid].surface)
        return 0;

    *w = procs[pid].window_w;
    *h = procs[pid].window_h;
    *title = procs[pid].title;
    *pixels = procs[pid].surface;
    return 1;
}

int proc_take_dirty(void)
{
    int d = any_dirty;

    any_dirty = 0;
    return d;
}

/* Which apps redrew since last time (bit = pid). */
unsigned int proc_take_dirty_mask(void)
{
    unsigned int m = dirty_mask;

    dirty_mask = 0;
    any_dirty = 0;
    return m;
}


/* ========================================
   Faults and timeouts
   ======================================== */

void proc_fault(struct interrupt_frame *f)
{
    (void)f;

    if (current < 0)
        kernel_panic("APP FAULT WITH NO APP RUNNING", f->eip);

    app_leave(&kernel_ctx, LEAVE_CRASHED);
}

void proc_timer(struct interrupt_frame *f)
{
    (void)f;

    if (current >= 0 && timer_ticks() - run_started > MAX_RUN_TICKS)
        app_leave(&kernel_ctx, LEAVE_TIMEOUT);
}


/* ========================================
   System calls
   ======================================== */

/* Is [addr, addr+size) inside the app's memory? */
static int user_range(unsigned int addr, unsigned int size)
{
    unsigned int have = current >= 0 ? procs[current].size : APP_SIZE;
    return addr >= APP_BASE && size <= have && addr - APP_BASE <= have - size;
}

/* Copy a string from the app (at most max-1 characters). */
static int user_string(unsigned int addr, char *out, int max)
{
    for (int i = 0; i < max - 1; i++)
    {
        if (!user_range(addr + i, 1))
            return 0;

        out[i] = *(const char *)(addr + i);

        if (!out[i])
            return 1;
    }

    out[max - 1] = 0;
    return 1;
}

static const struct font *font_by_id(unsigned int id)
{
    switch (id)
    {
    case FONT_UI_BOLD: return &font_ui_bold;
    case FONT_SMALL:   return &font_small;
    case FONT_TITLE:   return &font_title;
    case FONT_DISPLAY: return &font_display;
    case FONT_MONO:    return &font_mono;
    default:           return &font_ui;
    }
}

static int alpha_of(unsigned int argb)
{
    return (int)(argb >> 24);
}

/* Draw into the app's window surface instead of the screen. */
static int begin_draw(struct proc *p)
{
    if (!p->surface)
        return 0;

    gfx_target(p->surface, p->window_w, p->window_h);
    return 1;
}

static void end_draw(void)
{
    gfx_target_screen();
}

void syscall_dispatch(struct interrupt_frame *f)
{
    if (current < 0 || (f->cs & 3) != 3)
    {
        f->eax = (unsigned int)-1;
        return;
    }

    struct proc *p = &procs[current];
    unsigned int a = f->ebx, b = f->ecx, c = f->edx, d = f->esi, e = f->edi;
    int result = 0;
    char text[256];

    switch (f->eax)
    {
    case SYS_EXIT:
        app_leave(&kernel_ctx, LEAVE_EXITED);

    case SYS_WINDOW:
        if (a < 120 || b < 80 || a > MAX_WINDOW_W || b > MAX_WINDOW_H)
        {
            result = -1;
            break;
        }

        kfree(p->surface);
        p->surface = kmalloc(a * b * 4);

        if (!p->surface)
        {
            result = -1;
            break;
        }

        p->window_w = (int)a;
        p->window_h = (int)b;

        if (user_string(c, text, sizeof(p->title)))
            copy_name(p->title, text, sizeof(p->title));

        for (unsigned int i = 0; i < a * b; i++)
            p->surface[i] = theme.window;

        break;

    case SYS_WAIT_EVENT:
    {
        struct app_event ev;

        if (!user_range(a, sizeof(struct app_event)))
        {
            result = -1;
            break;
        }

        if (pop_event(p, &ev))
        {
            *(struct app_event *)a = ev;
            result = 1;
            break;
        }

        /* Nothing yet: remember where it was and go back to the desktop. */
        p->frame = *f;
        p->wait_ptr = a;
        p->state = PROC_WAITING;
        app_leave(&kernel_ctx, LEAVE_WAITING);
    }

    case SYS_FILL:
        if (begin_draw(p))
        {
            gfx_blend((int)a, (int)b, (int)c, (int)d, e & 0xFFFFFF, alpha_of(e));
            end_draw();
        }
        break;

    case SYS_ROUND_RECT:
        if (begin_draw(p))
        {
            gfx_round_rect((short)(a & 0xFFFF), (short)(a >> 16),
                           (short)(b & 0xFFFF), (short)(b >> 16),
                           (int)c, d & 0xFFFFFF, alpha_of(d));
            end_draw();
        }
        break;

    case SYS_TEXT:
        if (user_string(b, text, sizeof(text)) && begin_draw(p))
        {
            result = gfx_text_spaced(font_by_id(d), (short)(a & 0xFFFF), (short)(a >> 16),
                                     text, c & 0xFFFFFF, 0);
            end_draw();
        }
        break;

    case SYS_TEXT_WIDTH:
        if (user_string(a, text, sizeof(text)))
            result = gfx_text_width(font_by_id(b), text);
        break;

    case SYS_CIRCLE:
        if (begin_draw(p))
        {
            gfx_circle((short)(a & 0xFFFF), (short)(a >> 16), (int)b, c & 0xFFFFFF, alpha_of(c));
            end_draw();
        }
        break;

    case SYS_PRESENT:
        p->dirty = 1;
        any_dirty = 1;
        dirty_mask |= 1u << current;
        break;

    case SYS_THEME:
        if (user_range(a, sizeof(struct app_theme)))
        {
            struct app_theme *t = (struct app_theme *)a;

            t->window = theme.window;
            t->text = theme.text;
            t->text_dim = theme.text_dim;
            t->text_faint = theme.text_faint;
            t->accent = theme.accent;
            t->glow = theme.glow;
            t->hover = theme.hover;
            t->divider = theme.divider;
            t->field = theme.field;
            t->light = theme.light;
            t->clock_24h = settings_get(SET_CLOCK_24H);
        }
        else
            result = -1;
        break;

    case SYS_TIME:
        if (user_range(a, sizeof(struct app_time)))
        {
            struct app_time *t = (struct app_time *)a;

            rtc_read(&t->hour, &t->minute, &t->second);
            rtc_read_date(&t->year, &t->month, &t->day);
        }
        else
            result = -1;
        break;

    case SYS_TICKS:
        result = (int)timer_ticks();
        break;

    case SYS_FONT_HEIGHT:
        result = font_by_id(a)->height;
        break;

    case SYS_LINE:
        if (begin_draw(p))
        {
            gfx_line((short)(a & 0xFFFF), (short)(a >> 16), (short)(b & 0xFFFF), (short)(b >> 16),
                     c > 64 ? 64 : (int)c, d & 0xFFFFFF, alpha_of(d));
            end_draw();
        }
        break;

    case SYS_TIMER:
        p->timer_interval = a > 6000 ? 6000 : a;
        p->timer_next = timer_ticks() + a;
        break;

    case SYS_SOUND_PLAY:
        /* EDX = voice (0..SOUND_VOICES-1). */
        if (b > MAX_NOTES || (b && !user_range(a, b * sizeof(struct app_note))))
            result = -1;
        else
            result = sound_play((int)c, (const struct app_note *)a, (int)b, current + 1) ? 0 : -1;
        break;

    case SYS_SOUND_STATUS:
        result = sound_status((int)a);
        break;

    case SYS_IMAGE_COUNT:
        result = wallpaper_count();
        break;

    case SYS_IMAGE_NAME:
        if (b && c && c <= 256 && user_range(b, c))
            copy_name((char *)b, wallpaper_name((int)a), (int)c);
        else
            result = -1;
        break;

    case SYS_IMAGE_DRAW:
        if (begin_draw(p))
        {
            result = wallpaper_draw((int)a, (short)(b & 0xFFFF), (short)(b >> 16),
                                    (short)(c & 0xFFFF), (short)(c >> 16), (int)d) ? 0 : -1;
            end_draw();
        }
        break;

    case SYS_IMAGE_SIZE:
    {
        int w, h;
        result = wallpaper_size((int)a, &w, &h) ? (w | (h << 16)) : 0;
        break;
    }

    case SYS_SET_WALLPAPER:
        result = wallpaper_set((int)a) ? 0 : -1;
        break;

    case SYS_WALLPAPER:
        result = wallpaper_current();
        break;

    case SYS_FILE_READ:
    case SYS_FILE_INFO:
    {
        int index = user_string(a, text, sizeof(text)) ? matrixfs_resolve(FS_ROOT, text) : -1;

        if (index < 0)
            result = -1;
        else if (matrixfs_is_directory(index))
            result = -2;
        else if (f->eax == SYS_FILE_INFO)
            result = matrixfs_size(index);
        else if (!user_range(b, c))
            result = -1;
        else
        {
            const char *data = matrixfs_read(index);
            int size = matrixfs_size(index);

            if (size > (int)c)
                size = (int)c;
            for (int i = 0; i < size; i++)
                ((char *)b)[i] = data[i];
            result = size;
        }
        break;
    }

    case SYS_FILE_WRITE:
    {
        result = -1;

        if (!user_string(a, text, sizeof(text)) || !user_range(b, c) || c > 4 * 1024 * 1024)
            break;

        int index = matrixfs_resolve(FS_ROOT, text);

        if (index < 0)
        {
            /* New file: its folder must exist. */
            int slash = -1;

            for (int i = 0; text[i]; i++)
                if (text[i] == '/')
                    slash = i;

            int dir = FS_ROOT;

            if (slash > 0)
            {
                text[slash] = 0;
                dir = matrixfs_resolve(FS_ROOT, text);
                text[slash] = '/';
            }

            if (dir < 0 || !matrixfs_is_directory(dir))
                break;

            index = matrixfs_create_file(dir, text + slash + 1, "");
        }

        if (index >= 0 && !matrixfs_is_directory(index) &&
            matrixfs_write_bytes(index, (const void *)b, c))
            result = 0;
        break;
    }

    case SYS_NET_FETCH:
    {
        static char url[512], post[1536];

        if (!user_string(a, url, sizeof(url)) || (b && !user_string(b, post, sizeof(post))))
            result = -1;
        else
            result = net_fetch(url, b ? post : 0, current + 1);
        break;
    }

    case SYS_NET_RESULT:
    {
        static struct app_fetch_info info;

        if (!user_range(b, sizeof(info)) || (d && !user_range(c, d)))
        {
            result = -1;
            break;
        }

        result = net_fetch_result((int)a, &info, d ? (char *)c : 0, (int)d);
        *(struct app_fetch_info *)b = info;
        break;
    }

    case SYS_NET_INFO:
        if (user_range(a, sizeof(struct app_net_info)))
            net_info((struct app_net_info *)a);
        else
            result = -1;
        break;

    case SYS_GET_ARG:
        if (b && user_range(a, b))
        {
            copy_name((char *)a, p->arg, (int)b);
            int n = 0;
            while (p->arg[n])
                n++;
            result = n;
        }
        else
            result = -1;
        break;

    case SYS_FILE_DELETE:
    {
        int index = user_string(a, text, sizeof(text)) ? matrixfs_resolve(FS_ROOT, text) : -1;

        result = index > 0 && !matrixfs_is_directory(index) && matrixfs_delete(index) ? 0 : -1;
        break;
    }

    case SYS_FOLDER_CREATE:
    {
        result = -1;

        if (!user_string(a, text, sizeof(text)))
            break;

        int index = matrixfs_resolve(FS_ROOT, text);

        if (index >= 0)
        {
            result = matrixfs_is_directory(index) ? 0 : -1;
            break;
        }

        int slash = -1;
        for (int i = 0; text[i]; i++)
            if (text[i] == '/')
                slash = i;

        int dir = FS_ROOT;
        if (slash > 0)
        {
            text[slash] = 0;
            dir = matrixfs_resolve(FS_ROOT, text);
            text[slash] = '/';
        }

        if (dir >= 0 && matrixfs_is_directory(dir) && matrixfs_create_directory(dir, text + slash + 1) >= 0)
            result = 0;
        break;
    }

    case SYS_OPEN:
        result = user_string(a, text, sizeof(text)) ? open_path(text) : -1;
        break;

    case SYS_MEMORY:
        result = (int)p->size;
        break;

    case SYS_SYSTEM_SOUND:
        result = user_string(a, text, sizeof(text)) ? sound_effect(text) : 0;
        break;

    case SYS_WINDOW_RESIZABLE:
        p->resizable = 1;
        p->min_w = a < 200 ? 200 : a > 900 ? 900 : (int)a;
        p->min_h = b < 120 ? 120 : b > 600 ? 600 : (int)b;
        break;

    case SYS_FILE_MOVE:
    {
        char folder[256];
        int index = user_string(a, text, sizeof(text)) ? matrixfs_resolve(FS_ROOT, text) : -1;
        int dir = user_string(b, folder, sizeof(folder)) ? matrixfs_resolve(FS_ROOT, folder) : -1;

        result = index > 0 && dir >= 0 && matrixfs_move(index, dir) ? 0 : -1;
        break;
    }

    case SYS_AUDIO_PLAY:
        result = user_range(a, b * 2 * ((c >> 24) == 2 ? 2 : 1))
               ? sound_stream((const short *)a, (int)b, (int)(c & 0xFFFFFF), (int)(c >> 24), current + 1) : 0;
        break;

    case SYS_FILE_READ_AT:
    {
        int index = user_string(a, text, sizeof(text)) ? matrixfs_resolve(FS_ROOT, text) : -1;

        result = index < 0 || matrixfs_is_directory(index) || !user_range(b, c) ? -1
               : matrixfs_read_at(index, d, (void *)b, c);
        break;
    }

    case SYS_RUN_APP:
    {
        result = -1;
        if (!user_string(a, text, sizeof(text)))
            break;
        if (str_eq_nocase(text, "Files")) { window_open(APP_FILES); result = 0; break; }
        if (str_eq_nocase(text, "Terminal")) { window_open(APP_TERMINAL); result = 0; break; }
        if (str_eq_nocase(text, "Settings")) { window_open(APP_SETTINGS); result = 0; break; }
        for (int i = 0; i < app_count(); i++)
            if (str_eq_nocase(app_name(i), text))
            {
                launch_item(100 + i);
                result = 0;
                break;
            }
        break;
    }

    case SYS_AUDIO_STATUS:
        result = sound_stream_left(current + 1);
        break;

    case SYS_AUDIO_STOP:
        sound_stream_stop(current + 1);
        break;

    case SYS_COOKIE_GET:
    {
        static char url[512], out[4096];
        result = 0;
        if (!user_string(a, url, sizeof(url)) || c <= 0 || !user_range(b, c))
            break;
        result = cookies_for_url(url, out, (int)c < (int)sizeof(out) ? (int)c : (int)sizeof(out));
        for (int k = 0; k <= result && k < (int)c; k++)
            ((char *)b)[k] = out[k];
        break;
    }

    case SYS_COOKIE_SET:
    {
        static char url[512], line[1024];
        result = -1;
        if (!user_string(a, url, sizeof(url)) || !user_string(b, line, sizeof(line)))
            break;
        cookies_set_for_url(url, line);
        result = 0;
        break;
    }

    case SYS_NET_ALLOW:
    {
        char host[128];
        if (!user_string(a, host, sizeof(host)))
            break;
        net_allow_site(host);
        result = 0;
        break;
    }

    case SYS_NET_SECURITY:
    {
        char why[260];
        result = net_fetch_security((int)a, why, sizeof(why));
        if (result >= 0 && c > 0 && user_range(b, c))
        {
            int k = 0;
            for (; why[k] && k < (int)c - 1; k++)
                ((char *)b)[k] = why[k];
            ((char *)b)[k] = 0;
        }
        break;
    }

    case SYS_PICTURE:
    {
        int sw = (int)(d & 0xFFFF), sh = (int)(d >> 16);

        if (sw > 0 && sh > 0 && sw <= 8192 && sh <= 8192 &&
            user_range(a, (unsigned int)sw * (unsigned int)sh * 4) && begin_draw(p))
        {
            gfx_picture((short)(b & 0xFFFF), (short)(b >> 16), (short)(c & 0xFFFF), (short)(c >> 16),
                        (const unsigned int *)a, sw, sh);
            end_draw();
            result = 0;
        }
        else
            result = -1;
        break;
    }

    case SYS_CLIPBOARD_SET:
        if (b <= 256 * 1024 && user_range(a, b))
            clipboard_set((const char *)a, (int)b);
        else
            result = -1;
        break;

    case SYS_CLIPBOARD_GET:
    {
        const char *clip = clipboard_get();
        int n = 0;

        if (!b || !user_range(a, b))
        {
            result = -1;
            break;
        }

        while (clip[n] && n < (int)b - 1)
        {
            ((char *)a)[n] = clip[n];
            n++;
        }
        ((char *)a)[n] = 0;
        result = n;
        break;
    }

    case SYS_FILE_LIST:
    {
        static int *list = 0;
        int dir = user_string(a, text, sizeof(text)) ? matrixfs_resolve(FS_ROOT, text) : -1;

        result = 0;

        if (!list)
            list = kmalloc(2048 * sizeof(int));

        if (!list || dir < 0 || !matrixfs_is_directory(dir) || !user_range(c, FS_NAME_MAX))
            break;

        int n = matrixfs_list(dir, list, 2048);

        if ((int)b >= 0 && (int)b < n)
        {
            copy_name((char *)c, matrixfs_name(list[b]), FS_NAME_MAX);
            result = matrixfs_is_directory(list[b]) ? 2 : 1;
        }
        break;
    }

    default:
        result = -1;
    }

    f->eax = (unsigned int)result;
}
