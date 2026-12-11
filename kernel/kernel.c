// MatrixOS Kernel
// Version 2.8 - Proper Mouse Cursor

#define SCREEN_WIDTH 320
#define SCREEN_HEIGHT 200

#define BLUE 1
#define WHITE 15
#define BLACK 0
#define LIGHT_BLUE 9
#define GREEN 10
#define RED 4
#define GRAY 8

#define CURSOR_WIDTH 9
#define CURSOR_HEIGHT 9

/*
 * VGA Mode 13h framebuffer.
 *
 * We use this directly for the cursor backing buffer.
 */
volatile unsigned char *framebuffer =
    (unsigned char *)0xA0000;

extern void graphics_put_pixel(
    int x,
    int y,
    unsigned char color
);

extern void graphics_clear(
    unsigned char color
);

extern void graphics_rectangle(
    int x,
    int y,
    int width,
    int height,
    unsigned char color
);

extern char keyboard_get_char(void);

extern void mouse_init(void);

extern int mouse_get_packet(
    int *dx,
    int *dy,
    unsigned char *buttons
);

extern void matrixfs_init(void);

extern int matrixfs_list(
    const char *parent,
    int *results,
    int max_results
);

extern int matrixfs_is_directory(int index);

extern const char *matrixfs_name(int index);

extern const char *matrixfs_read(int index);

extern int matrixfs_find(
    const char *parent,
    const char *name
);

extern int matrixfs_create_file(
    const char *parent,
    const char *name,
    const char *data
);

extern int matrixfs_create_directory(
    const char *parent,
    const char *name
);

extern int matrixfs_delete(int index);

extern int matrixfs_rename(
    int index,
    const char *new_name
);

extern int matrixfs_find_directory(const char *name);

extern const char *matrixfs_parent(int index);

extern int matrixfs_write(
    int index,
    const char *data
);

extern int matrixfs_size(int index);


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

static void draw_char(
    int x,
    int y,
    char c,
    unsigned char color
)
{
    const unsigned char *g = 0;

    if (c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');

    if (c >= 'A' && c <= 'Z')
        g = font[c - 'A'];
    else if (c >= '0' && c <= '9')
        g = digits[c - '0'];

    if (g)
    {
        for (int row = 0; row < 7; row++)
        {
            for (int col = 0; col < 5; col++)
            {
                if (g[row] & (1 << (4 - col)))
                {
                    graphics_put_pixel(
                        x + col,
                        y + row,
                        color
                    );
                }
            }
        }
    }
    else if (c == '-')
    {
        graphics_rectangle(
            x,
            y + 3,
            5,
            1,
            color
        );
    }
    else if (c == '_')
    {
        graphics_rectangle(
            x,
            y + 6,
            5,
            1,
            color
        );
    }
    else if (c == '>')
    {
        graphics_put_pixel(x, y + 1, color);
        graphics_put_pixel(x + 1, y + 2, color);
        graphics_put_pixel(x + 2, y + 3, color);
        graphics_put_pixel(x + 1, y + 4, color);
        graphics_put_pixel(x, y + 5, color);
    }
    else if (c == ':')
    {
        graphics_rectangle(
            x + 2,
            y + 2,
            2,
            2,
            color
        );

        graphics_rectangle(
            x + 2,
            y + 5,
            2,
            2,
            color
        );
    }
    else if (c == '/')
    {
        graphics_put_pixel(x + 4, y + 1, color);
        graphics_put_pixel(x + 3, y + 2, color);
        graphics_put_pixel(x + 3, y + 3, color);
        graphics_put_pixel(x + 2, y + 4, color);
        graphics_put_pixel(x + 1, y + 5, color);
        graphics_put_pixel(x + 1, y + 6, color);
    }
    else if (c == '.')
    {
        graphics_rectangle(
            x + 2,
            y + 6,
            2,
            1,
            color
        );
    }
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

static int browser_open = 0;
static int browser_section = 0;
static int browser_tabs = 1;

static int files_create_unique_folder(const char *parent)
{
    int entry = matrixfs_create_directory(parent, "NEWFOLDER");

    if (entry >= 0)
        return entry;

    for (int suffix = 1; suffix <= 9; suffix++)
    {
        char name[11] = "NEWFOLDER";
        int length = 9;
        name[length++] = (char)('0' + suffix);
        name[length] = 0;

        entry = matrixfs_create_directory(parent, name);
        if (entry >= 0)
            return entry;
    }

    return -1;
}

static int terminal_open = 0;

static int terminal_x = 25;
static int terminal_y = 25;

static int terminal_dragging = 0;

static int terminal_drag_offset_x = 0;
static int terminal_drag_offset_y = 0;

static char terminal_input[64];
static int terminal_length = 0;


/* Terminal output: 41 characters fit across the terminal body. */
#define TERMINAL_COLUMNS 41
#define TERMINAL_OUTPUT_LINES 5

static char output_lines[TERMINAL_OUTPUT_LINES][TERMINAL_COLUMNS + 1];
static int output_count = 0;

/* Terminal working directory: "/" or a directory name. */
static char terminal_dir[32] = "/";


/* =========================
   MOUSE STATE
   ========================= */

static int mouse_x = 160;
static int mouse_y = 100;

static unsigned char mouse_buttons = 0;
static unsigned char previous_mouse_buttons = 0;


/*
 * Cursor backing store.
 *
 * Before drawing the cursor, we save the
 * pixels underneath it.
 *
 * Before moving it, we restore those pixels.
 */
static unsigned char cursor_background[
    CURSOR_WIDTH * CURSOR_HEIGHT
];

static int cursor_visible = 0;


/* =========================
   CURSOR BACKGROUND
   ========================= */

static void save_cursor_background(void)
{
    for (int y = 0; y < CURSOR_HEIGHT; y++)
    {
        for (int x = 0; x < CURSOR_WIDTH; x++)
        {
            int px = mouse_x + x;
            int py = mouse_y + y;

            if (px >= 0 &&
                px < SCREEN_WIDTH &&
                py >= 0 &&
                py < SCREEN_HEIGHT)
            {
                cursor_background[
                    y * CURSOR_WIDTH + x
                ] =
                    framebuffer[
                        py * SCREEN_WIDTH + px
                    ];
            }
            else
            {
                cursor_background[
                    y * CURSOR_WIDTH + x
                ] = BLACK;
            }
        }
    }
}

static void restore_cursor_background(void)
{
    if (!cursor_visible)
        return;

    for (int y = 0; y < CURSOR_HEIGHT; y++)
    {
        for (int x = 0; x < CURSOR_WIDTH; x++)
        {
            int px = mouse_x + x;
            int py = mouse_y + y;

            if (px >= 0 &&
                px < SCREEN_WIDTH &&
                py >= 0 &&
                py < SCREEN_HEIGHT)
            {
                framebuffer[
                    py * SCREEN_WIDTH + px
                ] =
                    cursor_background[
                        y * CURSOR_WIDTH + x
                    ];
            }
        }
    }

    cursor_visible = 0;
}


/* =========================
   CURSOR
   ========================= */

static void draw_cursor(void)
{
    save_cursor_background();

    /*
     * Arrow cursor.
     */
    for (int i = 0; i < 9; i++)
    {
        graphics_put_pixel(
            mouse_x,
            mouse_y + i,
            WHITE
        );

        if (i < 6)
        {
            graphics_put_pixel(
                mouse_x + i,
                mouse_y + i,
                WHITE
            );
        }
    }

    cursor_visible = 1;
}


/* =========================
   OUTPUT
   ========================= */

static void clear_output(void)
{
    for (int i = 0; i < TERMINAL_OUTPUT_LINES; i++)
        output_lines[i][0] = 0;

    output_count = 0;
}

static int text_length(const char *text)
{
    int length = 0;

    while (text[length])
        length++;

    return length;
}

static void copy_name(char *destination, const char *source, int max)
{
    int i = 0;

    while (source[i] && i < max - 1)
    {
        destination[i] = source[i];
        i++;
    }

    destination[i] = 0;
}

/* Print text, wrapping onto the next lines; text past the last line is dropped. */
static void terminal_print(const char *text)
{
    do
    {
        char *line;
        int i = 0;

        if (output_count >= TERMINAL_OUTPUT_LINES)
            return;

        line = output_lines[output_count++];

        while (text[i] && i < TERMINAL_COLUMNS)
        {
            line[i] = text[i];
            i++;
        }

        line[i] = 0;
        text += i;
    } while (*text);
}

/* Print a message followed by a name, e.g. "NOT FOUND: X". */
static void terminal_print2(const char *message, const char *name)
{
    char line[TERMINAL_COLUMNS + 1];
    int length = 0;

    while (*message && length < TERMINAL_COLUMNS)
        line[length++] = *message++;

    while (*name && length < TERMINAL_COLUMNS)
        line[length++] = *name++;

    line[length] = 0;
    terminal_print(line);
}


/* =========================
   TERMINAL WORKING DIRECTORY
   ========================= */

static int terminal_at_root(void)
{
    return string_equal(terminal_dir, "/");
}

/* The folder may have been deleted or renamed from the Files window. */
static void terminal_check_dir(void)
{
    if (!terminal_at_root() &&
        matrixfs_find_directory(terminal_dir) < 0)
    {
        copy_name(terminal_dir, "/", sizeof(terminal_dir));
    }
}

/* Prompt shown before the input: "/ >" or "DOCUMENTS >". */
static void terminal_prompt(char *prompt)
{
    int length = 0;
    const char *dir = terminal_dir;

    while (*dir && length < 20)
        prompt[length++] = *dir++;

    prompt[length++] = ' ';
    prompt[length++] = '>';
    prompt[length] = 0;
}

/* How many characters fit after the prompt on one line. */
static int terminal_max_input(void)
{
    char prompt[24];
    int max;

    terminal_prompt(prompt);
    max = TERMINAL_COLUMNS - text_length(prompt) - 2;

    if (max > 63)
        max = 63;

    if (max < 1)
        max = 1;

    return max;
}


/* =========================
   TERMINAL COMMANDS
   ========================= */

static char command_buffer[64];

static void skip_spaces(char **cursor)
{
    while (**cursor == ' ')
        (*cursor)++;
}

/* Cut the next space-separated word out of the buffer. */
static char *next_word(char **cursor)
{
    char *start;

    skip_spaces(cursor);
    start = *cursor;

    while (**cursor && **cursor != ' ')
        (*cursor)++;

    if (**cursor)
    {
        **cursor = 0;
        (*cursor)++;
    }

    return start;
}

static void command_ls(const char *name)
{
    const char *target = terminal_dir;
    int entries[16];
    int count;
    char line[TERMINAL_COLUMNS + 1];
    int length = 0;

    if (name[0])
    {
        int index = matrixfs_find(terminal_dir, name);

        if (index < 0 || !matrixfs_is_directory(index))
        {
            terminal_print2("NO SUCH FOLDER: ", name);
            return;
        }

        target = matrixfs_name(index);
    }

    count = matrixfs_list(target, entries, 16);

    if (count == 0)
    {
        terminal_print("EMPTY");
        return;
    }

    for (int i = 0; i < count; i++)
    {
        const char *entry = matrixfs_name(entries[i]);
        int directory = matrixfs_is_directory(entries[i]);
        int size = text_length(entry) + (directory ? 1 : 0);

        if (length > 0 && length + 2 + size > TERMINAL_COLUMNS)
        {
            line[length] = 0;
            terminal_print(line);
            length = 0;
        }

        if (length > 0)
        {
            line[length++] = ' ';
            line[length++] = ' ';
        }

        while (*entry && length < TERMINAL_COLUMNS)
            line[length++] = *entry++;

        if (directory && length < TERMINAL_COLUMNS)
            line[length++] = '/';
    }

    line[length] = 0;
    terminal_print(line);
}

static void command_cd(const char *name)
{
    int index;

    if (!name[0] || string_equal(name, "/"))
    {
        copy_name(terminal_dir, "/", sizeof(terminal_dir));
        return;
    }

    if (string_equal(name, ".."))
    {
        if (!terminal_at_root())
        {
            index = matrixfs_find_directory(terminal_dir);
            copy_name(
                terminal_dir,
                index >= 0 ? matrixfs_parent(index) : "/",
                sizeof(terminal_dir)
            );
        }

        return;
    }

    index = matrixfs_find(terminal_dir, name);

    if (index < 0)
        terminal_print2("NOT FOUND: ", name);
    else if (!matrixfs_is_directory(index))
        terminal_print2("NOT A FOLDER: ", name);
    else
        copy_name(terminal_dir, matrixfs_name(index), sizeof(terminal_dir));
}

static void command_pwd(void)
{
    const char *parts[16];
    int depth = 0;
    const char *current = terminal_dir;
    char path[TERMINAL_COLUMNS + 1];
    int length = 0;

    while (!string_equal(current, "/") && current[0] && depth < 16)
    {
        int index = matrixfs_find_directory(current);

        parts[depth++] = current;

        if (index < 0)
            break;

        current = matrixfs_parent(index);
    }

    if (depth == 0)
    {
        terminal_print("/");
        return;
    }

    while (depth > 0 && length < TERMINAL_COLUMNS)
    {
        const char *part = parts[--depth];

        path[length++] = '/';

        while (*part && length < TERMINAL_COLUMNS)
            path[length++] = *part++;
    }

    path[length] = 0;
    terminal_print(path);
}

static void command_cat(const char *name)
{
    int index = matrixfs_find(terminal_dir, name);

    if (!name[0])
        terminal_print("USAGE: CAT NAME");
    else if (index < 0)
        terminal_print2("NOT FOUND: ", name);
    else if (matrixfs_is_directory(index))
        terminal_print2("IS A FOLDER: ", name);
    else if (matrixfs_size(index) == 0)
        terminal_print("EMPTY FILE");
    else
        terminal_print(matrixfs_read(index));
}

static void command_mkdir(const char *name)
{
    if (!name[0])
        terminal_print("USAGE: MKDIR NAME");
    else if (matrixfs_create_directory(terminal_dir, name) >= 0)
        terminal_print2("CREATED FOLDER ", name);
    else
        terminal_print2("CANNOT CREATE ", name);
}

static void command_touch(const char *name)
{
    if (!name[0])
        terminal_print("USAGE: TOUCH NAME");
    else if (matrixfs_find(terminal_dir, name) >= 0)
        terminal_print2("EXISTS: ", name);
    else if (matrixfs_create_file(terminal_dir, name, "") >= 0)
        terminal_print2("CREATED ", name);
    else
        terminal_print2("CANNOT CREATE ", name);
}

static void command_write(const char *name, const char *text)
{
    int index;

    if (!name[0])
    {
        terminal_print("USAGE: WRITE NAME TEXT");
        return;
    }

    index = matrixfs_find(terminal_dir, name);

    if (index < 0)
        index = matrixfs_create_file(terminal_dir, name, text);
    else if (matrixfs_is_directory(index))
        index = -1;
    else if (!matrixfs_write(index, text))
        index = -1;

    if (index >= 0)
        terminal_print2("SAVED ", name);
    else
        terminal_print2("CANNOT WRITE ", name);
}

static void command_rm(const char *name)
{
    int index = matrixfs_find(terminal_dir, name);

    if (!name[0])
    {
        terminal_print("USAGE: RM NAME");
        return;
    }

    if (index < 0)
    {
        terminal_print2("NOT FOUND: ", name);
        return;
    }

    if (!matrixfs_delete(index))
    {
        terminal_print2("CANNOT REMOVE ", name);

        if (matrixfs_is_directory(index))
            terminal_print("FOLDER IS NOT EMPTY OR IS PROTECTED");

        return;
    }

    /* Files may have been showing the folder that was just removed. */
    if (!files_current_dir[0])
        files_current_dir = "/";

    if (files_selected_entry == index)
        files_selected_entry = -1;

    terminal_print2("REMOVED ", name);
}

static void command_mv(const char *name, const char *new_name)
{
    int index = matrixfs_find(terminal_dir, name);

    if (!name[0] || !new_name[0])
        terminal_print("USAGE: MV NAME NEWNAME");
    else if (index < 0)
        terminal_print2("NOT FOUND: ", name);
    else if (matrixfs_rename(index, new_name))
        terminal_print2("RENAMED TO ", new_name);
    else
        terminal_print2("CANNOT RENAME ", name);
}

static void terminal_command(void)
{
    char *cursor = command_buffer;
    char *command;
    char *line;
    char *argument;
    char *rest;
    int i = 0;

    /* Filenames are stored in uppercase, so commands are case-insensitive. */
    while (terminal_input[i] && i < 63)
    {
        char c = terminal_input[i];

        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');

        command_buffer[i++] = c;
    }

    command_buffer[i] = 0;

    clear_output();
    terminal_check_dir();

    command = next_word(&cursor);
    skip_spaces(&cursor);
    line = cursor;

    if (!command[0])
        return;

    if (string_equal(command, "ECHO"))
    {
        terminal_print(line);
        return;
    }

    argument = next_word(&cursor);
    skip_spaces(&cursor);
    rest = cursor;

    if (string_equal(command, "HELP"))
    {
        terminal_print("LS CD PWD CAT MKDIR TOUCH RM MV");
        terminal_print("WRITE NAME TEXT  ECHO TEXT");
        terminal_print("ABOUT CLEAR EXIT");
        terminal_print("CD .. GOES UP  CD / GOES HOME");
    }
    else if (string_equal(command, "ABOUT"))
    {
        terminal_print("MATRIXOS VERSION 2.9");
        terminal_print("MATRIXBOOK DESKTOP");
    }
    else if (string_equal(command, "CLEAR"))
        clear_output();
    else if (string_equal(command, "EXIT"))
        terminal_open = 0;
    else if (string_equal(command, "LS"))
        command_ls(argument);
    else if (string_equal(command, "CD"))
        command_cd(argument);
    else if (string_equal(command, "PWD"))
        command_pwd();
    else if (string_equal(command, "CAT"))
        command_cat(argument);
    else if (string_equal(command, "MKDIR"))
        command_mkdir(argument);
    else if (string_equal(command, "TOUCH"))
        command_touch(argument);
    else if (string_equal(command, "WRITE"))
        command_write(argument, rest);
    else if (string_equal(command, "RM"))
        command_rm(argument);
    else if (string_equal(command, "MV"))
        command_mv(argument, next_word(&rest));
    else
    {
        terminal_print2("UNKNOWN COMMAND: ", command);
        terminal_print("TYPE HELP");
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

static void draw_browser_dot(int cx, int cy, int radius, unsigned char color)
{
    for (int y = -radius; y <= radius; y++)
    {
        for (int x = -radius; x <= radius; x++)
        {
            if (x * x + y * y <= radius * radius)
                graphics_put_pixel(cx + x, cy + y, color);
        }
    }
}

static void draw_browser_window(void)
{
    if (!browser_open)
        return;

    /* A compact, 320x200 take on the Matrix Web reference. */
    graphics_rectangle(2, 19, 316, 179, BLACK);
    graphics_rectangle(3, 20, 314, 176, BLUE);
    graphics_rectangle(3, 20, 314, 1, LIGHT_BLUE);
    graphics_rectangle(3, 20, 1, 176, LIGHT_BLUE);
    graphics_rectangle(316, 20, 1, 176, LIGHT_BLUE);
    graphics_rectangle(3, 39, 314, 1, LIGHT_BLUE);

    /* Browser title and tabs. */
    draw_browser_dot(12, 30, 3, RED);
    draw_browser_dot(22, 30, 3, 14);
    draw_browser_dot(32, 30, 3, GREEN);
    draw_text(43, 26, "M", LIGHT_BLUE);
    draw_text(53, 26, "WEB", WHITE);
    graphics_rectangle(83, 22, 77, 16, LIGHT_BLUE);
    graphics_rectangle(84, 23, 75, 14, BLACK);
    draw_text(89, 27, "NEW TAB", WHITE);
    if (browser_tabs > 1)
    {
        graphics_rectangle(163, 22, 82, 16, GRAY);
        graphics_rectangle(164, 23, 80, 14, BLACK);
        draw_text(169, 27, "MATRIX OS", WHITE);
    }
    graphics_rectangle(251, 27, 9, 1, WHITE);
    graphics_rectangle(255, 23, 1, 9, WHITE);
    draw_browser_dot(306, 29, 3, RED);

    /* Navigation and address bar. */
    graphics_rectangle(7, 43, 35, 15, GRAY);
    graphics_rectangle(8, 44, 33, 13, BLACK);
    graphics_rectangle(18, 49, 9, 1, WHITE);
    graphics_put_pixel(18, 49, WHITE);
    graphics_put_pixel(21, 46, WHITE);
    graphics_put_pixel(21, 52, WHITE);
    graphics_rectangle(49, 43, 253, 15, LIGHT_BLUE);
    graphics_rectangle(50, 44, 251, 13, BLACK);
    draw_text(56, 48, "SEARCH OR ENTER A WEBSITE", WHITE);
    graphics_rectangle(3, 61, 314, 1, LIGHT_BLUE);

    /* Sidebar. */
    graphics_rectangle(4, 62, 68, 133, BLACK);
    graphics_rectangle(5, 63, 66, 131, BLUE);
    if (browser_section == 0)
        graphics_rectangle(7, 67, 62, 13, LIGHT_BLUE);
    else if (browser_section == 1)
        graphics_rectangle(7, 82, 62, 13, LIGHT_BLUE);
    else if (browser_section == 2)
        graphics_rectangle(7, 97, 62, 13, LIGHT_BLUE);
    else if (browser_section == 3)
        graphics_rectangle(7, 112, 62, 13, LIGHT_BLUE);
    draw_text(12, 71, "HOME", WHITE);
    draw_text(12, 86, "BOOKMARKS", WHITE);
    draw_text(12, 101, "HISTORY", WHITE);
    draw_text(12, 116, "DOWNLOADS", WHITE);
    graphics_rectangle(8, 134, 59, 1, GRAY);
    draw_text(11, 140, "TABS", LIGHT_BLUE);
    draw_text(11, 153, "MATRIX OS", WHITE);

    /* Main dashboard, with the blue glass look from the reference. */
    graphics_rectangle(73, 63, 242, 131, BLACK);
    graphics_rectangle(74, 64, 240, 129, BLUE);
    graphics_rectangle(75, 65, 238, 1, LIGHT_BLUE);

    /* Geometric M mark. */
    graphics_rectangle(183, 73, 3, 21, WHITE);
    graphics_rectangle(204, 73, 3, 21, WHITE);
    graphics_put_pixel(187, 76, LIGHT_BLUE);
    graphics_put_pixel(190, 79, LIGHT_BLUE);
    graphics_put_pixel(193, 82, LIGHT_BLUE);
    graphics_put_pixel(196, 79, LIGHT_BLUE);
    graphics_put_pixel(199, 76, LIGHT_BLUE);
    draw_text(163, 98, "MATRIX WEB", WHITE);

    graphics_rectangle(91, 111, 204, 20, LIGHT_BLUE);
    graphics_rectangle(93, 113, 200, 16, BLACK);
    draw_text(102, 118, "SEARCH THE WEB", WHITE);

    /* Quick sites. */
    graphics_rectangle(88, 137, 42, 28, GRAY);
    graphics_rectangle(89, 138, 40, 26, BLACK);
    graphics_rectangle(135, 137, 42, 28, GRAY);
    graphics_rectangle(136, 138, 40, 26, BLACK);
    graphics_rectangle(182, 137, 42, 28, GRAY);
    graphics_rectangle(183, 138, 40, 26, BLACK);
    graphics_rectangle(229, 137, 42, 28, GRAY);
    graphics_rectangle(230, 138, 40, 26, BLACK);
    draw_text(104, 148, "YT", RED);
    draw_text(150, 148, "IG", LIGHT_BLUE);
    draw_text(197, 148, "G", GREEN);
    draw_text(245, 148, "X", WHITE);
    draw_text(88, 169, "YOUTUBE", WHITE);
    draw_text(135, 169, "INSTAGRAM", WHITE);
    draw_text(188, 169, "GMAIL", WHITE);
    draw_text(237, 169, "MATRIX", WHITE);

    /* Dashboard cards. */
    graphics_rectangle(79, 180, 68, 12, LIGHT_BLUE);
    graphics_rectangle(80, 181, 66, 10, BLACK);
    graphics_rectangle(151, 180, 68, 12, LIGHT_BLUE);
    graphics_rectangle(152, 181, 66, 10, BLACK);
    graphics_rectangle(223, 180, 83, 12, LIGHT_BLUE);
    graphics_rectangle(224, 181, 81, 10, BLACK);
    draw_text(83, 183, "82 WEATHER", WHITE);
    draw_text(155, 183, "QUICK LINK", WHITE);
    draw_text(228, 183, "MATRIX NEWS", WHITE);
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
        int row_y = y + 43 + (i * 20);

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

static void draw_web_icon(int x, int y)
{
    graphics_rectangle(x, y, 42, 32, BLACK);
    graphics_rectangle(x + 2, y + 2, 38, 28, LIGHT_BLUE);
    graphics_rectangle(x + 4, y + 4, 34, 24, BLUE);
    graphics_rectangle(x + 8, y + 8, 2, 16, WHITE);
    graphics_rectangle(x + 32, y + 8, 2, 16, WHITE);
    graphics_put_pixel(x + 12, y + 10, WHITE);
    graphics_put_pixel(x + 16, y + 14, WHITE);
    graphics_put_pixel(x + 21, y + 14, WHITE);
    graphics_put_pixel(x + 26, y + 10, WHITE);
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

    draw_text(
        x + 12,
        y + 39,
        "TYPE HELP FOR COMMANDS",
        WHITE
    );

    for (int line = 0; line < output_count; line++)
    {
        draw_text(
            x + 12,
            y + 51 + line * 9,
            output_lines[line],
            WHITE
        );
    }

    /* Prompt: current folder, then the input. */
    {
        char prompt[24];
        int input_x;

        terminal_prompt(prompt);
        input_x = x + 12 + (text_length(prompt) + 1) * 6;

        draw_text(
            x + 12,
            y + 102,
            prompt,
            GREEN
        );

        draw_text(
            input_x,
            y + 102,
            terminal_input,
            WHITE
        );

        /* Text cursor. */
        graphics_rectangle(
            input_x + terminal_length * 6,
            y + 101,
            5,
            8,
            WHITE
        );
    }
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

    draw_text(
        8,
        5,
        "MATRIXBOOK",
        WHITE
    );

    draw_text(
        250,
        5,
        "MATRIXOS",
        WHITE
    );

    /* Icons. */
    draw_terminal_icon(10, 35);
    draw_files_icon(70, 35);
    draw_web_icon(130, 35);
    draw_settings_icon(190, 35);
    draw_about_icon(250, 35);

    draw_text(
        8,
        72,
        "TERMINAL",
        WHITE
    );

    draw_text(
        76,
        72,
        "FILES",
        WHITE
    );

    draw_text(
        139,
        72,
        "WEB",
        WHITE
    );

    draw_text(
        184,
        72,
        "SETTINGS",
        WHITE
    );

    draw_text(
        256,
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
    draw_browser_window();
}


/* =========================
   FULL SCREEN REDRAW
   ========================= */

static void redraw_all(void)
{
    /*
     * Remove the old cursor first.
     */
    restore_cursor_background();

    /*
     * Redraw everything underneath it.
     */
    draw_desktop();

    /*
     * Put cursor back on top.
     */
    draw_cursor();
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

static void handle_mouse(void)
{
    int dx;
    int dy;
    unsigned char buttons;

    if (!mouse_get_packet(&dx, &dy, &buttons))
        return;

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

    /* The browser is a frontmost screen; clicks stay inside it. */
    if (browser_open)
    {
        if (left_pressed)
        {
            if (mouse_x >= 298 && mouse_x <= 313 &&
                mouse_y >= 21 && mouse_y <= 38)
                browser_open = 0;
            else if (mouse_x >= 247 && mouse_x <= 264 &&
                     mouse_y >= 21 && mouse_y <= 38 && browser_tabs < 2)
                browser_tabs = 2;
            else if (mouse_x < 73 && mouse_y >= 67 && mouse_y < 128)
            {
                if (mouse_y < 82) browser_section = 0;
                else if (mouse_y < 97) browser_section = 1;
                else if (mouse_y < 112) browser_section = 2;
                else browser_section = 3;
            }

            redraw_all();
        }

        previous_mouse_buttons = buttons;
        mouse_buttons = buttons;
        return;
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

            draw_desktop();
            draw_cursor();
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
                    files_selected_entry = -1;
                    files_viewing_file = 0;
                    files_viewed_entry = -1;

                    redraw_all();
                }

                /*
                 * File view BACK.
                 */
                else if (files_viewing_file &&
                         mouse_x >= files_x &&
                         mouse_x < files_x + 100 &&
                         mouse_y >= files_y + 95 &&
                         mouse_y < files_y + FILES_HEIGHT)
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

                    files_selected_entry = files_create_unique_folder(
                        files_current_dir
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
                            "RENAMED.TXT"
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

                        int row_y =
                            files_y + 31 + (i * 25);

                        if (mouse_x < files_x + 8 ||
                            mouse_x >= files_x + FILES_WIDTH - 8)
                            continue;

                        if (mouse_y < row_y - 3 ||
                            mouse_y >= row_y + 21)
                            continue;

                        /*
                         * Consume this press immediately.
                         */
                        files_click_armed = 0;
                        files_selected_entry = entry;

                        if (matrixfs_is_directory(entry))
                        {
                            files_current_dir =
                                matrixfs_name(entry);

                            files_selected_entry = -1;

                            files_viewing_file = 0;
                            files_viewed_entry = -1;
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
        mouse_x >= 70 &&
        mouse_x < 112 &&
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

    /* Open the browser from its desktop icon. */
    if (!files_open &&
        !terminal_open &&
        left_pressed &&
        mouse_x >= 130 &&
        mouse_x < 172 &&
        mouse_y >= 35 &&
        mouse_y < 67)
    {
        browser_open = 1;
        browser_section = 0;
        browser_tabs = 1;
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

            draw_desktop();
            draw_cursor();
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
        mouse_x >= 10 &&
        mouse_x < 52 &&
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
}

/* =========================
   KERNEL
   ========================= */

void kernel_main(void)
{
    matrixfs_init();
    mouse_init();

    terminal_open = 0;
    browser_open = 0;
    browser_section = 0;
    browser_tabs = 1;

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
    mouse_buttons = 0;

    terminal_x = 25;
    terminal_y = 25;

    terminal_dragging = 0;

    terminal_length = 0;
    terminal_input[0] = 0;

    clear_output();

    redraw_all();

    while (1)
    {
        handle_mouse();

        if (terminal_open)
        {
            char c;

            c = keyboard_get_char();

            if (c)
            {
                /*
                 * Remove cursor before changing
                 * terminal contents.
                 */
                restore_cursor_background();

                /*
                 * Backspace.
                 */
                if (c == '\b')
                {
                    if (terminal_length > 0)
                    {
                        terminal_length--;

                        terminal_input[
                            terminal_length
                        ] = 0;
                    }
                }

                /*
                 * Enter.
                 */
                else if (c == '\n')
                {
                    terminal_command();

                    terminal_length = 0;
                    terminal_input[0] = 0;
                }

                /*
                 * Normal character.
                 */
                else if (terminal_length < terminal_max_input())
                {
                    terminal_input[
                        terminal_length
                    ] = c;

                    terminal_length++;

                    terminal_input[
                        terminal_length
                    ] = 0;
                }

                redraw_all();
            }
        }
    }
}
