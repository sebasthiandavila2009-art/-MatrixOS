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
static int input_cursor = 0;

/* Commands typed before (Up / Down bring them back). */
#define HISTORY 24
static char history[HISTORY][INPUT_MAX + 1];
static int history_count = 0;
static int history_pos = 0;

static int cwd = FS_ROOT;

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
    input_cursor = 0;
    cwd = FS_ROOT;

    print("MatrixOS Terminal", C_ACCENT);
    print("Type help to see the commands.", C_DIM);
    print("", C_TEXT);
}


/* ---------- helpers ---------- */

/* Find a file or folder by path ("notes.txt", "Work/2026", "/Documents"). */
static int lookup(const char *path)
{
    return path[0] ? matrixfs_resolve(cwd, path) : -1;
}

/*
 * For making something new: the folder it goes in and its own name.
 * "Work/plan.txt" -> folder Work, "plan.txt". -1 if the folder is missing.
 */
static int split_path(const char *path, char *leaf, int max)
{
    char folder[128];
    int slash = -1;

    for (int i = 0; path[i]; i++)
        if (path[i] == '/')
            slash = i;

    str_copy(leaf, path + slash + 1, max);

    if (slash < 0)
        return cwd;

    if (slash == 0)
        return FS_ROOT;

    str_copy(folder, path, slash + 1 < (int)sizeof(folder) ? slash + 1 : (int)sizeof(folder));
    int dir = matrixfs_resolve(cwd, folder);

    return dir >= 0 && matrixfs_is_directory(dir) ? dir : -1;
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
    char path[128];

    matrixfs_path(cwd, path, sizeof(path));
    str_append(out, cwd == FS_ROOT ? "~" : path, max);
    str_append(out, " $ ", max);
}


/* ---------- commands ---------- */

static void cmd_ls(const char *arg)
{
    int dir = cwd;

    if (arg[0])
    {
        dir = lookup(arg);

        if (dir < 0 || !matrixfs_is_directory(dir))
        {
            say("ls: no folder called ", arg, C_ERR);
            return;
        }
    }

    static int *all = 0;

    if (!all && !(all = kmalloc(2048 * sizeof(int))))
        return;

    int n = matrixfs_list(dir, all, 2048);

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

            char item[FS_NAME_MAX + 2];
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
    if (!arg[0] || str_eq(arg, "~"))
    {
        cwd = FS_ROOT;
        return;
    }

    int index = lookup(arg);

    if (index >= 0 && matrixfs_is_directory(index))
        cwd = index;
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

/* "10.0.2.15" */
static void ip_text(char *out, unsigned int ip, int max)
{
    char num[4];

    out[0] = 0;
    for (int i = 3; i >= 0; i--)
    {
        str_number(num, (ip >> (i * 8)) & 255);
        str_append(out, num, max);
        if (i)
            str_append(out, ".", max);
    }
}

static void cmd_net(void)
{
    struct app_net_info n;
    char line[80], part[32];

    net_info(&n);

    if (!n.card)
    {
        print("No network card found.", C_ERR);
        print("Start QEMU with:  -nic user,model=e1000", C_DIM);
        return;
    }

    say("Card:       ", n.device, C_TEXT);

    str_copy(line, "Address:    ", sizeof(line));
    for (int i = 0; i < 6; i++)
    {
        static const char hex[] = "0123456789abcdef";
        char h[4] = { hex[n.mac[i] >> 4], hex[n.mac[i] & 15], i < 5 ? ':' : 0, 0 };
        str_append(line, h, sizeof(line));
    }
    print(line, C_TEXT);

    /* What the card and DHCP are doing (for finding problems). */
    {
        unsigned int d[10];
        int tries;
        static const char *const dhcp_names[4] = { "not started", "asking", "offered", "done" };
        static const char hex[] = "0123456789ABCDEF";
        int state = net_dhcp_state(&tries);

        nic_debug(d);

        str_copy(line, "Frames:     sent ", sizeof(line));
        str_number(part, d[0]);
        str_append(line, part, sizeof(line));
        str_append(line, ", received ", sizeof(line));
        str_number(part, d[1]);
        str_append(line, part, sizeof(line));
        if (d[2] || d[3])
        {
            str_append(line, ", failed ", sizeof(line));
            str_number(part, d[2]);
            str_append(line, part, sizeof(line));
            str_append(line, "/", sizeof(line));
            str_number(part, d[3]);
            str_append(line, part, sizeof(line));
        }
        print(line, C_TEXT);

        str_copy(line, "DHCP:       ", sizeof(line));
        str_append(line, dhcp_names[state & 3], sizeof(line));
        str_append(line, " (try ", sizeof(line));
        str_number(part, (unsigned int)tries);
        str_append(line, part, sizeof(line));
        str_append(line, ")", sizeof(line));
        print(line, C_TEXT);

        /* Card registers: status, receive control, ring positions. */
        str_copy(line, "Card:       ", sizeof(line));
        for (int r = 4; r < 10; r++)
        {
            char h[10];
            for (int k = 0; k < 8; k++)
                h[k] = hex[(d[r] >> (28 - 4 * k)) & 15];
            h[8] = r < 9 ? ' ' : 0;
            h[9] = 0;
            str_append(line, h, sizeof(line));
        }
        print(line, C_DIM);
    }

    if (!n.connected)
    {
        print("Not connected yet (waiting for an address from DHCP).", C_ERR);
        return;
    }

    ip_text(part, n.ip, sizeof(part));
    say("IP address: ", part, C_OK);
    ip_text(part, n.gateway, sizeof(part));
    say("Gateway:    ", part, C_TEXT);
    ip_text(part, n.dns, sizeof(part));
    say("DNS server: ", part, C_TEXT);
}

static void cmd_ping(const char *host)
{
    unsigned int ip;
    char line[96], part[32];

    if (!host[0])
    {
        print("Use: ping HOST   (for example: ping example.com)", C_ERR);
        return;
    }

    struct app_net_info n;
    net_info(&n);

    if (!n.connected)
    {
        print(n.card ? "Not connected to a network yet." : "No network card found.", C_ERR);
        return;
    }

    if (!net_resolve(host, &ip))
    {
        say("ping: couldn't find ", host, C_ERR);
        return;
    }

    ip_text(part, ip, sizeof(part));
    str_copy(line, "Pinging ", sizeof(line));
    str_append(line, host, sizeof(line));
    str_append(line, " (", sizeof(line));
    str_append(line, part, sizeof(line));
    str_append(line, ")", sizeof(line));
    print(line, C_DIM);

    for (int i = 0; i < 4; i++)
    {
        int t = net_ping(ip);

        if (t < 0)
            print("  no answer", C_ERR);
        else
        {
            str_copy(line, "  answer in ", sizeof(line));
            str_number(part, (unsigned int)t * 10);
            str_append(line, part, sizeof(line));
            str_append(line, " ms", sizeof(line));
            print(line, C_OK);
        }

        desktop_render_now();
    }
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

    int files, max_files;
    unsigned int used, total;

    matrixfs_stats(&files, &max_files, &used, &total);
    str_copy(line, "Storage:    ", sizeof(line));
    str_number(num, used / 1024);
    str_append(line, num, sizeof(line));
    str_append(line, " KB used of ", sizeof(line));
    str_number(num, total / (1024 * 1024));
    str_append(line, num, sizeof(line));
    str_append(line, " MB", sizeof(line));
    print(line, C_TEXT);

    str_copy(line, "Files:      ", sizeof(line));
    str_number(num, (unsigned int)files);
    str_append(line, num, sizeof(line));
    str_append(line, " of ", sizeof(line));
    str_number(num, (unsigned int)max_files);
    str_append(line, num, sizeof(line));
    str_append(line, " (MatrixFS 2)", sizeof(line));
    print(line, C_TEXT);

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
    char prompt[200], command[24], name[128];
    const char *rest;

    prompt_text(prompt, sizeof(prompt));
    say(prompt, input, C_ACCENT);

    rest = next_word(input, command, sizeof(command));
    rest = next_word(rest, name, sizeof(name));

    if (!command[0])
        return;

    if (str_eq_nocase(command, "help"))
    {
        print("Files:    ls [FOLDER]   cd FOLDER | ..   pwd   cat FILE   touch FILE", C_TEXT);
        print("          mkdir FOLDER   rm NAME   write FILE TEXT   open FILE", C_TEXT);
        print("          Paths work too: cd Documents/Work   cat /System/About.txt", C_DIM);
        print("System:   mem   disk   date   uptime   whoami   wallpaper [NAME]", C_TEXT);
        print("Network:  net   ping HOST", C_TEXT);
        print("Apps:     apps   run NAME", C_TEXT);
        print("Other:    about   clear   logout   exit", C_TEXT);
    }
    else if (str_eq_nocase(command, "about"))
    {
        char line[64], num[8];
        print("MatrixOS 4.7 - MatrixBook desktop", C_ACCENT);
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
    else if (str_eq_nocase(command, "open"))
    {
        int index = lookup(name);
        char full[256];

        if (index < 0 || matrixfs_is_directory(index))
            say("open: no file called ", name, C_ERR);
        else
        {
            matrixfs_path(index, full, sizeof(full));
            if (open_path(full) == 0)
                say("Opening ", matrixfs_name(index), C_OK);
            else
                print("open: no app for that kind of file (try cat)", C_ERR);
        }
    }
    else if (str_eq_nocase(command, "pwd"))
    {
        char path[128];
        matrixfs_path(cwd, path, sizeof(path));
        print(path, C_TEXT);
    }
    else if (str_eq_nocase(command, "cat"))
    {
        int index = lookup(name);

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
        char leaf[FS_NAME_MAX];
        int dir = name[0] ? split_path(name, leaf, sizeof(leaf)) : -1;

        if (!name[0])
            print(folder ? "Use: mkdir FOLDER" : "Use: touch FILE", C_ERR);
        else if (dir < 0)
            say("No such folder: ", name, C_ERR);
        else if (lookup(name) >= 0)
            say("Already exists: ", name, C_ERR);
        else if ((folder ? matrixfs_create_directory(dir, leaf)
                         : matrixfs_create_file(dir, leaf, "")) < 0)
            print("Couldn't make that (bad name, or the disk is full).", C_ERR);
    }
    else if (str_eq_nocase(command, "rm"))
    {
        int index = lookup(name);

        if (index < 0 || index == FS_ROOT)
            say("rm: nothing called ", name, C_ERR);
        else
        {
            /* Step out of a folder that's about to disappear. */
            int inside = 0;

            for (int at = cwd, k = 0; k < 64; k++, at = matrixfs_parent(at))
            {
                if (at == index)
                    inside = 1;
                if (at == FS_ROOT)
                    break;
            }

            int parent = matrixfs_parent(index);

            if (!matrixfs_delete(index))
                print("rm: built-in folders (and folders holding them) can't be deleted", C_ERR);
            else if (inside)
                cwd = parent;
        }
    }
    else if (str_eq_nocase(command, "write"))
    {
        if (!name[0])
        {
            print("Use: write FILE TEXT", C_ERR);
            return;
        }

        int index = lookup(name);

        if (index < 0)
        {
            char leaf[FS_NAME_MAX];
            int dir = split_path(name, leaf, sizeof(leaf));

            if (dir >= 0)
                index = matrixfs_create_file(dir, leaf, "");
        }

        if (index < 0 || matrixfs_is_directory(index))
            print("Couldn't write that file.", C_ERR);
        else if (!matrixfs_write(index, rest))
            print("Couldn't save: the disk is full.", C_ERR);
        else
            say("Saved ", matrixfs_name(index), C_OK);
    }
    else if (str_eq_nocase(command, "mem")) cmd_mem();
    else if (str_eq_nocase(command, "disk")) cmd_disk();
    else if (str_eq_nocase(command, "date") || str_eq_nocase(command, "time")) cmd_date();
    else if (str_eq_nocase(command, "net") || str_eq_nocase(command, "ifconfig")) cmd_net();
    else if (str_eq_nocase(command, "ping")) cmd_ping(name);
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
    char prompt[200];
    prompt_text(prompt, sizeof(prompt));

    int px = gfx_text(&font_mono, x + 16, ty, prompt, C_OK);
    const char *shown = input;

    while (*shown && px + gfx_text_width(&font_mono, shown) > x + width - 24)
        shown++;

    gfx_text(&font_mono, px, ty, shown, WHITE);

    if (window_is_focused(APP_TERMINAL))
    {
        /* Block cursor at the editing position. */
        char before[INPUT_MAX + 1];
        int n = input_cursor - (int)(shown - input);

        if (n < 0)
            n = 0;
        str_copy(before, shown, n + 1);

        int cx = px + gfx_text_width(&font_mono, before);
        char under[2] = { input[input_cursor] ? input[input_cursor] : ' ', 0 };

        gfx_fill(cx, ty + 1, gfx_text_width(&font_mono, under), font_mono.height - 2, C_OK);
        if (input[input_cursor])
            gfx_text(&font_mono, cx, ty, under, 0x05080F);
    }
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

    char k = e->key;

    if (k == '\n')
    {
        if (input_len && (!history_count || !str_eq(history[(history_count - 1) % HISTORY], input)))
            str_copy(history[history_count++ % HISTORY], input, INPUT_MAX + 1);
        history_pos = history_count;

        run_command();
        input_len = 0;
        input[0] = 0;
        input_cursor = 0;
    }
    else if (k == KEY_UP || k == KEY_DOWN)
    {
        int oldest = history_count > HISTORY ? history_count - HISTORY : 0;

        history_pos += k == KEY_UP ? -1 : 1;
        if (history_pos < oldest) history_pos = oldest;
        if (history_pos > history_count) history_pos = history_count;

        str_copy(input, history_pos < history_count ? history[history_pos % HISTORY] : "",
                 INPUT_MAX + 1);
        input_len = input_cursor = str_len(input);
    }
    else if (k == KEY_LEFT || k == KEY_SEL_LEFT)
    {
        if (input_cursor > 0) input_cursor--;
    }
    else if (k == KEY_RIGHT || k == KEY_SEL_RIGHT)
    {
        if (input_cursor < input_len) input_cursor++;
    }
    else if (k == KEY_HOME || k == KEY_SEL_HOME)
        input_cursor = 0;
    else if (k == KEY_END || k == KEY_SEL_END)
        input_cursor = input_len;
    else if (k == '\b' || k == KEY_DELETE)
    {
        int at = k == '\b' ? input_cursor - 1 : input_cursor;

        if (at >= 0 && at < input_len)
        {
            for (int i = at; i < input_len; i++)
                input[i] = input[i + 1];
            input_len--;
            input_cursor = at;
        }
    }
    else if (k == KEY_COPY)
        clipboard_set(input, input_len);
    else
    {
        /* Typing or pasting (one line) at the cursor. */
        char one[2] = { k, 0 };
        const char *add = k == KEY_PASTE ? clipboard_get() : one;

        for (; *add && *add != '\n' && input_len < INPUT_MAX; add++)
        {
            if (*add < ' ' || *add > '~')
                continue;

            for (int i = input_len; i >= input_cursor; i--)
                input[i + 1] = input[i];
            input[input_cursor++] = *add;
            input_len++;
        }
    }

    scroll_back = 0;
    desktop_request_redraw();
}
