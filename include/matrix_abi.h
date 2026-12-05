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
#define APP_SIZE        0x00400000u        /* 4MB */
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
    unsigned int reserved[3];
};

enum app_icon { APP_ICON_GENERIC, APP_ICON_CALCULATOR };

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
};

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
};

struct app_time
{
    int hour, minute, second;
    int year, month, day;
};

#endif
