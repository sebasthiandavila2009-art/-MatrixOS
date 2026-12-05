/*
 * MatrixOS Terminal app
 *
 * A scrolling text console with the MatrixOS commands. Type HELP to
 * see them. File and folder names are matched without caring about
 * upper/lower case.
 */
#include "../include/ui.h"

#define TERM_LINES 300
#define TERM_COLS  96
#define TERM_WRAP  78
#define LINE_H     18
#define INPUT_MAX  120

static char lines[TERM_LINES][TERM_COLS + 1];
static color_t line_color[TERM_LINES];
static int line_count = 0;
static int scroll_back = 0;          /* lines scrolled up from the bottom */

static char input[INPUT_MAX + 1];
static int input_len = 0;

static const char *cwd = "/";

#define C_TEXT   0xDCE6F8
#define C_DIM    0x8A98B8
#define C_OK     0x7CF0A8
#define C_ERR    0xFF8A96
#define C_ACCENT 0x7AB4FF

static void push_line(const char *text, int n, color_t color)
{
    if (line_count == TERM_LINES)
    {
        for (int i = 1; i < TERM_LINES; i++)
        {
            str_copy(lines[i - 1], lines[i], TERM_COLS + 1);
            line_color[i - 1] = line_color[i];
        }
        line_count--;
    }

    int k = 0;

    for (; k < n && k < TERM_COLS; k++)
        lines[line_count][k] = text[k];

    lines[line_count][k] = 0;
    line_color[line_count] = color;
    line_count++;
}

/* Print text, wrapping long lines and splitting at newlines. */
static void print(const char *text, color_t color)
{
    int start = 0;
    int i = 0;

    for (;;)
    {
        if (text[i] == '\n' || text[i] == 0 || i - start == TERM_WRAP)
        {
            push_line(text + start, i - start, color);

            if (text[i] == 0)
                break;

            if (text[i] == '\n')
                i++;

            start = i;
            continue;
        }

        i++;
    }

    scroll_back = 0;
}

void terminal_reset(void)
{
    line_count = 0;
    scroll_back = 0;
    input_len = 0;
    input[0] = 0;
    cwd = "/";

    print("MatrixOS Terminal", C_ACCENT);
    print("Type help to see the commands.", C_DIM);
    print("", C_TEXT);
}


/* ---------- helpers ---------- */

/* Find a name in a folder, ignoring upper/lower case. */
static int find_nocase(const char *dir, const char *name)
{
    int all[64];
    int n = matrixfs_list(dir, all, 64);

    for (int i = 0; i < n; i++)
        if (str_eq_nocase(matrixfs_name(all[i]), name))
            return all[i];

    return -1;
}

static const char *next_word(const char *s, char *word, int max)
{
    int n = 0;

    while (*s == ' ')
        s++;

    while (*s && *s != ' ')
    {
        if (n < max - 1)
            word[n++] = *s;
        s++;
    }

    word[n] = 0;

    while (*s == ' ')
        s++;

    return s;
}

static void say(const char *a, const char *b, color_t color)
{
    char line[TERM_COLS + 1];

    str_copy(line, a, sizeof(line));
    str_append(line, b, sizeof(line));
    print(line, color);
}

static void prompt_text(char *out, int max)
{
    str_copy(out, account_username(), max);
    str_append(out, "@matrixos:", max);
    str_append(out, cwd[0] == '/' && !cwd[1] ? "~" : cwd, max);
    str_append(out, " $ ", max);
}


/* ---------- commands ---------- */

static void cmd_ls(const char *arg)
{
    const char *dir = cwd;

    if (arg[0])
    {
        int index = find_nocase(cwd, arg);

        if (index < 0 || !matrixfs_is_directory(index))
        {
            say("ls: no folder called ", arg, C_ERR);
            return;
        }

        dir = matrixfs_name(index);
    }

    int all[64];
    int n = matrixfs_list(dir, all, 64);

    if (n == 0)
    {
        print("(empty folder)", C_DIM);
        return;
    }

    char line[TERM_COLS + 1] = "";

    for (int pass = 0; pass < 2; pass++)
    {
        for (int i = 0; i < n; i++)
        {
            int is_dir = matrixfs_is_directory(all[i]);

            if (is_dir != (pass == 0))
                continue;

            char item[40];
            str_copy(item, matrixfs_name(all[i]), sizeof(item));
            if (is_dir)
                str_append(item, "/", sizeof(item));

            if (str_len(line) + str_len(item) + 3 > TERM_WRAP)
            {
                print(line, C_TEXT);
                line[0] = 0;
            }

            if (line[0])
                str_append(line, "   ", sizeof(line));
            str_append(line, item, sizeof(line));
        }
    }

    if (line[0])
        print(line, C_TEXT);
}

static void cmd_cd(const char *arg)
{
    if (!arg[0] || str_eq(arg, "/") || str_eq(arg, "~"))
    {
        cwd = "/";
        return;
    }

    if (str_eq(arg, ".."))
    {
        const char *current = cwd;

        cwd = "/";
        for (int i = 0; i < 64; i++)
            if (matrixfs_is_directory(i) && matrixfs_name(i) == current)
                cwd = matrixfs_parent(i);
        return;
    }

    int index = find_nocase(cwd, arg);

    if (index >= 0 && matrixfs_is_directory(index))
        cwd = matrixfs_name(index);
    else
        say("cd: no folder called ", arg, C_ERR);
}

static void cmd_mem(void)
{
    unsigned int used, free_bytes;
    char line[80], num[12];

    memory_heap_stats(&used, &free_bytes);

    str_copy(line, "RAM:        ", sizeof(line));
    str_number(num, memory_total_kb() / 1024);
    str_append(line, num, sizeof(line));
    str_append(line, " MB", sizeof(line));
    print(line, C_TEXT);

    str_copy(line, "Heap used:  ", sizeof(line));
    str_number(num, used / 1024);
    str_append(line, num, sizeof(line));
    str_append(line, " KB    free: ", sizeof(line));
    str_number(num, free_bytes / 1024);
    str_append(line, num, sizeof(line));
    str_append(line, " KB", sizeof(line));
    print(line, C_TEXT);

    if (!memory_a20_enabled())
        print("A20 is off: only low memory is being used", C_ERR);
}

static void cmd_disk(void)
{
    char line[80], num[12];

    if (ata_present())
    {
        str_copy(line, "Disk:       ", sizeof(line));
        str_number(num, ata_sector_count() / 2048);
        str_append(line, num, sizeof(line));
        str_append(line, " MB (ATA)", sizeof(line));
        print(line, C_TEXT);
    }
    else
    {
        print("Disk:       none found", C_TEXT);
    }

    int status = matrixfs_disk_status();
    print(status == 1  ? "Files are saved to disk." :
          status == -1 ? "Disk error: saving failed." :
                         "Files are in memory only.",
          status == 1 ? C_OK : C_ERR);
}

static void cmd_date(void)
{
    int y, mo, d, h, mi, s;
    char line[64], num[8], t[16];

    rtc_read_date(&y, &mo, &d);
    rtc_read(&h, &mi, &s);
    format_clock(t, h, mi, s);

    str_copy(line, weekday_names[day_of_week(y, mo, d)], sizeof(line));
    str_append(line, ", ", sizeof(line));
    str_append(line, month_names[mo - 1], sizeof(line));
    str_append(line, " ", sizeof(line));
    str_number(num, (unsigned int)d);
    str_append(line, num, sizeof(line));
    str_append(line, ", ", sizeof(line));
    str_number(num, (unsigned int)y);
    str_append(line, num, sizeof(line));
    str_append(line, "  ", sizeof(line));
    str_append(line, t, sizeof(line));
    print(line, C_TEXT);
}

static void cmd_wallpaper(const char *arg)
{
    int count = wallpaper_count();

    if (count == 0)
    {
        print("No wallpaper pack on this disk.", C_ERR);
        return;
    }

    if (!arg[0])
    {
        for (int i = 0; i < count; i++)
        {
            char line[40], num[4];
            str_number(num, (unsigned int)(i + 1));
            str_copy(line, i == wallpaper_current() ? "* " : "  ", sizeof(line));
            str_append(line, num, sizeof(line));
            str_append(line, "  ", sizeof(line));
            str_append(line, wallpaper_name(i), sizeof(line));
            print(line, i == wallpaper_current() ? C_ACCENT : C_TEXT);
        }
        print("Use: wallpaper NAME (or its number)", C_DIM);
        return;
    }

    for (int i = 0; i < count; i++)
    {
        char num[4];
        str_number(num, (unsigned int)(i + 1));

        if (str_eq_nocase(arg, wallpaper_name(i)) || str_eq(arg, num))
        {
            if (wallpaper_set(i))
                say("Wallpaper set to ", wallpaper_name(i), C_OK);
            else
                print("Couldn't load that wallpaper.", C_ERR);
            return;
        }
    }

    say("No wallpaper called ", arg, C_ERR);
}

static void run_command(void)
{
    char prompt[80], command[24], name[40];
    const char *rest;

    prompt_text(prompt, sizeof(prompt));
    say(prompt, input, C_ACCENT);

    rest = next_word(input, command, sizeof(command));
    rest = next_word(rest, name, sizeof(name));

    if (!command[0])
        return;

    if (str_eq_nocase(command, "help"))
    {
        print("Files:    ls [FOLDER]   cd FOLDER | ..   cat FILE   touch FILE", C_TEXT);
        print("          mkdir FOLDER   rm NAME   write FILE TEXT", C_TEXT);
        print("System:   mem   disk   date   uptime   whoami   wallpaper [NAME]", C_TEXT);
        print("Apps:     apps   run NAME", C_TEXT);
        print("Other:    about   clear   logout   exit", C_TEXT);
    }
    else if (str_eq_nocase(command, "about"))
    {
        char line[64], num[8];
        print("MatrixOS 4.0 - MatrixBook desktop", C_ACCENT);
        str_copy(line, "Display ", sizeof(line));
        str_number(num, (unsigned int)screen_width);
        str_append(line, num, sizeof(line));
        str_append(line, " x ", sizeof(line));
        str_number(num, (unsigned int)screen_height);
        str_append(line, num, sizeof(line));
        print(line, C_TEXT);
    }
    else if (str_eq_nocase(command, "ls")) cmd_ls(name);
    else if (str_eq_nocase(command, "cd")) cmd_cd(name);
    else if (str_eq_nocase(command, "cat"))
    {
        int index = find_nocase(cwd, name);

        if (index < 0 || matrixfs_is_directory(index))
            say("cat: no file called ", name, C_ERR);
        else if (matrixfs_size(index) == 0)
            print("(empty file)", C_DIM);
        else
            print(matrixfs_read(index), C_TEXT);
    }
    else if (str_eq_nocase(command, "touch") || str_eq_nocase(command, "mkdir"))
    {
        int folder = str_eq_nocase(command, "mkdir");

        if (!name[0])
            print(folder ? "Use: mkdir FOLDER" : "Use: touch FILE", C_ERR);
        else if (find_nocase(cwd, name) >= 0)
            say("Already exists: ", name, C_ERR);
        else if ((folder ? matrixfs_create_directory(cwd, name)
                         : matrixfs_create_file(cwd, name, "")) < 0)
            print("The disk is full.", C_ERR);
    }
    else if (str_eq_nocase(command, "rm"))
    {
        int index = find_nocase(cwd, name);

        if (index < 0)
            say("rm: nothing called ", name, C_ERR);
        else if (!matrixfs_delete(index))
            print(matrixfs_is_directory(index)
                      ? "rm: folders must be empty (built-in folders can't be deleted)"
                      : "rm: couldn't delete that", C_ERR);
    }
    else if (str_eq_nocase(command, "write"))
    {
        if (!name[0])
        {
            print("Use: write FILE TEXT", C_ERR);
            return;
        }

        int index = find_nocase(cwd, name);

        if (index < 0)
            index = matrixfs_create_file(cwd, name, "");

        if (index < 0 || matrixfs_is_directory(index))
            print("Couldn't write that file.", C_ERR);
        else
        {
            matrixfs_write(index, rest);
            say("Saved ", matrixfs_name(index), C_OK);
        }
    }
    else if (str_eq_nocase(command, "mem")) cmd_mem();
    else if (str_eq_nocase(command, "disk")) cmd_disk();
    else if (str_eq_nocase(command, "date") || str_eq_nocase(command, "time")) cmd_date();
    else if (str_eq_nocase(command, "uptime"))
    {
        char num[12];
        str_number(num, timer_ticks() / TIMER_HZ);
        say(num, " seconds", C_TEXT);
    }
    else if (str_eq_nocase(command, "whoami")) print(account_username(), C_TEXT);
    else if (str_eq_nocase(command, "wallpaper")) cmd_wallpaper(name);
    else if (str_eq_nocase(command, "apps"))
    {
        if (app_count() == 0)
            print("No apps installed.", C_DIM);

        for (int i = 0; i < app_count(); i++)
            say(proc_for_app(i) >= 0 ? "* " : "  ", app_name(i),
                proc_for_app(i) >= 0 ? C_OK : C_TEXT);

        print("Use: run NAME   (* = running)", C_DIM);
    }
    else if (str_eq_nocase(command, "run"))
    {
        int found = -1;

        for (int i = 0; i < app_count(); i++)
            if (str_eq_nocase(app_name(i), name))
                found = i;

        if (found < 0)
            say("run: no app called ", name, C_ERR);
        else
        {
            launch_item(100 + found);
            say("Starting ", app_name(found), C_OK);
        }
    }
    else if (str_eq_nocase(command, "clear")) line_count = 0;
    else if (str_eq_nocase(command, "logout")) desktop_logout();
    else if (str_eq_nocase(command, "exit")) window_close(APP_TERMINAL);
    else say(command, ": unknown command (type help)", C_ERR);
}


/* ---------- window ---------- */

void terminal_draw(struct window *w)
{
    int x = w->x + 1, y = w->y + TITLE_BAR + 1;
    int width = w->w - 2, height = w->h - TITLE_BAR - 2;

    /* The terminal stays dark in every mode. */
    gfx_fill(x, y, width, height, 0x070A12);

    int rows = (height - 24) / LINE_H;      /* includes the prompt line */
    int history_rows = rows - 1;
    int first = line_count - history_rows - scroll_back;

    if (first < 0)
        first = 0;

    int ty = y + 12;

    for (int i = first; i < line_count && i < first + history_rows; i++)
    {
        gfx_text(&font_mono, x + 16, ty, lines[i], line_color[i]);
        ty += LINE_H;
    }

    /* Prompt + input (scrolls sideways if it's long). */
    char prompt[80];
    prompt_text(prompt, sizeof(prompt));

    int px = gfx_text(&font_mono, x + 16, ty, prompt, C_OK);
    const char *shown = input;

    while (*shown && px + gfx_text_width(&font_mono, shown) > x + width - 24)
        shown++;

    int end = gfx_text(&font_mono, px, ty, shown, WHITE);

    if (window_is_focused(APP_TERMINAL))
        gfx_fill(end + 1, ty + 1, 8, font_mono.height - 2, C_OK);
}

void terminal_event(struct window *w, struct event *e)
{
    (void)w;

    if (e->type == EVENT_WHEEL)
    {
        scroll_back -= e->wheel * 3;

        if (scroll_back < 0)
            scroll_back = 0;
        if (scroll_back > line_count)
            scroll_back = line_count;

        desktop_request_redraw();
        return;
    }

    if (e->type != EVENT_KEY)
        return;

    if (e->key == '\n')
    {
        run_command();
        input_len = 0;
        input[0] = 0;
    }
    else if (e->key == '\b')
    {
        if (input_len > 0)
            input[--input_len] = 0;
    }
    else if (e->key >= ' ' && e->key <= '~' && input_len < INPUT_MAX)
    {
        input[input_len++] = e->key;
        input[input_len] = 0;
    }

    scroll_back = 0;
    desktop_request_redraw();
}
