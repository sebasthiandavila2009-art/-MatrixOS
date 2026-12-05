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

    if (mouse_get_packet(&dx, &dy, &dz, &buttons))
    {
        account_add_entropy((unsigned int)(dx * 7 + dy * 13) ^ timer_ticks());

        if (dx || dy)
        {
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
            pending[pending_count].type = EVENT_WHEEL;
            pending[pending_count].wheel = dz;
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
    cpu_idle();
}


/* ========================================
   Drawing helpers
   ======================================== */

/* Frosted dark-blue panel with a faint light rim. */
void ui_glass(int x, int y, int w, int h, int r)
{
    gfx_round_rect(x, y, w, h, r, GLASS, 165);
    gfx_round_outline(x, y, w, h, r, GLASS_EDGE, 55);
}

/* More opaque version for windows and cards that hold text. */
void ui_glass_strong(int x, int y, int w, int h, int r)
{
    gfx_round_rect(x + 4, y + 8, w, h, r, 0x000000, 70);       /* shadow */
    gfx_round_rect(x, y, w, h, r, 0x0A1224, 250);
    gfx_round_outline(x, y, w, h, r, GLASS_EDGE, 60);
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
        gfx_round_rect(x, y, w, h, h / 2, hover ? 0x4A90FF : ACCENT, 255);
        gfx_gradient_v(x + h / 2, y + 1, w - h, h / 2, 0xFFFFFF, ACCENT, 40);
    }
    else
    {
        gfx_round_rect(x, y, w, h, h / 2, 0xFFFFFF, hover ? 40 : 22);
        gfx_round_outline(x, y, w, h, h / 2, GLASS_EDGE, 70);
    }

    gfx_text_centered(&font_ui_bold, x + w / 2, y + (h - font_ui_bold.height) / 2,
                      label, WHITE, 0);
}

void ui_small_button(int x, int y, int w, int h, const char *label, int enabled)
{
    int hover = enabled && mouse_in(x, y, w, h);

    gfx_round_rect(x, y, w, h, 8, 0xFFFFFF, hover ? 38 : 18);
    gfx_round_outline(x, y, w, h, 8, GLASS_EDGE, enabled ? 60 : 25);
    gfx_text_centered(&font_small, x + w / 2, y + (h - font_small.height) / 2,
                      label, enabled ? WHITE : TEXT_FAINT, 0);
}


/* ========================================
   Text fields
   ======================================== */

void field_draw(const struct text_field *f, int focused)
{
    int x = f->x, y = f->y, w = f->w, h = f->h;
    int length = str_len(f->text);

    if (f->label)
        gfx_text(&font_small, x + 2, y - font_small.height - 4, f->label, TEXT_DIM);

    gfx_round_rect(x, y, w, h, 10, 0x060B18, 225);
    gfx_round_outline(x, y, w, h, 10, focused ? ACCENT_GLOW : GLASS_EDGE,
                      focused ? 230 : 60);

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
        int first = length > visible ? length - visible : 0;

        for (int i = first; i < length; i++)
            gfx_circle(x + 18 + (i - first) * spacing, y + h / 2, 4, WHITE, 255);

        caret_x = x + 14 + (length - first) * spacing;
    }
    else
    {
        /* Long text scrolls so the end stays visible. */
        const char *shown = f->text;

        while (*shown && gfx_text_width(&font_ui, shown) > w - 32)
            shown++;

        caret_x = gfx_text(&font_ui, x + 14, text_y, shown, WHITE);
    }

    if (focused)
        gfx_fill(caret_x + 1, y + 10, 2, h - 20, ACCENT_GLOW);

    gfx_reset_clip();
}

void field_clear(struct text_field *f)
{
    for (int i = 0; i <= FIELD_MAX; i++)
        f->text[i] = 0;
}

void field_set(struct text_field *f, const char *text)
{
    field_clear(f);
    str_copy(f->text, text, f->max + 1);
}

int field_key(struct text_field *f, char c)
{
    int length = str_len(f->text);
    int max = f->max < FIELD_MAX ? f->max : FIELD_MAX;

    if (c == '\n')
        return 1;

    if (c == '\b')
    {
        if (length > 0)
            f->text[length - 1] = 0;
    }
    else if (c >= ' ' && c <= '~' && length < max)
    {
        f->text[length] = c;
        f->text[length + 1] = 0;
    }

    return 0;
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
