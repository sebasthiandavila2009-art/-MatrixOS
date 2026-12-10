/*
 * MatrixOS UI toolkit - see include/ui.h
 */
#include "../include/ui.h"

int mouse_x = 0;
int mouse_y = 0;
int mouse_down = 0;

const char *const month_names[12] = {
    "January", "February", "March", "April", "May", "June", "July",
    "August", "September", "October", "November", "December",
};
const char *const month_short[12] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun",
    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
};
const char *const weekday_names[7] = {
    "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday",
};
const char *const weekday_short[7] = {
    "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat",
};


/* ========================================
   Input
   ======================================== */

/* Events produced from one mouse packet, handed out one at a time. */
static struct event pending[4];
static int pending_count = 0;
static int pending_next = 0;

void ui_input_reset(void)
{
    int dx, dy, dz;
    unsigned char buttons;

    while (keyboard_get_char())
        ;
    while (mouse_get_packet(&dx, &dy, &dz, &buttons))
        mouse_down = buttons & 1;

    pending_count = pending_next = 0;
}

int ui_next_event(struct event *e)
{
    int dx, dy, dz;
    unsigned char buttons;
    char c;

    e->type = EVENT_NONE;
    e->wheel = 0;
    e->key = 0;

    if (pending_next < pending_count)
    {
        *e = pending[pending_next++];
        return 1;
    }

    pending_count = pending_next = 0;
    keyboard_watch();

    if (mouse_get_packet(&dx, &dy, &dz, &buttons))
    {
        account_add_entropy((unsigned int)(dx * 7 + dy * 13) ^ timer_ticks());

        if (dx || dy)
        {
            /* Pointer speed setting: half, normal or double. */
            static int rem_x = 0, rem_y = 0;
            int speed = settings_get(SET_MOUSE_SPEED);
            int num = speed == 0 ? 1 : speed == 2 ? 2 : 1;
            int den = speed == 0 ? 2 : 1;

            rem_x += dx * num;
            rem_y += dy * num;
            dx = rem_x / den;
            dy = rem_y / den;
            rem_x -= dx * den;
            rem_y -= dy * den;

            mouse_x += dx;
            mouse_y -= dy;

            if (mouse_x < 0) mouse_x = 0;
            if (mouse_y < 0) mouse_y = 0;
            if (mouse_x > screen_width - 1) mouse_x = screen_width - 1;
            if (mouse_y > screen_height - 1) mouse_y = screen_height - 1;

            cursor_show(mouse_x, mouse_y);
            pending[pending_count].type = EVENT_MOVE;
            pending[pending_count].wheel = 0;
            pending[pending_count].key = 0;
            pending_count++;
        }

        int down = buttons & 1;

        if (down != mouse_down)
        {
            mouse_down = down;
            pending[pending_count].type = down ? EVENT_PRESS : EVENT_RELEASE;
            pending[pending_count].wheel = 0;
            pending[pending_count].key = 0;
            pending_count++;
        }

        if (dz)
        {
            /* Scroll speed setting: 1, 2 or 4 steps per notch. */
            static const int scroll_steps[3] = { 1, 2, 4 };

            pending[pending_count].type = EVENT_WHEEL;
            pending[pending_count].wheel = dz * scroll_steps[settings_get(SET_SCROLL_SPEED)];
            pending[pending_count].key = 0;
            pending_count++;
        }

        if (pending_count)
        {
            *e = pending[pending_next++];
            return 1;
        }

        return ui_next_event(e);
    }

    c = keyboard_get_char();

    if (c)
    {
        account_add_entropy(timer_ticks() * 31 + (unsigned char)c);
        e->type = EVENT_KEY;
        e->key = c;
        return 1;
    }

    return 0;
}

void ui_wait(void)
{
    net_poll();             /* keep the network going while we wait */
    cpu_idle();
}


/* ========================================
   Drawing helpers
   ======================================== */

/* Frosted panel with a faint rim (colours from the theme). */
void ui_glass(int x, int y, int w, int h, int r)
{
    gfx_round_rect(x, y, w, h, r, theme.panel, theme.panel_alpha);
    gfx_round_outline(x, y, w, h, r, theme.edge, theme.edge_alpha);
}

/* Almost solid version for windows and cards that hold text. */
void ui_glass_strong(int x, int y, int w, int h, int r)
{
    gfx_round_rect(x + 4, y + 8, w, h, r, theme.shadow, theme.shadow_alpha);
    gfx_round_rect(x, y, w, h, r, theme.window, 255);
    gfx_round_outline(x, y, w, h, r, theme.edge, theme.edge_alpha + 5);
}

/* Subtle highlight drawn over something the mouse is on. */
void ui_hover(int x, int y, int w, int h, int r, int strength)
{
    gfx_round_rect(x, y, w, h, r, theme.hover, theme.light ? strength / 2 : strength);
}

/* Soft glow around a shape: a few outlines fading outwards. */
void ui_glow_outline(int x, int y, int w, int h, int r, color_t c)
{
    static const int alphas[] = { 200, 70, 34, 16, 8 };

    for (int i = 0; i < 5; i++)
        gfx_round_outline(x - i, y - i, w + 2 * i, h + 2 * i, r + i, c, alphas[i]);
}

void ui_button(int x, int y, int w, int h, const char *label, int primary)
{
    int hover = mouse_in(x, y, w, h);

    if (primary)
    {
        gfx_round_rect(x, y, w, h, h / 2, hover ? ACCENT_GLOW : ACCENT, 255);
        gfx_gradient_v(x + h / 2, y + 1, w - h, h / 2, 0xFFFFFF, ACCENT, 40);
    }
    else
    {
        ui_hover(x, y, w, h, h / 2, hover ? 40 : 22);
        gfx_round_outline(x, y, w, h, h / 2, theme.edge, theme.edge_alpha + 15);
    }

    gfx_text_centered(&font_ui_bold, x + w / 2, y + (h - font_ui_bold.height) / 2,
                      label, primary ? WHITE : TEXT, 0);
}

void ui_small_button(int x, int y, int w, int h, const char *label, int enabled)
{
    int hover = enabled && mouse_in(x, y, w, h);

    ui_hover(x, y, w, h, 8, hover ? 38 : 18);
    gfx_round_outline(x, y, w, h, 8, theme.edge, enabled ? theme.edge_alpha + 5 : theme.edge_alpha / 2);
    gfx_text_centered(&font_small, x + w / 2, y + (h - font_small.height) / 2,
                      label, enabled ? TEXT : TEXT_FAINT, 0);
}

/* On/off switch, 44x24. */
void ui_toggle(int x, int y, int on)
{
    gfx_round_rect(x, y, 44, 24, 12, on ? ACCENT : (theme.light ? 0xC5CBD6 : 0x3A4150), 255);
    gfx_circle(on ? x + 32 : x + 12, y + 12, 9, WHITE, 255);
}

/* A row of joined buttons, one of them selected. */
void ui_segmented(int x, int y, int w, int h, const char *const *labels, int count, int selected)
{
    int seg = w / count;

    ui_hover(x, y, w, h, 10, 18);
    gfx_round_outline(x, y, w, h, 10, theme.edge, theme.edge_alpha);

    for (int i = 0; i < count; i++)
    {
        int sx = x + i * seg;

        if (i == selected)
            gfx_round_rect(sx + 3, y + 3, seg - 6, h - 6, 8, ACCENT, 255);
        else if (mouse_in(sx, y, seg, h))
            ui_hover(sx + 3, y + 3, seg - 6, h - 6, 8, 22);

        gfx_text_centered(i == selected ? &font_ui_bold : &font_ui, sx + seg / 2,
                          y + (h - font_ui.height) / 2, labels[i],
                          i == selected ? WHITE : TEXT, 0);
    }
}

int ui_segment_hit(int x, int y, int w, int h, int count)
{
    if (!mouse_in(x, y, w, h))
        return -1;

    int i = (mouse_x - x) / (w / count);
    return i < count ? i : count - 1;
}

/* Colour dot; a ring shows the selected one. */
void ui_swatch(int cx, int cy, int r, color_t c, int selected)
{
    if (selected)
        gfx_round_outline(cx - r - 4, cy - r - 4, 2 * r + 8, 2 * r + 8, r + 4, TEXT, 220);
    else if (mouse_in(cx - r, cy - r, 2 * r, 2 * r))
        gfx_round_outline(cx - r - 3, cy - r - 3, 2 * r + 6, 2 * r + 6, r + 3, TEXT, 90);

    gfx_circle(cx, cy, r, c, 255);
}


/* ========================================
   Text fields
   ======================================== */

static int field_cursor(const struct text_field *f)
{
    int length = str_len(f->text);

    return f->cursor < 0 ? 0 : f->cursor > length ? length : f->cursor;
}

/* Width of the first n characters. */
static int prefix_width(const char *text, int n)
{
    char buf[FIELD_MAX + 1];

    str_copy(buf, text, n + 1 < (int)sizeof(buf) ? n + 1 : (int)sizeof(buf));
    return gfx_text_width(&font_ui, buf);
}

/* First character shown, so the cursor stays inside the box. */
static int field_first(const struct text_field *f, int room)
{
    int cursor = field_cursor(f);
    int first = 0;

    while (first < cursor && prefix_width(f->text + first, cursor - first) > room)
        first++;

    return first;
}

void field_draw(const struct text_field *f, int focused)
{
    int x = f->x, y = f->y, w = f->w, h = f->h;
    int length = str_len(f->text);
    int cursor = field_cursor(f);

    if (f->label)
        gfx_text(&font_small, x + 2, y - font_small.height - 4, f->label, TEXT_DIM);

    gfx_round_rect(x, y, w, h, 10, theme.field, 225);
    gfx_round_outline(x, y, w, h, 10, focused ? ACCENT_GLOW : theme.edge,
                      focused ? 230 : theme.edge_alpha + 10);

    gfx_set_clip(x + 10, y, w - 20, h);

    int text_y = y + (h - font_ui.height) / 2;
    int caret_x;

    if (length == 0 && f->placeholder && !focused)
    {
        gfx_text(&font_ui, x + 14, text_y, f->placeholder, TEXT_FAINT);
        caret_x = x + 14;
    }
    else if (f->masked)
    {
        int spacing = 12;
        int visible = (w - 32) / spacing;
        int first = cursor > visible ? cursor - visible : 0;

        if (focused && f->all && length)
            gfx_round_rect(x + 10, y + 8, (length - first) * spacing + 4, h - 16, 5, ACCENT, 120);

        for (int i = first; i < length; i++)
            gfx_circle(x + 18 + (i - first) * spacing, y + h / 2, 4, TEXT, 255);

        caret_x = x + 14 + (cursor - first) * spacing;
    }
    else
    {
        /* Long text scrolls so the cursor stays visible. */
        int first = field_first(f, w - 32);

        if (focused && f->all && length)
            gfx_round_rect(x + 12, y + 8, gfx_text_width(&font_ui, f->text + first) + 4, h - 16, 5,
                           ACCENT, 120);

        gfx_text(&font_ui, x + 14, text_y, f->text + first, TEXT);
        caret_x = x + 14 + prefix_width(f->text + first, cursor - first);
    }

    if (focused && !f->all)
        gfx_fill(caret_x + 1, y + 10, 2, h - 20, ACCENT_GLOW);

    gfx_reset_clip();
}

void field_clear(struct text_field *f)
{
    for (int i = 0; i <= FIELD_MAX; i++)
        f->text[i] = 0;

    f->cursor = 0;
    f->all = 0;
}

void field_set(struct text_field *f, const char *text)
{
    field_clear(f);
    str_copy(f->text, text, f->max + 1);
    f->cursor = str_len(f->text);
}

void field_click(struct text_field *f, int click_x)
{
    int length = str_len(f->text);

    f->all = 0;

    if (f->masked)
    {
        f->cursor = length;
        return;
    }

    int first = field_first(f, f->w - 32);
    int best = first;

    for (int i = first; i <= length; i++)
    {
        int cx = f->x + 14 + prefix_width(f->text + first, i - first);

        if (cx <= click_x + 3)
            best = i;
    }

    f->cursor = best;
}

static void field_insert(struct text_field *f, const char *text)
{
    int max = f->max < FIELD_MAX ? f->max : FIELD_MAX;

    for (; *text; text++)
    {
        char c = *text;
        int length = str_len(f->text);
        int cursor = field_cursor(f);

        if (c < ' ' || c > '~' || length >= max)
            continue;

        for (int i = length; i >= cursor; i--)
            f->text[i + 1] = f->text[i];

        f->text[cursor] = c;
        f->cursor = cursor + 1;
    }
}

int field_key(struct text_field *f, char c)
{
    int length = str_len(f->text);
    int cursor = field_cursor(f);

    if (c == '\n')
        return 1;

    switch (c)
    {
    case KEY_SELECT_ALL:
        f->all = length > 0;
        return 0;

    case KEY_COPY:
    case KEY_CUT:
        /* Passwords never go to the clipboard. */
        if (!f->masked)
            clipboard_set(f->text, length);
        if (c == KEY_CUT && !f->masked)
            field_clear(f);
        return 0;

    case KEY_LEFT: case KEY_SEL_LEFT:
        f->cursor = f->all ? 0 : cursor > 0 ? cursor - 1 : 0;
        f->all = 0;
        return 0;

    case KEY_RIGHT: case KEY_SEL_RIGHT:
        f->cursor = f->all ? length : cursor < length ? cursor + 1 : length;
        f->all = 0;
        return 0;

    case KEY_HOME: case KEY_SEL_HOME: case KEY_UP:
        f->cursor = 0;
        f->all = 0;
        return 0;

    case KEY_END: case KEY_SEL_END: case KEY_DOWN:
        f->cursor = length;
        f->all = 0;
        return 0;
    }

    /* Typing, deleting or pasting over a full selection replaces it. */
    if (f->all && (c == '\b' || c == KEY_DELETE || c == KEY_PASTE || (c >= ' ' && c <= '~')))
    {
        field_clear(f);
        if (c == '\b' || c == KEY_DELETE)
            return 0;
        length = cursor = 0;
    }

    if (c == '\b')
    {
        if (cursor > 0)
        {
            for (int i = cursor - 1; i < length; i++)
                f->text[i] = f->text[i + 1];
            f->cursor = cursor - 1;
        }
    }
    else if (c == KEY_DELETE)
    {
        if (cursor < length)
            for (int i = cursor; i < length; i++)
                f->text[i] = f->text[i + 1];
    }
    else if (c == KEY_PASTE)
    {
        /* One line only: stop at the first line break. */
        char line[FIELD_MAX + 1];
        const char *clip = clipboard_get();
        int n = 0;

        while (clip[n] && clip[n] != '\n' && n < FIELD_MAX)
        {
            line[n] = clip[n];
            n++;
        }
        line[n] = 0;
        field_insert(f, line);
    }
    else if (c >= ' ' && c <= '~')
    {
        char one[2] = { c, 0 };
        field_insert(f, one);
    }

    return 0;
}


/* ========================================
   Clipboard
   ======================================== */

#define CLIPBOARD_MAX (256 * 1024)

static char *clipboard = 0;

void clipboard_set(const char *text, int length)
{
    if (!clipboard)
        clipboard = kmalloc(CLIPBOARD_MAX + 1);

    if (!clipboard)
        return;

    if (length > CLIPBOARD_MAX)
        length = CLIPBOARD_MAX;

    for (int i = 0; i < length; i++)
        clipboard[i] = text[i];
    clipboard[length] = 0;
}

const char *clipboard_get(void)
{
    return clipboard ? clipboard : "";
}


/* ========================================
   Strings
   ======================================== */

/* First letter of a name, upper-cased, for avatar circles. */
void str_initial(char out[2], const char *name)
{
    char c = name[0];

    if (c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');

    out[0] = c;
    out[1] = 0;
}

int str_len(const char *s)
{
    int n = 0;

    while (s[n])
        n++;

    return n;
}

int str_eq(const char *a, const char *b)
{
    while (*a && *a == *b)
    {
        a++;
        b++;
    }

    return *a == *b;
}

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

int str_eq_nocase(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b))
    {
        a++;
        b++;
    }

    return lower(*a) == lower(*b);
}

void str_copy(char *dst, const char *src, int max)
{
    int i = 0;

    while (src[i] && i < max - 1)
    {
        dst[i] = src[i];
        i++;
    }

    dst[i] = 0;
}

void str_append(char *dst, const char *src, int max)
{
    int n = str_len(dst);

    str_copy(dst + n, src, max - n);
}

void str_number(char *out, unsigned int value)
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

void str_time_12h(char *out, int hour, int minute)
{
    int h = hour % 12;

    if (h == 0)
        h = 12;

    char num[4];
    str_number(num, (unsigned int)h);
    str_copy(out, num, 12);

    int n = str_len(out);
    out[n++] = ':';
    out[n++] = (char)('0' + minute / 10);
    out[n++] = (char)('0' + minute % 10);
    out[n++] = ' ';
    out[n++] = hour < 12 ? 'A' : 'P';
    out[n++] = 'M';
    out[n] = 0;
}
