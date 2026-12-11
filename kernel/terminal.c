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
        str_append(line, ata_through_bios() ? " MB (USB stick, through the BIOS)" : " MB (ATA)", sizeof(line));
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


/* ---------- more commands (4.9) ---------- */

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

/* Does text contain word (any case)? */
static int contains_nocase(const char *text, const char *word)
{
    if (!word[0])
        return 1;

    for (; *text; text++)
    {
        int k = 0;
        while (word[k] && text[k] && lower(text[k]) == lower(word[k]))
            k++;
        if (!word[k])
            return 1;
    }

    return 0;
}

static void num_line(const char *label, unsigned int n, const char *unit)
{
    char line[80], num[12];
    str_copy(line, label, sizeof(line));
    str_number(num, n);
    str_append(line, num, sizeof(line));
    str_append(line, unit, sizeof(line));
    print(line, C_TEXT);
}

/* Copy one file (any bytes) into folder dir, called name. */
static int copy_file(int src, int dir, const char *name)
{
    int size = matrixfs_size(src);
    const char *data = matrixfs_read(src);
    int index = matrixfs_create_file(dir, name, "");

    if (index < 0)
        return -1;
    if (size > 0 && !matrixfs_write_bytes(index, data, (unsigned int)size))
    {
        matrixfs_delete(index);
        return -1;
    }
    return index;
}

/* A folder and everything in it. */
static int copy_tree(int src, int dir, const char *name, int depth)
{
    if (!matrixfs_is_directory(src))
        return copy_file(src, dir, name) >= 0;

    if (depth > 16)
        return 0;

    int made = matrixfs_create_directory(dir, name);
    if (made < 0)
        return 0;

    int list[256];
    int n = matrixfs_list(src, list, 256);

    for (int i = 0; i < n; i++)
    {
        char child[FS_NAME_MAX];
        str_copy(child, matrixfs_name(list[i]), sizeof(child));
        if (!copy_tree(list[i], made, child, depth + 1))
            return 0;
    }

    return 1;
}

/*
 * Where "cp/mv SRC DEST" puts things: into DEST if it's a folder (same
 * name), otherwise DEST is the new name (in its folder).
 */
static int destination(const char *dest, const char *src_name, char *leaf, int max)
{
    int index = lookup(dest);

    if (index >= 0 && matrixfs_is_directory(index))
    {
        str_copy(leaf, src_name, max);
        return index;
    }

    return split_path(dest, leaf, max);
}

static void cmd_cp(const char *src_path, const char *dest)
{
    int src = lookup(src_path);
    char leaf[FS_NAME_MAX];

    if (!src_path[0] || !dest[0])
    {
        print("Use: cp FILE DESTINATION   (a folder, or a new name)", C_ERR);
        return;
    }
    if (src < 0 || src == FS_ROOT)
    {
        say("cp: nothing called ", src_path, C_ERR);
        return;
    }

    int dir = destination(dest, matrixfs_name(src), leaf, sizeof(leaf));

    if (dir < 0)
        say("cp: no folder for ", dest, C_ERR);
    else if (matrixfs_find(dir, leaf) >= 0)
        say("cp: already exists: ", leaf, C_ERR);
    else if (!copy_tree(src, dir, leaf, 0))
        print("cp: couldn't copy (bad name, or the disk is full)", C_ERR);
    else
        say("Copied to ", leaf, C_OK);
}

static void cmd_mv(const char *src_path, const char *dest)
{
    int src = lookup(src_path);
    char leaf[FS_NAME_MAX];

    if (!src_path[0] || !dest[0])
    {
        print("Use: mv NAME DESTINATION   (a folder, or a new name)", C_ERR);
        return;
    }
    if (src < 0 || src == FS_ROOT || matrixfs_is_protected(src))
    {
        say("mv: can't move ", src_path, C_ERR);
        return;
    }

    int dir = destination(dest, matrixfs_name(src), leaf, sizeof(leaf));
    int old_dir = matrixfs_parent(src);
    char old_name[FS_NAME_MAX];
    str_copy(old_name, matrixfs_name(src), sizeof(old_name));

    if (dir < 0)
    {
        say("mv: no folder for ", dest, C_ERR);
        return;
    }

    if (!str_eq(leaf, old_name) && !matrixfs_rename(src, leaf))
    {
        say("mv: can't use the name ", leaf, C_ERR);
        return;
    }

    if (!matrixfs_move(src, dir))
    {
        matrixfs_rename(src, old_name);
        print("mv: can't move it there (same name there, or into itself)", C_ERR);
        return;
    }

    (void)old_dir;
    say("Moved to ", leaf, C_OK);
}

static int tree_lines;

static void tree(int dir, char *prefix, int depth)
{
    int list[256];
    int n = matrixfs_list(dir, list, 256);

    for (int i = 0; i < n && tree_lines < 200; i++)
    {
        char line[TERM_COLS + 1];
        int last = i == n - 1;

        str_copy(line, prefix, sizeof(line));
        str_append(line, last ? "`-- " : "|-- ", sizeof(line));
        str_append(line, matrixfs_name(list[i]), sizeof(line));
        if (matrixfs_is_directory(list[i]))
            str_append(line, "/", sizeof(line));
        print(line, matrixfs_is_directory(list[i]) ? C_ACCENT : C_TEXT);
        tree_lines++;

        if (matrixfs_is_directory(list[i]) && depth < 8)
        {
            int len = str_len(prefix);
            str_append(prefix, last ? "    " : "|   ", 64);
            tree(list[i], prefix, depth + 1);
            prefix[len] = 0;
        }
    }
}

static int found_count;

static void find(int dir, const char *word, int depth)
{
    int list[256];
    int n = matrixfs_list(dir, list, 256);

    for (int i = 0; i < n && found_count < 100; i++)
    {
        if (contains_nocase(matrixfs_name(list[i]), word))
        {
            char path[200];
            matrixfs_path(list[i], path, sizeof(path));
            print(path, C_TEXT);
            found_count++;
        }

        if (matrixfs_is_directory(list[i]) && depth < 16)
            find(list[i], word, depth + 1);
    }
}

/* Lines of a file, one at a time. */
static int next_line(const char **at, char *line, int max)
{
    const char *p = *at;

    if (!*p)
        return 0;

    int n = 0;
    while (*p && *p != '\n')
    {
        if (n < max - 1)
            line[n++] = *p;
        p++;
    }
    line[n] = 0;
    if (*p == '\n')
        p++;
    *at = p;
    return 1;
}

static int text_file(const char *path, const char *command)
{
    int index = lookup(path);

    if (!path[0] || index < 0 || matrixfs_is_directory(index))
    {
        char msg[64];
        str_copy(msg, command, sizeof(msg));
        str_append(msg, ": no file called ", sizeof(msg));
        say(msg, path, C_ERR);
        return -1;
    }
    return index;
}

static void cmd_head(const char *path, const char *count)
{
    int index = text_file(path, "head");
    if (index < 0)
        return;

    int want = 10;
    if (count[0])
    {
        want = 0;
        for (const char *c = count; *c >= '0' && *c <= '9'; c++)
            want = want * 10 + (*c - '0');
    }

    const char *at = matrixfs_read(index);
    char line[256];

    for (int i = 0; i < want && next_line(&at, line, sizeof(line)); i++)
        print(line, C_TEXT);
}

static void cmd_wc(const char *path)
{
    int index = text_file(path, "wc");
    if (index < 0)
        return;

    const char *text = matrixfs_read(index);
    unsigned int lines = 0, words = 0;
    int in_word = 0;

    for (const char *c = text; *c; c++)
    {
        if (*c == '\n')
            lines++;
        int space = *c == ' ' || *c == '\n' || *c == '\t' || *c == '\r';
        if (!space && !in_word)
            words++;
        in_word = !space;
    }
    if (text[0] && text[str_len(text) - 1] != '\n')
        lines++;

    num_line("Lines: ", lines, "");
    num_line("Words: ", words, "");
    num_line("Bytes: ", (unsigned int)matrixfs_size(index), "");
}

static void cmd_grep(const char *word, const char *path)
{
    if (!word[0] || !path[0])
    {
        print("Use: grep WORD FILE", C_ERR);
        return;
    }

    int index = text_file(path, "grep");
    if (index < 0)
        return;

    const char *at = matrixfs_read(index);
    char line[256];
    int shown = 0;

    for (int n = 1; next_line(&at, line, sizeof(line)); n++)
        if (contains_nocase(line, word))
        {
            char out[TERM_COLS + 1], num[12];
            str_number(num, (unsigned int)n);
            str_copy(out, num, sizeof(out));
            str_append(out, ": ", sizeof(out));
            str_append(out, line, sizeof(out));
            print(out, C_TEXT);
            shown++;
        }

    if (!shown)
        print("(no lines with that)", C_DIM);
}

/* echo TEXT, echo TEXT > FILE (replace), echo TEXT >> FILE (add a line). */
static void cmd_echo(const char *args)
{
    char text[INPUT_MAX + 1];
    int i = 0, append = 0;
    const char *target = 0;

    for (; args[i]; i++)
        if (args[i] == '>')
        {
            append = args[i + 1] == '>';
            target = args + i + (append ? 2 : 1);
            break;
        }

    str_copy(text, args, i + 1 < (int)sizeof(text) ? i + 1 : (int)sizeof(text));
    int n = str_len(text);
    while (n && text[n - 1] == ' ')
        text[--n] = 0;

    if (!target)
    {
        print(text, C_TEXT);
        return;
    }

    char path[128];
    next_word(target, path, sizeof(path));

    int index = lookup(path);
    if (index < 0)
    {
        char leaf[FS_NAME_MAX];
        int dir = path[0] ? split_path(path, leaf, sizeof(leaf)) : -1;
        if (dir >= 0)
            index = matrixfs_create_file(dir, leaf, "");
    }

    if (index < 0 || matrixfs_is_directory(index))
    {
        print("echo: couldn't write that file", C_ERR);
        return;
    }

    static char joined[16384];
    joined[0] = 0;
    if (append)
    {
        str_copy(joined, matrixfs_read(index), sizeof(joined));
        if (joined[0] && joined[str_len(joined) - 1] != '\n')
            str_append(joined, "\n", sizeof(joined));
    }
    str_append(joined, text, sizeof(joined));
    str_append(joined, "\n", sizeof(joined));

    if (!matrixfs_write(index, joined))
        print("echo: the disk is full", C_ERR);
}

/* calc 2 * (3 + 4): whole numbers, + - * / % and brackets. */
static const char *calc_at;
static int calc_error;

static long calc_expr(void);

static void calc_space(void) { while (*calc_at == ' ') calc_at++; }

static long calc_value(void)
{
    calc_space();

    if (*calc_at == '(')
    {
        calc_at++;
        long v = calc_expr();
        calc_space();
        if (*calc_at == ')')
            calc_at++;
        else
            calc_error = 1;
        return v;
    }

    if (*calc_at == '-')
    {
        calc_at++;
        return -calc_value();
    }

    if (*calc_at < '0' || *calc_at > '9')
    {
        calc_error = 1;
        return 0;
    }

    long v = 0;
    while (*calc_at >= '0' && *calc_at <= '9')
        v = v * 10 + (*calc_at++ - '0');
    return v;
}

static long calc_term(void)
{
    long v = calc_value();

    for (;;)
    {
        calc_space();
        char op = *calc_at;
        if (op != '*' && op != '/' && op != '%' && op != 'x')
            return v;
        calc_at++;
        long r = calc_value();
        if ((op == '/' || op == '%') && r == 0)
        {
            calc_error = 2;
            return 0;
        }
        v = op == '/' ? v / r : op == '%' ? v % r : v * r;
    }
}

static long calc_expr(void)
{
    long v = calc_term();

    for (;;)
    {
        calc_space();
        char op = *calc_at;
        if (op != '+' && op != '-')
            return v;
        calc_at++;
        long r = calc_term();
        v = op == '+' ? v + r : v - r;
    }
}

static void cmd_calc(const char *expr)
{
    calc_at = expr;
    calc_error = 0;
    long v = calc_expr();
    calc_space();

    if (!expr[0] || calc_error == 1 || *calc_at)
    {
        print("Use: calc 12 * (3 + 4)   (whole numbers: + - * / %)", C_ERR);
        return;
    }
    if (calc_error == 2)
    {
        print("calc: can't divide by zero", C_ERR);
        return;
    }

    char num[16], out[24];
    str_number(num, (unsigned int)(v < 0 ? -v : v));
    str_copy(out, v < 0 ? "-" : "", sizeof(out));
    str_append(out, num, sizeof(out));
    print(out, C_OK);
}

/* download URL [NAME]: saves it in /Downloads (shows how it's going). */
static void cmd_download(const char *url, const char *name)
{
    if (!url[0])
    {
        print("Use: download URL [NAME]   (saved in /Downloads)", C_ERR);
        return;
    }

    char full[300];
    if (!contains_nocase(url, "://"))
    {
        str_copy(full, "http://", sizeof(full));
        str_append(full, url, sizeof(full));
    }
    else
        str_copy(full, url, sizeof(full));

    /* The file's name: given, or the end of the address. */
    char leaf[FS_NAME_MAX];
    if (name[0])
        str_copy(leaf, name, sizeof(leaf));
    else
    {
        const char *last = full;
        const char *p = full;
        int slashes = 0;
        for (; *p && *p != '?' && *p != '#'; p++)
            if (*p == '/')
            {
                slashes++;
                last = p + 1;
            }
        int n = (int)(p - last);
        if (slashes < 3 || n <= 0)
            str_copy(leaf, "download.html", sizeof(leaf));
        else
            str_copy(leaf, last, n + 1 < (int)sizeof(leaf) ? n + 1 : (int)sizeof(leaf));
    }

    int dir = matrixfs_find(FS_ROOT, "Downloads");
    if (dir < 0)
        dir = matrixfs_create_directory(FS_ROOT, "Downloads");
    if (dir < 0)
    {
        print("download: no Downloads folder", C_ERR);
        return;
    }

    say("Downloading ", full, C_DIM);
    print("", C_TEXT);                              /* the progress line */
    desktop_render_now();

    int id = net_fetch(full, 0, 0);
    struct app_fetch_info info;
    unsigned int started = timer_ticks(), last_draw = 0;

    for (;;)
    {
        net_poll();
        net_fetch_result(id, &info, 0, 0);
        if (info.state != FETCH_LOADING)
            break;

        if (timer_ticks() - started > 120 * TIMER_HZ)
        {
            info.state = FETCH_FAILED;
            str_copy(info.error, "it took too long", sizeof(info.error));
            break;
        }

        if (timer_ticks() - last_draw >= TIMER_HZ / 2)
        {
            char line[64], num[12];
            str_copy(line, "  ", sizeof(line));
            str_number(num, (unsigned int)info.length / 1024);
            str_append(line, num, sizeof(line));
            str_append(line, " KB so far...", sizeof(line));
            str_copy(lines[line_count - 1], line, TERM_COLS + 1);
            desktop_render_now();
            last_draw = timer_ticks();
        }

        cpu_idle();
    }

    line_count--;                                   /* the progress line goes */

    if (info.state != FETCH_DONE)
    {
        say("download: failed: ", info.error[0] ? info.error : "no answer", C_ERR);
        return;
    }
    if (info.status != 200)
    {
        char num[12];
        str_number(num, (unsigned int)info.status);
        say("download: the site answered ", num, C_ERR);
        return;
    }

    char *data = kmalloc((unsigned int)info.length + 1);
    if (!data)
    {
        print("download: not enough memory", C_ERR);
        return;
    }
    int n = net_fetch_result(id, &info, data, info.length);

    /* Don't overwrite: "song.mp3" -> "song 2.mp3". */
    char final[FS_NAME_MAX];
    str_copy(final, leaf, sizeof(final));
    for (int k = 2; matrixfs_find(dir, final) >= 0 && k < 100; k++)
    {
        char num[8], base[FS_NAME_MAX], ext[FS_NAME_MAX] = "";
        int dot = -1;
        for (int i = 0; leaf[i]; i++)
            if (leaf[i] == '.')
                dot = i;
        str_copy(base, leaf, dot > 0 ? dot + 1 : (int)sizeof(base));
        if (dot > 0)
            str_copy(ext, leaf + dot, sizeof(ext));
        str_number(num, (unsigned int)k);
        str_copy(final, base, sizeof(final));
        str_append(final, " ", sizeof(final));
        str_append(final, num, sizeof(final));
        str_append(final, ext, sizeof(final));
    }

    int index = matrixfs_create_file(dir, final, "");
    if (index < 0 || (n > 0 && !matrixfs_write_bytes(index, data, (unsigned int)n)))
    {
        if (index >= 0)
            matrixfs_delete(index);
        print("download: couldn't save it (too big, or the disk is full)", C_ERR);
    }
    else
    {
        char line[TERM_COLS + 1], num[12];
        str_copy(line, "Saved /Downloads/", sizeof(line));
        str_append(line, final, sizeof(line));
        str_append(line, " (", sizeof(line));
        str_number(num, (unsigned int)n / 1024);
        str_append(line, num, sizeof(line));
        str_append(line, " KB)", sizeof(line));
        print(line, C_OK);
        sound_effect("notification");
    }

    kfree(data);
}

static void cmd_ps(void)
{
    int any = 0;

    print("Windows and apps running:", C_DIM);
    for (int i = 0; i < WIN_COUNT; i++)
        if (windows[i].open)
        {
            char line[80];
            str_copy(line, "  ", sizeof(line));
            str_append(line, windows[i].title ? windows[i].title : "?", sizeof(line));
            if (windows[i].minimized)
                str_append(line, "  (minimized)", sizeof(line));
            print(line, C_TEXT);
            any = 1;
        }

    if (!any)
        print("  (nothing open)", C_DIM);
}

static void cmd_kill(const char *name)
{
    for (int i = 0; i < app_count(); i++)
        if (str_eq_nocase(app_name(i), name))
        {
            int pid = proc_for_app(i);
            if (pid < 0)
                say(app_name(i), " isn't running", C_ERR);
            else
            {
                window_close(WIN_PROC(pid));
                say("Closed ", app_name(i), C_OK);
            }
            return;
        }

    for (int i = 0; i < APP_COUNT; i++)
        if (windows[i].title && str_eq_nocase(windows[i].title, name) && windows[i].open)
        {
            say("Closed ", windows[i].title, C_OK);
            window_close(i);
            return;
        }

    say("kill: nothing running called ", name, C_ERR);
}

static void cmd_history(void)
{
    int oldest = history_count > HISTORY ? history_count - HISTORY : 0;

    for (int i = oldest; i < history_count; i++)
    {
        char line[TERM_COLS + 1], num[12];
        str_number(num, (unsigned int)(i + 1));
        str_copy(line, "  ", sizeof(line));
        str_append(line, num, sizeof(line));
        str_append(line, "  ", sizeof(line));
        str_append(line, history[i % HISTORY], sizeof(line));
        print(line, C_TEXT);
    }
}

/* Tab: finish the command or file name being typed. */
static const char *const command_names[] = {
    "about", "apps", "calc", "cat", "cd", "clear", "cp", "date", "disk", "download",
    "echo", "exit", "find", "grep", "head", "help", "history", "kill", "logout",
    "reboot", "shutdown",
    "ls", "mem", "mkdir", "mv", "net", "open", "ping", "play", "ps", "pwd", "rm",
    "run", "sound", "touch", "tree", "uptime", "wallpaper", "wc", "whoami", "write",
};

static void complete(void)
{
    /* The word the cursor is at the end of. */
    int start = input_cursor;
    while (start > 0 && input[start - 1] != ' ')
        start--;

    char word[INPUT_MAX + 1];
    str_copy(word, input + start, input_cursor - start + 1);

    int first_word = 1;
    for (int i = 0; i < start; i++)
        if (input[i] != ' ')
            first_word = 0;

    char match[FS_NAME_MAX + 2] = "";
    int matches = 0;
    char options[TERM_COLS + 1] = "";

    if (first_word)
    {
        for (unsigned int i = 0; i < sizeof(command_names) / sizeof(command_names[0]); i++)
        {
            char cut[32];
            str_copy(cut, command_names[i], str_len(word) + 1);
            if (str_eq_nocase(cut, word))
            {
                if (!matches)
                    str_copy(match, command_names[i], sizeof(match));
                else
                {
                    /* Keep the part they share. */
                    int k = 0;
                    while (match[k] && match[k] == command_names[i][k])
                        k++;
                    match[k] = 0;
                }
                matches++;
                str_append(options, command_names[i], sizeof(options));
                str_append(options, "  ", sizeof(options));
            }
        }
        if (matches == 1)
            str_append(match, " ", sizeof(match));
    }
    else
    {
        /* A path: complete the last part inside its folder. */
        int slash = -1;
        for (int i = 0; word[i]; i++)
            if (word[i] == '/')
                slash = i;

        int dir = cwd;
        if (slash == 0)
            dir = FS_ROOT;
        else if (slash > 0)
        {
            char folder[128];
            str_copy(folder, word, slash + 1);
            dir = matrixfs_resolve(cwd, folder);
            if (dir < 0 || !matrixfs_is_directory(dir))
                return;
        }

        const char *part = word + slash + 1;
        int list[256];
        int n = matrixfs_list(dir, list, 256);

        for (int i = 0; i < n; i++)
        {
            const char *name = matrixfs_name(list[i]);
            char cut[FS_NAME_MAX];
            str_copy(cut, name, str_len(part) + 1);
            if (!str_eq_nocase(cut, part))
                continue;

            if (!matches)
                str_copy(match, name, sizeof(match));
            else
            {
                int k = 0;
                while (match[k] && lower(match[k]) == lower(name[k]))
                    k++;
                match[k] = 0;
            }
            matches++;
            str_append(options, name, sizeof(options));
            str_append(options, matrixfs_is_directory(list[i]) ? "/  " : "  ", sizeof(options));
        }

        if (matches == 1)
        {
            int index = matrixfs_find(dir, match);
            str_append(match, matrixfs_is_directory(index) ? "/" : " ", sizeof(match));
        }

        /* Put the folder part back in front. */
        char with_folder[INPUT_MAX + 1];
        str_copy(with_folder, word, slash + 2);
        str_append(with_folder, match, sizeof(with_folder));
        str_copy(match, with_folder, sizeof(match));
    }

    if (!matches)
        return;

    if (matches > 1 && str_len(match) <= str_len(word))
    {
        print(options, C_DIM);                      /* show the choices */
        return;
    }

    /* Replace the word with the completion. */
    char rebuilt[INPUT_MAX + 1];
    str_copy(rebuilt, input, start + 1);
    str_append(rebuilt, match, sizeof(rebuilt));
    int cursor = str_len(rebuilt);
    str_append(rebuilt, input + input_cursor, sizeof(rebuilt));
    str_copy(input, rebuilt, sizeof(input));
    input_len = str_len(input);
    input_cursor = cursor > input_len ? input_len : cursor;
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
        print("Files:    ls [FOLDER]   cd FOLDER | ..   pwd   tree [FOLDER]   find NAME", C_TEXT);
        print("          cat FILE   head FILE [N]   wc FILE   grep WORD FILE", C_TEXT);
        print("          touch FILE   mkdir FOLDER   rm NAME   cp FROM TO   mv FROM TO", C_TEXT);
        print("          write FILE TEXT   echo TEXT [> FILE | >> FILE]   open FILE", C_TEXT);
        print("          Paths work too: cd Documents/Work   cat /System/About.txt", C_DIM);
        print("System:   mem   disk   date   uptime   whoami   wallpaper [NAME]", C_TEXT);
        print("Network:  net   ping HOST   download URL [NAME]", C_TEXT);
        print("Apps:     apps   run NAME   ps   kill NAME   play FILE   sound NAME", C_TEXT);
        print("Other:    calc SUM   history   about   clear   logout   exit", C_TEXT);
        print("Power:    shutdown   reboot", C_TEXT);
        print("Tab finishes names, Up / Down bring back commands.", C_DIM);
    }
    else if (str_eq_nocase(command, "about"))
    {
        char line[64], num[8];
        print("MatrixOS 4.9 - MatrixBook desktop", C_ACCENT);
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
    else if (str_eq_nocase(command, "cp")) cmd_cp(name, rest);
    else if (str_eq_nocase(command, "mv")) cmd_mv(name, rest);
    else if (str_eq_nocase(command, "tree"))
    {
        int dir = name[0] ? lookup(name) : cwd;
        char prefix[64] = "";

        if (dir < 0 || !matrixfs_is_directory(dir))
            say("tree: no folder called ", name, C_ERR);
        else
        {
            char path[128];
            matrixfs_path(dir, path, sizeof(path));
            print(path, C_ACCENT);
            tree_lines = 0;
            tree(dir, prefix, 0);
        }
    }
    else if (str_eq_nocase(command, "find"))
    {
        if (!name[0])
            print("Use: find NAME   (part of a name is fine)", C_ERR);
        else
        {
            found_count = 0;
            find(cwd, name, 0);
            if (!found_count)
                print("(nothing found)", C_DIM);
        }
    }
    else if (str_eq_nocase(command, "head")) cmd_head(name, rest);
    else if (str_eq_nocase(command, "wc")) cmd_wc(name);
    else if (str_eq_nocase(command, "grep")) cmd_grep(name, rest);
    else if (str_eq_nocase(command, "echo")) cmd_echo(next_word(input, command, sizeof(command)));
    else if (str_eq_nocase(command, "calc")) cmd_calc(next_word(input, command, sizeof(command)));
    else if (str_eq_nocase(command, "download") || str_eq_nocase(command, "wget")) cmd_download(name, rest);
    else if (str_eq_nocase(command, "ps")) cmd_ps();
    else if (str_eq_nocase(command, "kill")) cmd_kill(name);
    else if (str_eq_nocase(command, "history")) cmd_history();
    else if (str_eq_nocase(command, "play"))
    {
        int index = lookup(name);
        char full[256];

        if (index < 0 || matrixfs_is_directory(index))
            say("play: no file called ", name, C_ERR);
        else
        {
            matrixfs_path(index, full, sizeof(full));
            if (open_path(full) == 0)
                say("Playing ", matrixfs_name(index), C_OK);
            else
                print("play: that isn't a song (WAV or MP3)", C_ERR);
        }
    }
    else if (str_eq_nocase(command, "sound"))
    {
        if (!name[0])
            print("Use: sound NAME   e.g. sound notification, sound error, sound login", C_ERR);
        else if (!sound_effect(name))
            print("sound: no such sound (or sounds are off / no sound card)", C_ERR);
    }
    else if (str_eq_nocase(command, "clear")) line_count = 0;
    else if (str_eq_nocase(command, "logout")) desktop_logout();
    else if (str_eq_nocase(command, "shutdown")) power_off();
    else if (str_eq_nocase(command, "reboot") || str_eq_nocase(command, "restart")) power_restart();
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

        desktop_window_changed(APP_TERMINAL);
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
    else if (k == '\t')
        complete();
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
    desktop_window_changed(APP_TERMINAL);
}
