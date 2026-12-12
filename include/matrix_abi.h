/*
 * MatrixOS app interface (ABI)
 *
 * Shared by the kernel and by apps. Apps call the kernel with
 * "int 0x30": EAX = call number, EBX/ECX/EDX/ESI/EDI = arguments,
 * the result comes back in EAX.
 *
 * An app file starts with struct app_header and is linked to run at
 * APP_BASE. It gets APP_SIZE bytes of memory there (its code, data and
 * stack) and can't touch anything else.
 */
#ifndef MATRIX_ABI_H
#define MATRIX_ABI_H

#define APP_BASE        0x40000000u
#define APP_SIZE        0x00400000u        /* 4MB: the least an app gets */
#define APP_SIZE_MAX    0x02000000u        /* 32MB: the most it can ask for */
#define APP_MAGIC       0x5041584Du        /* "MXAP" */
#define APP_ABI_VERSION 1

struct app_header
{
    unsigned int magic;         /* APP_MAGIC */
    unsigned int version;       /* APP_ABI_VERSION */
    unsigned int entry;         /* address of the start code */
    unsigned int image_size;    /* bytes in the file */
    unsigned int memory_end;    /* end of code + data + bss */
    char name[24];
    unsigned int icon;          /* APP_ICON_* */
    unsigned int memory;        /* bytes of memory it wants (0 = APP_SIZE), MatrixOS 4.7+ */
    unsigned int reserved[2];
};

enum app_icon
{
    APP_ICON_GENERIC, APP_ICON_CALCULATOR, APP_ICON_CLOCK, APP_ICON_PHOTOS,
    APP_ICON_MUSIC, APP_ICON_WEB, APP_ICON_NOTES,
    APP_ICON_SNAKE,         /* 4.9 */
    APP_ICON_VIDEOS,
};

/* System calls. */
enum
{
    SYS_EXIT,           /* ()                                   */
    SYS_WINDOW,         /* (w, h, title)  open the app's window  */
    SYS_WAIT_EVENT,     /* (struct app_event *) sleep until one  */
    SYS_FILL,           /* (x, y, w, h, argb)                    */
    SYS_ROUND_RECT,     /* (x|y<<16, w|h<<16, radius, argb)      */
    SYS_TEXT,           /* (x|y<<16, text, argb, font) -> end x  */
    SYS_TEXT_WIDTH,     /* (text, font) -> width                 */
    SYS_CIRCLE,         /* (cx|cy<<16, radius, argb)             */
    SYS_PRESENT,        /* ()  show what was drawn               */
    SYS_THEME,          /* (struct app_theme *)                  */
    SYS_TIME,           /* (struct app_time *)                   */
    SYS_TICKS,          /* () -> timer ticks (100 per second)    */
    SYS_FONT_HEIGHT,    /* (font) -> line height                 */

    /* Added in MatrixOS 4.4 */
    SYS_LINE,           /* (x1|y1<<16, x2|y2<<16, width, argb)   smooth line */
    SYS_TIMER,          /* (ticks)  EVENT_APP_TIMER every so often, 0 = off */
    SYS_SOUND_PLAY,     /* (notes, count, voice)  count 0 = stop  */
    SYS_SOUND_STATUS,   /* (voice) -> note playing, -1 = silent  */
    SYS_IMAGE_COUNT,    /* () -> pictures (the wallpapers)       */
    SYS_IMAGE_NAME,     /* (index, buffer, size)                 */
    SYS_IMAGE_DRAW,     /* (index, x|y<<16, w|h<<16, quick)      fills the box */
    SYS_IMAGE_SIZE,     /* (index) -> width | height << 16       */
    SYS_SET_WALLPAPER,  /* (index)                               */
    SYS_WALLPAPER,      /* () -> index of the current wallpaper  */
    SYS_FILE_READ,      /* (path, buffer, size) -> bytes, -1     */
    SYS_FILE_WRITE,     /* (path, data, size) -> 0, -1           */
    SYS_FILE_INFO,      /* (path) -> size, -1 missing, -2 folder */
    SYS_FILE_LIST,      /* (folder, n, name[64]) -> 1 file, 2 folder, 0 end */

    /* Added in MatrixOS 4.5 */
    SYS_NET_FETCH,      /* (url, post data or 0) -> id; EVENT_APP_NET when finished */
    SYS_NET_RESULT,     /* (id, struct app_fetch_info *, buffer, size) -> bytes */
    SYS_NET_INFO,       /* (struct app_net_info *)               */
    SYS_CLIPBOARD_SET,  /* (text, length)                        */
    SYS_CLIPBOARD_GET,  /* (buffer, size) -> length              */

    /* Added in MatrixOS 4.7 */
    SYS_GET_ARG,        /* (buffer, size) -> length: what the app was opened with (a file path) */
    SYS_FILE_DELETE,    /* (path) -> 0, -1  (files only)         */
    SYS_FOLDER_CREATE,  /* (path) -> 0, -1  (fine if it exists)  */
    SYS_OPEN,           /* (path) -> 0, -1  open a file in the app made for it */
    SYS_MEMORY,         /* () -> bytes of memory the app has (from APP_BASE) */
    SYS_PICTURE,        /* (pixels, x|y<<16, w|h<<16, sw|sh<<16) draw 0xAARRGGBB pixels
                           (sw x sh) scaled into the box, see-through parts blended */
    SYS_NET_SECURITY,   /* (id, reason, size) -> 1 site confirmed, 0 not (reason why), -1 not https */
    SYS_SYSTEM_SOUND,   /* (name) e.g. "notification", "error" -> 1 played */

    /* Added in MatrixOS 4.9 */
    SYS_WINDOW_RESIZABLE, /* (min w, min h) the window can be resized and snapped:
                             EVENT_APP_RESIZE says the new size (x = w, y = h);
                             the app calls SYS_WINDOW with it and redraws */
    SYS_FILE_MOVE,      /* (path, folder path) -> 0, -1 */
    SYS_AUDIO_PLAY,     /* (samples, frames <= 32768, rate | channels << 24) 16-bit signed PCM
                           -> 1 queued, 0 no room yet (try again soon), -1 can't play */
    SYS_AUDIO_STATUS,   /* () -> samples still to play (per channel), 0 = done */
    SYS_AUDIO_STOP,     /* () */
    SYS_FILE_READ_AT,   /* (path, buffer, size, offset) -> bytes, -1  part of a (big) file */
    SYS_RUN_APP,        /* (name) open an app (or Files, Terminal, Settings) -> 0, -1 */
    SYS_COOKIE_GET,     /* (page url, buffer, size) -> length: document.cookie for that page */
    SYS_COOKIE_SET,     /* (page url, "name=value; attributes") a page script sets a cookie */
    SYS_NET_ALLOW,      /* (host) open this https site even though its certificate doesn't check out */
};

/* Fetching a web page (http:// only for now). */
enum { FETCH_LOADING, FETCH_DONE, FETCH_FAILED };

struct app_fetch_info
{
    int state;              /* FETCH_* */
    int status;             /* HTTP status, e.g. 200 or 404 */
    int length;             /* bytes (so far, while loading) */
    char url[256];          /* where it ended up (after redirects) */
    char error[96];         /* why it failed */
    char type[64];          /* Content-Type */
    char location[256];     /* where a redirect pointed (e.g. an https:// page) */
};

struct app_net_info
{
    int card;               /* a network card was found */
    int connected;          /* got an address */
    unsigned int ip, gateway, dns, netmask;     /* 10.0.2.15 = 0x0A00020F */
    unsigned char mac[8];
    char device[40];
};

/* Keys that aren't characters. */
#define KEY_UP          0x11
#define KEY_DOWN        0x12
#define KEY_LEFT        0x13
#define KEY_RIGHT       0x14
#define KEY_HOME        0x02
#define KEY_END         0x05
#define KEY_PAGE_UP     0x0E
#define KEY_PAGE_DOWN   0x0F
#define KEY_DELETE      0x7F
#define KEY_PRINT_SCREEN 0x0B       /* takes a screenshot (the desktop handles it) */
/* With Shift held: extend the selection. */
#define KEY_SEL_LEFT    0x1C
#define KEY_SEL_RIGHT   0x1D
#define KEY_SEL_UP      0x1E
#define KEY_SEL_DOWN    0x1F
#define KEY_SEL_HOME    0x19
#define KEY_SEL_END     0x1A
/* Ctrl + A / C / V / X. */
#define KEY_SELECT_ALL  0x01
#define KEY_COPY        0x03
#define KEY_PASTE       0x16
#define KEY_CUT         0x18
#define KEY_SAVE        0x10        /* Ctrl + S */
/* Added in MatrixOS 4.9 */
#define KEY_NEW_TAB     0x04        /* Ctrl + T */
#define KEY_CLOSE_TAB   0x06        /* Ctrl + W */
#define KEY_FOCUS_BAR   0x0C        /* Ctrl + L (the address bar) */
#define KEY_NEXT_TAB    0x17        /* Ctrl + Tab */
#define KEY_ALT_TAB     0x15        /* Alt + Tab: switch windows (the desktop handles it) */
#define KEY_ALT_UP      0x07        /* Alt let go (ends the window switcher) */

/* One note for SYS_SOUND_PLAY: a frequency (0 = rest) and how long. */
struct app_note
{
    unsigned short hz;
    unsigned short ticks;       /* 100 per second */
};

#define MAX_NOTES 2048

/* Fonts apps can draw with. */
enum { FONT_UI, FONT_UI_BOLD, FONT_SMALL, FONT_TITLE, FONT_DISPLAY, FONT_MONO };

/* Extra characters (every font except FONT_MONO has them). */
#define CHAR_TIMES     "\x7f"
#define CHAR_DIVIDE    "\x80"
#define CHAR_MINUS     "\x81"
#define CHAR_BACKSPACE "\x82"

/* Events. Mouse positions are relative to the window's content. */
enum
{
    EVENT_APP_REDRAW = 1,   /* draw everything (first time, theme change) */
    EVENT_APP_MOUSE_DOWN,
    EVENT_APP_MOUSE_UP,
    EVENT_APP_MOUSE_MOVE,
    EVENT_APP_KEY,
    EVENT_APP_WHEEL,
    EVENT_APP_TIMER,        /* from SYS_TIMER */
    EVENT_APP_NET,          /* a fetch finished: key = its id */
    EVENT_APP_RESIZE,       /* (4.9) the desktop resized the window: x = width, y = height */
};

struct app_event
{
    int type;
    int x, y;
    int key;
    int wheel;
};

/* The system's current colours (0xRRGGBB), for matching the theme. */
struct app_theme
{
    unsigned int window, text, text_dim, text_faint;
    unsigned int accent, glow, hover, divider, field;
    int light;
    int clock_24h;          /* the user's clock setting */
};

struct app_time
{
    int hour, minute, second;
    int year, month, day;
};

#endif
