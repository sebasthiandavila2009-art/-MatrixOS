// MatrixOS Kernel
// Version 3.2 - User accounts: setup, password login, logout

#include "../include/matrixos.h"
#include "../include/logo.h"

#define CURSOR_WIDTH 9
#define CURSOR_HEIGHT 9

/* Splash screen length: 2.5 seconds. */
#define SPLASH_TICKS (TIMER_HZ * 5 / 2)

/* =========================
   FONT
   ========================= */

static const unsigned char font[26][7] = {
    {14,17,17,31,17,17,17},
    {30,17,17,30,17,17,30},
    {14,17,16,16,16,17,14},
    {30,17,17,17,17,17,30},
    {31,16,16,30,16,16,31},
    {31,16,16,30,16,16,16},
    {14,17,16,23,17,17,14},
    {17,17,17,31,17,17,17},
    {14,4,4,4,4,4,14},
    {7,2,2,2,2,18,12},
    {17,18,20,24,20,18,17},
    {16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17},
    {17,25,21,19,17,17,17},
    {14,17,17,17,17,17,14},
    {30,17,17,30,16,16,16},
    {14,17,17,17,21,18,13},
    {30,17,17,30,20,18,17},
    {14,17,16,14,1,17,14},
    {31,4,4,4,4,4,4},
    {17,17,17,17,17,17,14},
    {17,17,17,17,17,10,4},
    {17,17,17,21,21,27,17},
    {17,17,10,4,10,17,17},
    {17,17,10,4,4,4,4},
    {31,1,2,4,8,16,31}
};

static const unsigned char digits[10][7] = {
    {14,17,19,21,25,17,14},
    {4,12,4,4,4,4,14},
    {14,17,1,2,4,8,31},
    {31,2,4,2,1,17,14},
    {2,6,10,18,31,2,2},
    {31,16,30,1,1,17,14},
    {6,8,16,30,17,17,14},
    {31,1,2,4,8,8,8},
    {14,17,17,14,17,17,14},
    {14,17,17,15,1,2,12}
};

/* Punctuation glyphs (5x7, same format as font[]). */
static const struct { char c; unsigned char rows[7]; } symbols[] = {
    { '<', { 2, 4, 8, 16, 8, 4, 2 } },
    { '>', { 8, 4, 2, 1, 2, 4, 8 } },
    { '$', { 4, 15, 20, 14, 5, 30, 4 } },
    { '/', { 1, 1, 2, 4, 8, 16, 16 } },
    { '\\', { 16, 16, 8, 4, 2, 1, 1 } },
    { '!', { 4, 4, 4, 4, 4, 0, 4 } },
    { '?', { 14, 17, 1, 2, 4, 0, 4 } },
    { '=', { 0, 0, 31, 0, 31, 0, 0 } },
    { '+', { 0, 4, 4, 31, 4, 4, 0 } },
    { '-', { 0, 0, 0, 31, 0, 0, 0 } },
    { '_', { 0, 0, 0, 0, 0, 0, 31 } },
    { ':', { 0, 12, 12, 0, 12, 12, 0 } },
    { '.', { 0, 0, 0, 0, 0, 12, 12 } },
    { ',', { 0, 0, 0, 0, 12, 4, 8 } },
    { ';', { 0, 12, 12, 0, 12, 4, 8 } },
    { '\'', { 4, 4, 8, 0, 0, 0, 0 } },
    { '"', { 10, 10, 0, 0, 0, 0, 0 } },
    { '(', { 2, 4, 8, 8, 8, 4, 2 } },
    { ')', { 8, 4, 2, 2, 2, 4, 8 } },
    { '[', { 14, 8, 8, 8, 8, 8, 14 } },
    { ']', { 14, 2, 2, 2, 2, 2, 14 } },
    { '*', { 0, 4, 21, 14, 21, 4, 0 } },
    { '#', { 10, 10, 31, 10, 31, 10, 10 } },
    { '@', { 14, 17, 23, 21, 23, 16, 14 } },
    { '%', { 24, 25, 2, 4, 8, 19, 3 } },
    { '&', { 12, 18, 20, 8, 21, 18, 13 } },
};

static const unsigned char *glyph_for(char c)
{
    if (c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');

    if (c >= 'A' && c <= 'Z')
        return font[c - 'A'];

    if (c >= '0' && c <= '9')
        return digits[c - '0'];

    for (unsigned i = 0; i < sizeof(symbols) / sizeof(symbols[0]); i++)
    {
        if (symbols[i].c == c)
            return symbols[i].rows;
    }

    return 0;
}

/* Draw one character; scale 1 = 5x7 pixels, 2 = 10x14, ... */
static void draw_char_scaled(
    int x,
    int y,
    char c,
    unsigned char color,
    int scale
)
{
    const unsigned char *g = glyph_for(c);

    if (!g)
        return;

    for (int row = 0; row < 7; row++)
    {
        for (int col = 0; col < 5; col++)
        {
            if (g[row] & (1 << (4 - col)))
            {
                graphics_rectangle(
                    x + col * scale,
                    y + row * scale,
                    scale,
                    scale,
                    color
                );
            }
        }
    }
}

static void draw_char(
    int x,
    int y,
    char c,
    unsigned char color
)
{
    draw_char_scaled(x, y, c, color, 1);
}

static void draw_text_scaled(
    int x,
    int y,
    const char *text,
    unsigned char color,
    int scale
)
{
    while (*text)
    {
        draw_char_scaled(x, y, *text, color, scale);
        x += 6 * scale;
        text++;
    }
}

static int text_width(const char *text, int scale)
{
    int n = 0;

    while (text[n])
        n++;

    return n > 0 ? (n * 6 - 1) * scale : 0;
}

/* Draw text horizontally centred on the screen. */
static void draw_text_centered(
    int y,
    const char *text,
    unsigned char color,
    int scale
)
{
    draw_text_scaled(
        (SCREEN_WIDTH - text_width(text, scale)) / 2,
        y,
        text,
        color,
        scale
    );
}

static void draw_text(
    int x,
    int y,
    const char *text,
    unsigned char color
)
{
    while (*text)
    {
        draw_char(
            x,
            y,
            *text,
            color
        );

        x += 6;
        text++;
    }
}

static char to_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

/* Case-insensitive compare, so "HELP" and "help" both work. */
static int command_equal(
    const char *a,
    const char *b
)
{
    while (*a && *b)
    {
        if (to_lower(*a) != to_lower(*b))
            return 0;

        a++;
        b++;
    }

    return (*a == 0 && *b == 0);
}

static int string_equal(
    const char *a,
    const char *b
)
{
    while (*a && *b)
    {
        if (*a != *b)
            return 0;

        a++;
        b++;
    }

    return (*a == 0 && *b == 0);
}


/* =========================
   TERMINAL STATE
   ========================= */

/* =========================
   FILES STATE
   ========================= */

#define FILES_WIDTH 230
#define FILES_HEIGHT 170

/* Entry list layout - shared by drawing AND click handling. */
#define FILES_LIST_TOP 43
#define FILES_ROW_HEIGHT 20

/* Longest command line, and how many characters fit on screen. */
#define TERMINAL_MAX_INPUT 63

static int files_open = 0;
static int files_x = 45;
static int files_y = 30;
static int files_dragging = 0;
static int files_drag_offset_x = 0;
static int files_drag_offset_y = 0;

static const char *files_current_dir = "/";
static int files_entries[16];
static int files_entry_count = 0;
static int files_viewing_file = 0;
static int files_viewed_entry = -1;
static int files_click_armed = 0;
static int files_selected_entry = -1;

static int terminal_open = 0;

static int terminal_x = 25;
static int terminal_y = 25;

static int terminal_dragging = 0;

static int terminal_drag_offset_x = 0;
static int terminal_drag_offset_y = 0;

static char terminal_input[64];
static int terminal_length = 0;


/* Terminal output. */
static char output_line_1[43];
static char output_line_2[43];
static char output_line_3[43];


/* =========================
   MOUSE STATE
   ========================= */

static int mouse_x = 160;
static int mouse_y = 100;

static unsigned char mouse_buttons = 0;
static unsigned char previous_mouse_buttons = 0;


/*
 * Set when the screen needs a full redraw. The main loop does the
 * redraw once, after it has handled every pending mouse/key event.
 */
static int needs_redraw = 0;

/* Clock shown in the top bar / login screen ("HH:MM"). */
static char clock_text[6] = "00:00";
static int clock_minute = -1;
static unsigned int clock_checked_at = 0;


/* =========================
   CURSOR
   =========================
 *
 * The cursor lives on the VGA screen only (see graphics.c), so
 * hiding it just copies the pixels back from the back buffer.
 */

static void restore_cursor_background(void)
{
    cursor_hide();
}

static void draw_cursor(void)
{
    cursor_show(mouse_x, mouse_y);
}


/* =========================
   CLOCK
   ========================= */

static void format_two_digits(char *out, int value)
{
    out[0] = (char)('0' + (value / 10) % 10);
    out[1] = (char)('0' + value % 10);
}

/*
 * Re-read the CMOS clock about once a second. Returns 1 when the
 * displayed minute changed, so the caller knows to redraw.
 */
static int update_clock(void)
{
    if (clock_minute >= 0 &&
        timer_ticks() - clock_checked_at < TIMER_HZ)
    {
        return 0;
    }

    int hour, minute, second;

    clock_checked_at = timer_ticks();
    rtc_read(&hour, &minute, &second);

    if (minute == clock_minute)
        return 0;

    clock_minute = minute;
    format_two_digits(clock_text, hour);
    clock_text[2] = ':';
    format_two_digits(clock_text + 3, minute);
    clock_text[5] = 0;

    return 1;
}


/* =========================
   OUTPUT
   ========================= */

static void clear_output(void)
{
    output_line_1[0] = 0;
    output_line_2[0] = 0;
    output_line_3[0] = 0;
}

static void copy_text(
    char *destination,
    const char *source
)
{
    int i = 0;

    while (source[i] && i < 42)
    {
        destination[i] = source[i];
        i++;
    }

    destination[i] = 0;
}


/* =========================
   TERMINAL COMMANDS
   ========================= */

/* Folder the terminal is working in ("/" = top level). */
static const char *terminal_dir = "/";

/* Set by the LOGOUT command; ends the desktop session. */
static int logout_requested = 0;

static void number_to_text(char *out, unsigned int value)
{
    char reversed[12];
    int n = 0;

    do
    {
        reversed[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value && n < 11);

    while (n)
        *out++ = reversed[--n];

    *out = 0;
}

/* Append text to a buffer that already holds a string. */
static void append_text(char *destination, const char *source, int max)
{
    int i = 0;

    while (destination[i])
        i++;

    while (*source && i < max - 1)
        destination[i++] = *source++;

    destination[i] = 0;
}

/* Copy one word of the input, upper-cased (MatrixFS names are). */
static const char *read_word(const char *input, char *word, int max)
{
    int n = 0;

    while (*input == ' ')
        input++;

    while (*input && *input != ' ')
    {
        char c = *input++;

        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');

        if (n < max - 1)
            word[n++] = c;
    }

    word[n] = 0;

    while (*input == ' ')
        input++;

    return input;     /* the rest of the line */
}

/* Show long text across the three output lines. */
static void show_wrapped(const char *text)
{
    char *lines[3] = { output_line_1, output_line_2, output_line_3 };

    for (int line = 0; line < 3; line++)
    {
        int n = 0;

        while (*text && n < 42)
            lines[line][n++] = *text++;

        lines[line][n] = 0;
    }
}

static void show_listing(const char *dir)
{
    int entries[16];
    int count = matrixfs_list(dir, entries, 16);
    char *lines[3] = { output_line_1, output_line_2, output_line_3 };
    int line = 0;
    int column = 0;

    for (int i = 0; i < count && line < 3; i++)
    {
        const char *name = matrixfs_name(entries[i]);
        int length = 0;

        while (name[length])
            length++;

        /* Folders get a trailing "/" so they stand out. */
        int is_dir = matrixfs_is_directory(entries[i]);
        int total = length + is_dir;

        if (column > 0 && column + 1 + total > 42)
        {
            lines[line][column] = 0;
            line++;
            column = 0;

            if (line >= 3)
                break;
        }

        if (column > 0)
            lines[line][column++] = ' ';

        for (int k = 0; k < length && column < 42; k++)
            lines[line][column++] = name[k];

        if (is_dir && column < 42)
            lines[line][column++] = '/';
    }

    if (line < 3)
        lines[line][column] = 0;

    if (count == 0)
        copy_text(output_line_1, "EMPTY FOLDER");
}

static void terminal_command(void)
{
    char command[16];
    char name[32];
    const char *rest;
    char line[43];

    clear_output();

    rest = read_word(terminal_input, command, sizeof(command));
    rest = read_word(rest, name, sizeof(name));

    if (command[0] == 0)
        return;

    if (command_equal(command, "help"))
    {
        copy_text(output_line_1, "HELP ABOUT TIME UPTIME MEM DISK CLEAR");
        copy_text(output_line_2, "LS CD CAT TOUCH MKDIR RM WHOAMI LOGOUT");
        copy_text(output_line_3, "WRITE NAME TEXT  - SAVE TEXT TO A FILE");
    }
    else if (command_equal(command, "about"))
    {
        copy_text(output_line_1, "MATRIXOS VERSION 3.2");
        copy_text(output_line_2, "MATRIXBOOK DESKTOP");
    }
    else if (command_equal(command, "ls"))
    {
        show_listing(terminal_dir);
    }
    else if (command_equal(command, "cd"))
    {
        if (name[0] == 0 || string_equal(name, "/"))
        {
            terminal_dir = "/";
        }
        else if (string_equal(name, ".."))
        {
            /*
             * terminal_dir points at the current folder's own name
             * inside MatrixFS, so find that entry and use its parent.
             */
            const char *current = terminal_dir;

            terminal_dir = "/";

            for (int i = 0; i < 64; i++)
            {
                if (matrixfs_is_directory(i) && matrixfs_name(i) == current)
                {
                    terminal_dir = matrixfs_parent(i);
                    break;
                }
            }
        }
        else
        {
            int index = matrixfs_find(terminal_dir, name);

            if (index >= 0 && matrixfs_is_directory(index))
                terminal_dir = matrixfs_name(index);
            else
                copy_text(output_line_1, "NO SUCH FOLDER");
        }
    }
    else if (command_equal(command, "cat"))
    {
        int index = matrixfs_find(terminal_dir, name);

        if (index < 0 || matrixfs_is_directory(index))
            copy_text(output_line_1, "NO SUCH FILE");
        else if (matrixfs_size(index) == 0)
            copy_text(output_line_1, "(EMPTY FILE)");
        else
            show_wrapped(matrixfs_read(index));
    }
    else if (command_equal(command, "touch") || command_equal(command, "mkdir"))
    {
        int directory = command_equal(command, "mkdir");

        if (name[0] == 0)
            copy_text(output_line_1, directory ? "USAGE: MKDIR NAME" : "USAGE: TOUCH NAME");
        else if (matrixfs_find(terminal_dir, name) >= 0)
            copy_text(output_line_1, "ALREADY EXISTS");
        else if ((directory
                      ? matrixfs_create_directory(terminal_dir, name)
                      : matrixfs_create_file(terminal_dir, name, "")) < 0)
            copy_text(output_line_1, "DISK FULL");
        else
        {
            copy_text(line, directory ? "CREATED FOLDER " : "CREATED ");
            append_text(line, name, sizeof(line));
            copy_text(output_line_1, line);
        }
    }
    else if (command_equal(command, "rm"))
    {
        int index = matrixfs_find(terminal_dir, name);

        if (index < 0)
            copy_text(output_line_1, "NO SUCH FILE");
        else if (!matrixfs_delete(index))
            copy_text(output_line_1, matrixfs_is_directory(index)
                                         ? "FOLDER NOT EMPTY OR PROTECTED"
                                         : "CAN'T DELETE THAT");
        else
        {
            copy_text(line, "DELETED ");
            append_text(line, name, sizeof(line));
            copy_text(output_line_1, line);
        }
    }
    else if (command_equal(command, "write"))
    {
        int index;

        if (name[0] == 0)
        {
            copy_text(output_line_1, "USAGE: WRITE NAME TEXT");
        }
        else
        {
            index = matrixfs_find(terminal_dir, name);

            if (index < 0)
                index = matrixfs_create_file(terminal_dir, name, "");

            if (index < 0 || matrixfs_is_directory(index))
                copy_text(output_line_1, "CAN'T WRITE THAT");
            else
            {
                matrixfs_write(index, rest);
                copy_text(line, "SAVED ");
                append_text(line, name, sizeof(line));
                copy_text(output_line_1, line);
            }
        }
    }
    else if (command_equal(command, "mem"))
    {
        unsigned int used, free_bytes;
        char number[12];

        memory_heap_stats(&used, &free_bytes);

        copy_text(line, "RAM: ");
        number_to_text(number, memory_total_kb() / 1024);
        append_text(line, number, sizeof(line));
        append_text(line, " MB", sizeof(line));
        copy_text(output_line_1, line);

        copy_text(line, "HEAP USED: ");
        number_to_text(number, used / 1024);
        append_text(line, number, sizeof(line));
        append_text(line, " KB  FREE: ", sizeof(line));
        number_to_text(number, free_bytes / 1024);
        append_text(line, number, sizeof(line));
        append_text(line, " KB", sizeof(line));
        copy_text(output_line_2, line);

        if (!memory_a20_enabled())
            copy_text(output_line_3, "A20 OFF - USING LOW MEMORY ONLY");
    }
    else if (command_equal(command, "disk"))
    {
        int status = matrixfs_disk_status();
        char number[12];

        if (ata_present())
        {
            copy_text(line, "DISK: ");
            number_to_text(number, ata_sector_count() / 2048);
            append_text(line, number, sizeof(line));
            append_text(line, " MB ATA", sizeof(line));
            copy_text(output_line_1, line);
        }
        else
        {
            copy_text(output_line_1, "DISK: NONE FOUND");
        }

        copy_text(output_line_2,
                  status == 1  ? "FILES ARE SAVED TO DISK" :
                  status == -1 ? "DISK ERROR - SAVING FAILED" :
                                 "FILES ARE IN MEMORY ONLY");
    }
    else if (command_equal(command, "time"))
    {
        clock_minute = -1;
        update_clock();
        copy_text(output_line_1, "TIME:");
        copy_text(output_line_2, clock_text);
    }
    else if (command_equal(command, "uptime"))
    {
        char number[12];

        number_to_text(number, timer_ticks() / TIMER_HZ);
        copy_text(line, number);
        append_text(line, " SECONDS", sizeof(line));
        copy_text(output_line_1, "UPTIME:");
        copy_text(output_line_2, line);
    }
    else if (command_equal(command, "clear"))
    {
        clear_output();
    }
    else if (command_equal(command, "exit"))
    {
        terminal_open = 0;
    }
    else if (command_equal(command, "logout"))
    {
        terminal_open = 0;
        logout_requested = 1;
    }
    else if (command_equal(command, "whoami"))
    {
        copy_text(output_line_1, account_username());
    }
    else
    {
        copy_text(output_line_1, "UNKNOWN COMMAND");
        copy_text(output_line_2, "TYPE HELP");
    }
}


/* =========================
   DESKTOP ICONS
   ========================= */

static void draw_files_close_button(void) {
    int center_x = files_x + FILES_WIDTH - 12;
    int center_y = files_y + 8;

    for (int y = -4; y <= 4; y++) {
        for (int x = -4; x <= 4; x++) {
            if ((x * x) + (y * y) <= 16) {
                graphics_put_pixel(center_x + x, center_y + y, RED);
            }
        }
    }
}

static void draw_folder_icon(int x, int y) {
    graphics_rectangle(x, y + 4, 18, 14, WHITE);
    graphics_rectangle(x + 3, y, 9, 5, WHITE);
}

static void files_open_entry(int entry)
{
    if (matrixfs_is_directory(entry))
    {
        files_current_dir = matrixfs_name(entry);
        files_viewing_file = 0;
        files_viewed_entry = -1;
    }
    else
    {
        files_viewing_file = 1;
        files_viewed_entry = entry;
    }
}

static void files_go_back(void)
{
    files_viewing_file = 0;
    files_viewed_entry = -1;
    files_selected_entry = -1;

    if (!string_equal(files_current_dir, "/"))
        files_current_dir = "/";
}

static void draw_files_window(void)
{
    int x = files_x;
    int y = files_y;

    if (!files_open)
        return;

    graphics_rectangle(x + 3, y + 3, FILES_WIDTH, FILES_HEIGHT, BLACK);
    graphics_rectangle(x, y, FILES_WIDTH, FILES_HEIGHT, WHITE);
    graphics_rectangle(x, y, FILES_WIDTH, 16, BLACK);

    draw_text(x + 8, y + 5, "MATRIX FILES", WHITE);
    draw_files_close_button();

    graphics_rectangle(
        x,
        y + 20,
        FILES_WIDTH,
        FILES_HEIGHT - 20,
        BLACK
    );

    /* Filesystem action bar. */
    graphics_rectangle(x + 6, y + FILES_HEIGHT - 24, 52, 18, WHITE);
    graphics_rectangle(x + 63, y + FILES_HEIGHT - 24, 52, 18, WHITE);
    graphics_rectangle(x + 120, y + FILES_HEIGHT - 24, 52, 18, WHITE);
    graphics_rectangle(x + 177, y + FILES_HEIGHT - 24, 46, 18, WHITE);

    draw_text(x + 12, y + FILES_HEIGHT - 20, "NEW", BLACK);
    draw_text(x + 68, y + FILES_HEIGHT - 20, "FOLDER", BLACK);
    draw_text(x + 126, y + FILES_HEIGHT - 20, "RENAME", BLACK);
    draw_text(x + 184, y + FILES_HEIGHT - 20, "DEL", BLACK);

    if (files_viewing_file && files_viewed_entry >= 0)
    {
        draw_text(
            x + 12,
            y + 28,
            matrixfs_name(files_viewed_entry),
            GREEN
        );

        draw_text(
            x + 12,
            y + 48,
            matrixfs_read(files_viewed_entry),
            WHITE
        );

        draw_text(
            x + 12,
            y + 78,
            "BACK",
            GRAY
        );

        return;
    }

    if (!string_equal(files_current_dir, "/"))
    {
        draw_text(
            x + 12,
            y + 27,
            "< BACK",
            GRAY
        );
    }

    files_entry_count = matrixfs_list(
        files_current_dir,
        files_entries,
        16
    );

    for (int i = 0; i < files_entry_count; i++)
    {
        int entry = files_entries[i];
        int row_y = y + FILES_LIST_TOP + (i * FILES_ROW_HEIGHT);

        if (row_y + 12 >= y + FILES_HEIGHT - 28)
            break;

        if (entry == files_selected_entry)
        {
            graphics_rectangle(
                x + 7,
                row_y - 3,
                FILES_WIDTH - 14,
                20,
                GRAY
            );
        }

        if (matrixfs_is_directory(entry))
        {
            draw_folder_icon(x + 12, row_y);
        }
        else
        {
            graphics_rectangle(x + 13, row_y, 16, 19, WHITE);
            graphics_rectangle(x + 17, row_y + 4, 9, 1, BLACK);
            graphics_rectangle(x + 17, row_y + 8, 9, 1, BLACK);
            graphics_rectangle(x + 17, row_y + 12, 7, 1, BLACK);
        }

        draw_text(
            x + 38,
            row_y + 4,
            matrixfs_name(entry),
            WHITE
        );
    }

    if (files_entry_count == 0)
    {
        draw_text(
            x + 12,
            y + 50,
            "EMPTY",
            GRAY
        );
    }
}

static void draw_terminal_icon(
    int x,
    int y
)
{
    graphics_rectangle(
        x,
        y,
        42,
        32,
        BLACK
    );

    graphics_rectangle(
        x + 2,
        y + 2,
        38,
        28,
        WHITE
    );

    draw_char(
        x + 7,
        y + 9,
        '>',
        BLACK
    );

    draw_char(
        x + 14,
        y + 9,
        '_',
        BLACK
    );
}

static void draw_files_icon(
    int x,
    int y
)
{
    graphics_rectangle(
        x,
        y + 5,
        42,
        27,
        WHITE
    );

    graphics_rectangle(
        x + 5,
        y,
        19,
        8,
        WHITE
    );
}

static void draw_settings_icon(
    int x,
    int y
)
{
    graphics_rectangle(
        x + 5,
        y + 5,
        32,
        22,
        GRAY
    );

    graphics_rectangle(
        x + 13,
        y + 9,
        16,
        14,
        BLACK
    );
}

static void draw_about_icon(
    int x,
    int y
)
{
    graphics_rectangle(
        x,
        y,
        42,
        32,
        LIGHT_BLUE
    );

    draw_char(
        x + 18,
        y + 5,
        'I',
        WHITE
    );
}


/* =========================
   TERMINAL WINDOW
   ========================= */

static void draw_close_button(void)
{
    int center_x =
        terminal_x + 258;

    int center_y =
        terminal_y + 8;

    for (int y = -4; y <= 4; y++)
    {
        for (int x = -4; x <= 4; x++)
        {
            if ((x * x) + (y * y) <= 16)
            {
                graphics_put_pixel(
                    center_x + x,
                    center_y + y,
                    RED
                );
            }
        }
    }
}

static void draw_terminal_window(void)
{
    int x;
    int y;

    if (!terminal_open)
        return;

    x = terminal_x;
    y = terminal_y;

    /* Shadow. */
    graphics_rectangle(
        x + 3,
        y + 3,
        270,
        140,
        BLACK
    );

    /* Border. */
    graphics_rectangle(
        x,
        y,
        270,
        140,
        WHITE
    );

    /* Title bar. */
    graphics_rectangle(
        x,
        y,
        270,
        16,
        BLACK
    );

    draw_text(
        x + 8,
        y + 5,
        "MATRIX TERMINAL",
        WHITE
    );

    draw_close_button();

    /* Body. */
    graphics_rectangle(
        x,
        y + 20,
        270,
        120,
        BLACK
    );

    draw_text(
        x + 12,
        y + 27,
        "MATRIXOS TERMINAL",
        GREEN
    );

    if (string_equal(terminal_dir, "/"))
    {
        draw_text(x + 12, y + 39, "TYPE HELP FOR COMMANDS", WHITE);
    }
    else
    {
        draw_text(x + 12, y + 39, "FOLDER:", WHITE);
        draw_text(x + 60, y + 39, terminal_dir, LIGHT_BLUE);
    }

    if (output_line_1[0])
    {
        draw_text(
            x + 12,
            y + 51,
            output_line_1,
            WHITE
        );
    }

    if (output_line_2[0])
    {
        draw_text(
            x + 12,
            y + 60,
            output_line_2,
            WHITE
        );
    }

    if (output_line_3[0])
    {
        draw_text(
            x + 12,
            y + 69,
            output_line_3,
            WHITE
        );
    }

    /* Prompt: "USERNAME $" then whatever is being typed. */
    char prompt[ACCOUNT_NAME_MAX + 3];

    copy_text(prompt, account_username());
    append_text(prompt, " $", sizeof(prompt));

    int input_x = x + 12 + text_width(prompt, 1) + 6;
    int visible = (x + 258 - input_x) / 6 - 1;

    draw_text(x + 12, y + 102, prompt, GREEN);

    /* Long lines scroll: show only the last characters typed. */
    int first_visible = terminal_length > visible
                            ? terminal_length - visible
                            : 0;

    draw_text(
        input_x,
        y + 102,
        terminal_input + first_visible,
        WHITE
    );

    /* Text cursor. */
    graphics_rectangle(
        input_x + (terminal_length - first_visible) * 6,
        y + 101,
        5,
        8,
        WHITE
    );
}


/* =========================
   DESKTOP
   ========================= */

static void draw_desktop(void)
{
    graphics_clear(BLUE);

    /* Top bar. */
    graphics_rectangle(
        0,
        0,
        SCREEN_WIDTH,
        18,
        BLACK
    );

    graphics_image(
        6,
        (18 - LOGO_SMALL_HEIGHT) / 2,
        LOGO_SMALL_WIDTH,
        LOGO_SMALL_HEIGHT,
        logo_small
    );

    draw_text(
        32,
        5,
        account_username(),
        WHITE
    );

    draw_text(
        SCREEN_WIDTH - 8 - text_width(clock_text, 1),
        5,
        clock_text,
        WHITE
    );

    /* Icons. */
    draw_terminal_icon(20, 35);
    draw_files_icon(100, 35);
    draw_settings_icon(180, 35);
    draw_about_icon(260, 35);

    draw_text(
        20,
        72,
        "TERMINAL",
        WHITE
    );

    draw_text(
        104,
        72,
        "FILES",
        WHITE
    );

    draw_text(
        181,
        72,
        "SETTINGS",
        WHITE
    );

    draw_text(
        266,
        72,
        "ABOUT",
        WHITE
    );

    /* Bottom dock. */
    graphics_rectangle(
        45,
        170,
        230,
        25,
        BLACK
    );

    draw_text(
        58,
        179,
        "TERMINAL",
        WHITE
    );

    draw_terminal_window();
    draw_files_window();
}


/* =========================
   FULL SCREEN REDRAW
   ========================= */

static void redraw_all(void)
{
    needs_redraw = 1;
}

/* Draw the whole desktop into the back buffer and show it. */
static void render_desktop(void)
{
    draw_desktop();
    graphics_present();
    draw_cursor();
    needs_redraw = 0;
}


/* =========================
   MOUSE MOVEMENT
   ========================= */

static void move_cursor(
    int dx,
    int dy
)
{
    /*
     * Remove old cursor.
     */
    restore_cursor_background();

    mouse_x += dx;
    mouse_y -= dy;

    /*
     * Horizontal limits.
     */
    if (mouse_x < 0)
        mouse_x = 0;

    if (mouse_x >
        SCREEN_WIDTH - CURSOR_WIDTH)
    {
        mouse_x =
            SCREEN_WIDTH - CURSOR_WIDTH;
    }

    /*
     * Vertical limits.
     */
    if (mouse_y < 18)
        mouse_y = 18;

    if (mouse_y >
        SCREEN_HEIGHT - CURSOR_HEIGHT)
    {
        mouse_y =
            SCREEN_HEIGHT - CURSOR_HEIGHT;
    }

    /*
     * Draw cursor at new position.
     */
    draw_cursor();
}


/* =========================
   MOUSE HANDLER
   ========================= */

/* Handle one mouse packet. Returns 0 when there are none left. */
static int handle_mouse(void)
{
    int dx;
    int dy;
    unsigned char buttons;

    if (!mouse_get_packet(&dx, &dy, &buttons))
        return 0;

    /*
     * A click is ONLY a 0 -> 1 transition.
     *
     * This is deliberately calculated once for
     * the entire mouse packet. Hovering and motion
     * can never become a click.
     */
    int left_pressed =
        ((buttons & 1) != 0) &&
        ((mouse_buttons & 1) == 0);

    int left_released =
        ((buttons & 1) == 0) &&
        ((mouse_buttons & 1) != 0);

    /*
     * Move cursor first.
     */
    if (dx != 0 || dy != 0)
    {
        move_cursor(dx, dy);
    }

    /*
     * Mouse release.
     *
     * A release ends dragging and arms Files
     * for the NEXT real press.
     */
    if (left_released)
    {
        terminal_dragging = 0;
        files_dragging = 0;

        if (files_open)
            files_click_armed = 1;
    }

    /*
     * =====================================================
     * FILES WINDOW
     * =====================================================
     */

    if (files_open)
    {
        /*
         * Drag an already-active Files window.
         */
        if (buttons & 1 && files_dragging)
        {
            restore_cursor_background();

            files_x = mouse_x - files_drag_offset_x;
            files_y = mouse_y - files_drag_offset_y;

            if (files_x < 0)
                files_x = 0;

            if (files_x > SCREEN_WIDTH - FILES_WIDTH)
                files_x = SCREEN_WIDTH - FILES_WIDTH;

            if (files_y < 18)
                files_y = 18;

            if (files_y > SCREEN_HEIGHT - FILES_HEIGHT)
                files_y = SCREEN_HEIGHT - FILES_HEIGHT;

            redraw_all();
        }

        /*
         * ONLY a real press can interact with Files.
         */
        if (left_pressed && files_click_armed)
        {
            /*
             * Close button.
             */
            if (mouse_x >= files_x + FILES_WIDTH - 22 &&
                mouse_x <= files_x + FILES_WIDTH - 3 &&
                mouse_y >= files_y + 1 &&
                mouse_y <= files_y + 15)
            {
                files_open = 0;
                files_dragging = 0;
                files_click_armed = 0;

                redraw_all();
            }

            /*
             * Title bar.
             */
            else if (mouse_x >= files_x &&
                     mouse_x < files_x + FILES_WIDTH &&
                     mouse_y >= files_y &&
                     mouse_y < files_y + 16)
            {
                files_dragging = 1;

                files_drag_offset_x =
                    mouse_x - files_x;

                files_drag_offset_y =
                    mouse_y - files_y;

                files_click_armed = 0;
            }

            /*
             * Files contents.
             */
            else
            {
                /*
                 * Rebuild the visible entry list.
                 */
                files_entry_count =
                    matrixfs_list(
                        files_current_dir,
                        files_entries,
                        16
                    );

                /*
                 * BACK while inside a directory.
                 */
                if (!string_equal(files_current_dir, "/") &&
                    mouse_x >= files_x &&
                    mouse_x < files_x + 100 &&
                    mouse_y >= files_y + 20 &&
                    mouse_y < files_y + 43)
                {
                    files_click_armed = 0;
                    files_current_dir = "/";
                    files_viewing_file = 0;
                    files_viewed_entry = -1;
                    files_selected_entry = -1;

                    redraw_all();
                }

                /*
                 * File view BACK.
                 */
                else if (files_viewing_file &&
                         mouse_x >= files_x &&
                         mouse_x < files_x + 100 &&
                         mouse_y >= files_y + 72 &&
                         mouse_y < files_y + 92)
                {
                    files_click_armed = 0;
                    files_viewing_file = 0;
                    files_viewed_entry = -1;

                    redraw_all();
                }

                /*
                 * Entry click.
                 */
                else if (mouse_x >= files_x + 6 &&
                         mouse_x < files_x + 58 &&
                         mouse_y >= files_y + FILES_HEIGHT - 24 &&
                         mouse_y < files_y + FILES_HEIGHT - 6)
                {
                    files_click_armed = 0;

                    matrixfs_create_file(
                        files_current_dir,
                        "NEWFILE.TXT",
                        "NEW MATRIXOS FILE"
                    );

                    files_selected_entry =
                        matrixfs_find(
                            files_current_dir,
                            "NEWFILE.TXT"
                        );

                    redraw_all();
                }

                else if (mouse_x >= files_x + 63 &&
                         mouse_x < files_x + 115 &&
                         mouse_y >= files_y + FILES_HEIGHT - 24 &&
                         mouse_y < files_y + FILES_HEIGHT - 6)
                {
                    files_click_armed = 0;

                    matrixfs_create_directory(
                        files_current_dir,
                        "NEWFOLDER"
                    );

                    files_selected_entry =
                        matrixfs_find(
                            files_current_dir,
                            "NEWFOLDER"
                        );

                    redraw_all();
                }

                else if (mouse_x >= files_x + 120 &&
                         mouse_x < files_x + 172 &&
                         mouse_y >= files_y + FILES_HEIGHT - 24 &&
                         mouse_y < files_y + FILES_HEIGHT - 6)
                {
                    files_click_armed = 0;

                    if (files_selected_entry >= 0)
                    {
                        matrixfs_rename(
                            files_selected_entry,
                            matrixfs_is_directory(files_selected_entry)
                                ? "RENAMED"
                                : "RENAMED.TXT"
                        );
                    }

                    redraw_all();
                }

                else if (mouse_x >= files_x + 177 &&
                         mouse_x < files_x + 223 &&
                         mouse_y >= files_y + FILES_HEIGHT - 24 &&
                         mouse_y < files_y + FILES_HEIGHT - 6)
                {
                    files_click_armed = 0;

                    if (files_selected_entry >= 0)
                    {
                        matrixfs_delete(files_selected_entry);
                        files_selected_entry = -1;
                    }

                    redraw_all();
                }

                /* Entry click. */
                else if (!files_viewing_file)
                {
                    for (int i = 0;
                         i < files_entry_count;
                         i++)
                    {
                        int entry = files_entries[i];

                        int row_y = files_y + FILES_LIST_TOP +
                                    (i * FILES_ROW_HEIGHT);

                        /* Same cut-off as draw_files_window(). */
                        if (row_y + 12 >= files_y + FILES_HEIGHT - 28)
                            break;

                        if (mouse_x < files_x + 7 ||
                            mouse_x >= files_x + FILES_WIDTH - 7)
                            continue;

                        if (mouse_y < row_y - 3 ||
                            mouse_y >= row_y + FILES_ROW_HEIGHT - 3)
                            continue;

                        /*
                         * Consume this press immediately.
                         */
                        files_click_armed = 0;

                        /*
                         * First click selects (so RENAME / DEL
                         * know what to act on). Clicking the
                         * selected entry again opens it.
                         */
                        if (entry != files_selected_entry)
                        {
                            files_selected_entry = entry;
                        }
                        else if (matrixfs_is_directory(entry))
                        {
                            files_current_dir =
                                matrixfs_name(entry);

                            files_viewing_file = 0;
                            files_viewed_entry = -1;
                            files_selected_entry = -1;
                        }
                        else
                        {
                            files_viewing_file = 1;
                            files_viewed_entry = entry;
                        }

                        redraw_all();
                        break;
                    }
                }
            }
        }
    }

    /*
     * =====================================================
     * OPEN FILES FROM DESKTOP
     * =====================================================
     *
     * This is outside the Files window so that the
     * launch click cannot also activate a Files entry.
     */
    if (!files_open &&
        !terminal_open &&
        left_pressed &&
        mouse_x >= 100 &&
        mouse_x < 142 &&
        mouse_y >= 35 &&
        mouse_y < 67)
    {
        files_open = 1;
        files_dragging = 0;

        /*
         * Consume the launch click.
         */
        files_click_armed = 0;

        redraw_all();
    }

    /*
     * =====================================================
     * TERMINAL
     * =====================================================
     */

    if (terminal_open)
    {
        /*
         * Drag Terminal.
         */
        if ((buttons & 1) && terminal_dragging)
        {
            restore_cursor_background();

            terminal_x =
                mouse_x - terminal_drag_offset_x;

            terminal_y =
                mouse_y - terminal_drag_offset_y;

            if (terminal_x < 0)
                terminal_x = 0;

            if (terminal_x > SCREEN_WIDTH - 270)
                terminal_x = SCREEN_WIDTH - 270;

            if (terminal_y < 18)
                terminal_y = 18;

            if (terminal_y > SCREEN_HEIGHT - 140)
                terminal_y = SCREEN_HEIGHT - 140;

            redraw_all();
        }

        /*
         * Terminal controls only react to a real press.
         */
        if (left_pressed)
        {
            /*
             * Close Terminal.
             */
            if (mouse_x >= terminal_x + 250 &&
                mouse_x <= terminal_x + 267 &&
                mouse_y >= terminal_y + 1 &&
                mouse_y <= terminal_y + 15)
            {
                terminal_open = 0;
                terminal_dragging = 0;

                redraw_all();
            }

            /*
             * Terminal title bar.
             */
            else if (mouse_x >= terminal_x &&
                     mouse_x < terminal_x + 270 &&
                     mouse_y >= terminal_y &&
                     mouse_y < terminal_y + 16)
            {
                terminal_dragging = 1;

                terminal_drag_offset_x =
                    mouse_x - terminal_x;

                terminal_drag_offset_y =
                    mouse_y - terminal_y;
            }
        }
    }

    /*
     * Open Terminal from desktop.
     *
     * Files gets checked first above, so these
     * desktop icons do not share the same click.
     */
    if (!files_open &&
        !terminal_open &&
        left_pressed &&
        mouse_x >= 20 &&
        mouse_x < 62 &&
        mouse_y >= 35 &&
        mouse_y < 67)
    {
        terminal_open = 1;

        terminal_length = 0;
        terminal_input[0] = 0;

        clear_output();

        redraw_all();
    }

    /*
     * The current packet becomes the previous state
     * ONLY after every click decision has been made.
     */
    previous_mouse_buttons = buttons;
    mouse_buttons = buttons;

    return 1;
}

/* =========================
   ACCOUNT SETUP + PASSWORD LOGIN
   ========================= */

/* Defined further down with the splash and guest screens. */
static void draw_logo_centered(int y);
static void discard_input(void);
static void guest_login_screen(void);

#define FIELD_X 90
#define FIELD_W 140
#define FIELD_H 14
#define FIELD_VISIBLE ((FIELD_W - 8) / 6)

struct text_field
{
    const char *label;
    char text[ACCOUNT_PASSWORD_MAX + 1];
    int max;
    int masked;
    int y;
};

struct button
{
    const char *label;
    int x, y, w, h;
};

static int text_length(const char *s)
{
    int n = 0;

    while (s[n])
        n++;

    return n;
}

static void draw_night_background(void)
{
    for (int y = 0; y < SCREEN_HEIGHT; y++)
    {
        graphics_rectangle(
            0, y, SCREEN_WIDTH, 1,
            (unsigned char)(NIGHT_BASE + y * 16 / SCREEN_HEIGHT)
        );
    }
}

static void draw_field(const struct text_field *f, int focused)
{
    int length = text_length(f->text);
    int first = length > FIELD_VISIBLE ? length - FIELD_VISIBLE : 0;

    if (f->label)
        draw_text(FIELD_X, f->y - 10, f->label, LIGHT_GRAY);

    graphics_rectangle(FIELD_X - 2, f->y - 2, FIELD_W + 4, FIELD_H + 4,
                       focused ? LIGHT_BLUE : GRAY);
    graphics_rectangle(FIELD_X, f->y, FIELD_W, FIELD_H, WHITE);

    for (int i = first; i < length; i++)
    {
        draw_char(FIELD_X + 4 + (i - first) * 6, f->y + 4,
                  f->masked ? '*' : f->text[i], BLACK);
    }

    if (focused)
    {
        graphics_rectangle(FIELD_X + 4 + (length - first) * 6, f->y + 3,
                           5, 8, BLACK);
    }
}

static void draw_button(const struct button *b)
{
    int over = mouse_x >= b->x && mouse_x < b->x + b->w &&
               mouse_y >= b->y && mouse_y < b->y + b->h;

    graphics_rectangle(b->x, b->y, b->w, b->h, over ? LIGHT_GRAY : WHITE);
    draw_text(b->x + (b->w - text_width(b->label, 1)) / 2,
              b->y + (b->h - 7) / 2, b->label, BLACK);
}

static int point_in(int x, int y, int w, int h)
{
    return mouse_x >= x && mouse_x < x + w &&
           mouse_y >= y && mouse_y < y + h;
}

/*
 * Feed one typed character to the form.
 * Returns 1 when the user pressed Enter on the last field.
 */
static int form_key(struct text_field *fields, int count, int *focus, char c)
{
    struct text_field *f = &fields[*focus];
    int length = text_length(f->text);

    account_add_entropy(timer_ticks() * 31 + (unsigned char)c);

    if (c == '\n')
    {
        if (*focus == count - 1)
            return 1;

        (*focus)++;
    }
    else if (c == '\t')
    {
        *focus = (*focus + 1) % count;
    }
    else if (c == '\b')
    {
        if (length > 0)
            f->text[length - 1] = 0;
    }
    else if (c >= ' ' && c != 27 && length < f->max)
    {
        f->text[length] = c;
        f->text[length + 1] = 0;
    }

    return 0;
}

/*
 * Handle mouse input for a form. Moves the cursor, focuses a field
 * when clicked, and returns 1 if the button was clicked.
 */
static int form_mouse(struct text_field *fields, int count, int *focus,
                      const struct button *b, int *changed)
{
    int dx, dy;
    unsigned char buttons;
    int clicked = 0;

    while (mouse_get_packet(&dx, &dy, &buttons))
    {
        account_add_entropy((unsigned int)(dx * 7 + dy * 13) ^ timer_ticks());

        if (dx || dy)
        {
            int was_over = point_in(b->x, b->y, b->w, b->h);
            move_cursor(dx, dy);

            if (point_in(b->x, b->y, b->w, b->h) != was_over)
                *changed = 1;
        }

        int pressed = (buttons & 1) && !(mouse_buttons & 1);
        mouse_buttons = buttons;

        if (!pressed)
            continue;

        if (point_in(b->x, b->y, b->w, b->h))
            clicked = 1;

        for (int i = 0; i < count; i++)
        {
            if (point_in(FIELD_X - 2, fields[i].y - 2, FIELD_W + 4, FIELD_H + 4))
            {
                *focus = i;
                *changed = 1;
            }
        }
    }

    return clicked;
}

static void clear_text(char *text, int size)
{
    for (int i = 0; i < size; i++)
        text[i] = 0;
}

static int valid_username(const char *name)
{
    if (!name[0])
        return 0;

    for (int i = 0; name[i]; i++)
    {
        char c = name[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 0;
    }

    return 1;
}

/* ---------- first boot: create an account ---------- */

static void draw_setup_screen(struct text_field *fields, int focus,
                              const struct button *b, const char *message)
{
    draw_night_background();

    graphics_image((SCREEN_WIDTH - LOGO_MEDIUM_WIDTH) / 2, 6,
                   LOGO_MEDIUM_WIDTH, LOGO_MEDIUM_HEIGHT, logo_medium);

    draw_text_centered(44, "WELCOME TO MATRIXOS", WHITE, 1);
    draw_text_centered(54, "CREATE YOUR ACCOUNT", LIGHT_GRAY, 1);

    for (int i = 0; i < 3; i++)
        draw_field(&fields[i], i == focus);

    draw_button(b);

    if (message)
        draw_text_centered(190, message, LIGHT_RED, 1);
}

static void setup_screen(void)
{
    struct text_field fields[3] = {
        { "USERNAME", "", ACCOUNT_NAME_MAX, 0, 76 },
        { "PASSWORD", "", ACCOUNT_PASSWORD_MAX, 1, 104 },
        { "CONFIRM PASSWORD", "", ACCOUNT_PASSWORD_MAX, 1, 132 },
    };
    struct button create = { "CREATE ACCOUNT", 105, 160, 110, 16 };
    const char *message = 0;
    int focus = 0;
    int redraw = 1;

    for (;;)
    {
        int submit = 0;
        char c;

        if (form_mouse(fields, 3, &focus, &create, &redraw))
            submit = 1;

        while ((c = keyboard_get_char()))
        {
            if (form_key(fields, 3, &focus, c))
                submit = 1;
            redraw = 1;
        }

        if (submit)
        {
            redraw = 1;

            if (!valid_username(fields[0].text))
            {
                message = "USERNAME: LETTERS AND NUMBERS ONLY";
                focus = 0;
            }
            else if (text_length(fields[1].text) < 4)
            {
                message = "PASSWORD NEEDS 4 OR MORE CHARACTERS";
                focus = 1;
            }
            else if (!string_equal(fields[1].text, fields[2].text))
            {
                message = "PASSWORDS DON'T MATCH";
                clear_text(fields[2].text, sizeof(fields[2].text));
                focus = 2;
            }
            else
            {
                draw_setup_screen(fields, -1, &create, 0);
                draw_text_centered(190, "CREATING ACCOUNT...", WHITE, 1);
                graphics_present();

                if (account_create(fields[0].text, fields[1].text))
                {
                    clear_text(fields[1].text, sizeof(fields[1].text));
                    clear_text(fields[2].text, sizeof(fields[2].text));
                    return;
                }

                message = "COULDN'T SAVE THE ACCOUNT TO DISK";
            }
        }

        if (update_clock())
            redraw = 1;

        if (redraw)
        {
            draw_setup_screen(fields, focus, &create, message);
            graphics_present();
            redraw = 0;
        }
        else
        {
            cpu_idle();
        }
    }
}

/* ---------- every boot after that: password ---------- */

static void draw_password_screen(struct text_field *field,
                                 const struct button *b, const char *message)
{
    draw_night_background();
    draw_text_centered(6, clock_text, WHITE, 2);
    draw_logo_centered(26);
    draw_text_centered(100, account_username(), WHITE, 1);

    draw_field(field, 1);
    draw_button(b);

    if (message)
        draw_text_centered(158, message, LIGHT_RED, 1);

    draw_text_centered(182, "TYPE YOUR PASSWORD AND PRESS ENTER", LIGHT_GRAY, 1);
}

static void password_login_screen(void)
{
    struct text_field field = { 0, "", ACCOUNT_PASSWORD_MAX, 1, 114 };
    struct button login = { "LOG IN", 120, 136, 80, 16 };
    const char *message = 0;
    int focus = 0;
    int redraw = 1;

    update_clock();

    for (;;)
    {
        int submit = 0;
        char c;

        if (form_mouse(&field, 1, &focus, &login, &redraw))
            submit = 1;

        while ((c = keyboard_get_char()))
        {
            if (form_key(&field, 1, &focus, c))
                submit = 1;
            redraw = 1;
        }

        if (submit)
        {
            draw_password_screen(&field, &login, 0);
            draw_text_centered(158, "CHECKING...", WHITE, 1);
            graphics_present();

            int ok = account_check_password(field.text);
            clear_text(field.text, sizeof(field.text));

            if (ok)
                return;

            message = "WRONG PASSWORD - TRY AGAIN";
            timer_sleep(TIMER_HZ / 2);      /* slow down guessing */
            discard_input();
            redraw = 1;
        }

        if (update_clock())
            redraw = 1;

        if (redraw)
        {
            draw_password_screen(&field, &login, message);
            graphics_present();
            redraw = 0;
        }
        else
        {
            cpu_idle();
        }
    }
}

static void login(void)
{
    mouse_x = SCREEN_WIDTH / 2;
    mouse_y = SCREEN_HEIGHT / 2;
    cursor_show(mouse_x, mouse_y);

    if (!account_persistent())
        guest_login_screen();
    else if (!account_exists())
        setup_screen();
    else
        password_login_screen();
}


/* =========================
   PANIC SCREEN
   ========================= */

static void format_hex(char *out, unsigned int value)
{
    static const char hex[] = "0123456789ABCDEF";

    out[0] = '0';
    out[1] = 'X';

    for (int i = 0; i < 8; i++)
        out[2 + i] = hex[(value >> (28 - i * 4)) & 0xF];

    out[10] = 0;
}

/*
 * Something went badly wrong (a CPU exception). Show what happened
 * instead of silently rebooting or freezing.
 */
void kernel_panic(const char *message, unsigned int code)
{
    char address[11];

    __asm__ volatile ("cli");

    format_hex(address, code);

    graphics_clear(RED);
    draw_text_centered(60, "MATRIXOS STOPPED", WHITE, 2);
    draw_text_centered(95, message, WHITE, 1);
    draw_text_centered(110, "AT", WHITE, 1);
    draw_text_centered(122, address, WHITE, 1);
    draw_text_centered(160, "RESTART YOUR COMPUTER", WHITE, 1);

    cursor_hide();
    graphics_present();

    for (;;)
        __asm__ volatile ("cli; hlt");
}


/* =========================
   BOOT SPLASH
   ========================= */

static void draw_logo_centered(int y)
{
    graphics_image(
        (SCREEN_WIDTH - LOGO_LARGE_WIDTH) / 2,
        y,
        LOGO_LARGE_WIDTH,
        LOGO_LARGE_HEIGHT,
        logo_large
    );
}

/* Throw away any keys or clicks made while we weren't listening. */
static void discard_input(void)
{
    int dx, dy;
    unsigned char buttons;

    while (keyboard_get_char())
        ;

    while (mouse_get_packet(&dx, &dy, &buttons))
        mouse_buttons = buttons;
}

/*
 * Black screen, the MatrixOS logo fading in, and a loading bar.
 */
static void boot_splash(void)
{
    unsigned int start = timer_ticks();
    int last_fill = -1;

    graphics_logo_brightness(0);

    graphics_clear(BLACK);
    draw_logo_centered(42);
    draw_text_centered(124, "MATRIXOS", WHITE, 1);
    graphics_rectangle(109, 145, 102, 6, GRAY);
    graphics_rectangle(110, 146, 100, 4, BLACK);
    graphics_present();

    for (;;)
    {
        unsigned int elapsed = timer_ticks() - start;

        if (elapsed > SPLASH_TICKS)
            elapsed = SPLASH_TICKS;

        /* Logo fades in over the first 40% of the splash. */
        int fade = (int)(elapsed * 100 / (SPLASH_TICKS * 2 / 5));
        graphics_logo_brightness(fade > 100 ? 100 : fade);

        int fill = (int)(elapsed * 100 / SPLASH_TICKS);

        if (fill != last_fill)
        {
            graphics_rectangle(110, 146, fill, 4, WHITE);
            graphics_present();
            last_fill = fill;
        }

        if (elapsed >= SPLASH_TICKS)
            break;

        cpu_idle();
    }

    timer_sleep(TIMER_HZ / 4);
    discard_input();
}


/* =========================
   LOGIN SCREEN
   ========================= */

#define LOGIN_BUTTON_X 120
#define LOGIN_BUTTON_Y 136
#define LOGIN_BUTTON_W 80
#define LOGIN_BUTTON_H 16

static void draw_login_screen(int button_hover)
{
    /* Night-sky gradient, dark at the top. */
    for (int y = 0; y < SCREEN_HEIGHT; y++)
    {
        graphics_rectangle(
            0, y, SCREEN_WIDTH, 1,
            (unsigned char)(NIGHT_BASE + y * 16 / SCREEN_HEIGHT)
        );
    }

    draw_text_centered(10, clock_text, WHITE, 2);
    draw_logo_centered(36);
    draw_text_centered(116, "GUEST", WHITE, 1);

    graphics_rectangle(
        LOGIN_BUTTON_X, LOGIN_BUTTON_Y,
        LOGIN_BUTTON_W, LOGIN_BUTTON_H,
        button_hover ? LIGHT_GRAY : WHITE
    );

    draw_text_centered(LOGIN_BUTTON_Y + 5, "LOG IN", BLACK, 1);
    draw_text_centered(166, "NO DISK FOUND: GUEST MODE", LIGHT_GRAY, 1);
    draw_text_centered(178, "FILES WON'T BE SAVED", LIGHT_GRAY, 1);
}

static int mouse_over_login_button(void)
{
    return mouse_x >= LOGIN_BUTTON_X &&
           mouse_x < LOGIN_BUTTON_X + LOGIN_BUTTON_W &&
           mouse_y >= LOGIN_BUTTON_Y &&
           mouse_y < LOGIN_BUTTON_Y + LOGIN_BUTTON_H;
}

/* No disk: nowhere to keep an account, so log in as a guest. */
static void guest_login_screen(void)
{
    int hover = mouse_over_login_button();

    update_clock();
    draw_login_screen(hover);
    graphics_present();
    draw_cursor();

    for (;;)
    {
        int dx, dy;
        unsigned char buttons;
        int redraw = 0;
        int logged_in = 0;
        char c;

        while (mouse_get_packet(&dx, &dy, &buttons))
        {
            if (dx || dy)
                move_cursor(dx, dy);

            int pressed = (buttons & 1) && !(mouse_buttons & 1);
            mouse_buttons = buttons;

            if (pressed && mouse_over_login_button())
                logged_in = 1;
        }

        while ((c = keyboard_get_char()))
        {
            if (c == '\n')
                logged_in = 1;
        }

        if (logged_in)
            return;

        if (mouse_over_login_button() != hover)
        {
            hover = !hover;
            redraw = 1;
        }

        if (update_clock())
            redraw = 1;

        if (redraw)
        {
            draw_login_screen(hover);
            graphics_present();
        }
        else
        {
            cpu_idle();
        }
    }
}


/* =========================
   KERNEL
   ========================= */

static void run_desktop(void);

void kernel_main(void)
{
    graphics_init();

    /*
     * Interrupts stay off until every handler is installed. The mouse
     * is set up first because it talks to the PS/2 controller by
     * polling.
     */
    interrupts_init();
    timer_init();
    keyboard_init();
    mouse_init();
    memory_init();          /* before anything calls kmalloc */
    ata_init();
    matrixfs_init();        /* loads saved files from disk */
    account_load();

    __asm__ volatile ("sti");

    boot_splash();

    for (;;)
    {
        login();
        run_desktop();      /* returns when the user logs out */
    }
}

static void run_desktop(void)
{
    terminal_open = 0;

    files_open = 0;
    files_x = 45;
    files_y = 30;
    files_dragging = 0;

    files_current_dir = "/";
    files_viewing_file = 0;
    files_viewed_entry = -1;
    files_click_armed = 0;
    files_selected_entry = -1;
    previous_mouse_buttons = 0;

    terminal_x = 25;
    terminal_y = 25;

    terminal_dragging = 0;

    terminal_length = 0;
    terminal_input[0] = 0;

    clear_output();

    terminal_dir = "/";
    logout_requested = 0;
    mouse_buttons = 0;

    render_desktop();

    while (!logout_requested)
    {
        char c;

        /* Handle every mouse packet that arrived. */
        while (handle_mouse())
            ;

        /* ...and every key press. */
        while ((c = keyboard_get_char()))
        {
            if (!terminal_open)
                continue;

            if (c == '\b')
            {
                if (terminal_length > 0)
                {
                    terminal_length--;
                    terminal_input[terminal_length] = 0;
                }
            }
            else if (c == '\n')
            {
                terminal_command();

                terminal_length = 0;
                terminal_input[0] = 0;
            }
            else if (c >= ' ' && terminal_length < TERMINAL_MAX_INPUT)
            {
                terminal_input[terminal_length] = c;
                terminal_length++;
                terminal_input[terminal_length] = 0;
            }

            redraw_all();
        }

        if (update_clock())
            redraw_all();

        if (needs_redraw)
            render_desktop();
        else
            cpu_idle();     /* nothing to do: sleep until an interrupt */
    }
}
