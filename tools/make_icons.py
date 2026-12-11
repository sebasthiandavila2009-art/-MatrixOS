"""Draw the MatrixOS logo and icons into kernel/icons.c.

Everything is drawn here with Pillow at 4x size and scaled down, so the
edges come out smooth. The kernel just copies the finished pixels.

  - logo_*:  the MatrixOS "M" from assets/logo.png, as grey + alpha
  - icon_*:  app tiles (rounded glass squares) in full colour (ARGB)
  - glyph_*: single-colour symbols (alpha only) for the sidebar etc.

Run from the repo root after changing artwork (needs Pillow):
    python3 tools/make_icons.py
"""
import math
from PIL import Image, ImageDraw, ImageFont, ImageFilter

SS = 4   # supersampling factor
MONO = '/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf'

LOGO_SIZES = [('logo_huge', 150), ('logo_card', 84), ('logo_medium', 60),
              ('logo_small', 30), ('logo_tiny', 22)]


# ---------------------------------------------------------------- helpers

def vertical_gradient(size, top, bottom):
    w, h = size
    img = Image.new('RGBA', size)
    px = img.load()
    for y in range(h):
        t = y / max(1, h - 1)
        c = tuple(round(top[i] + (bottom[i] - top[i]) * t) for i in range(4))
        for x in range(w):
            px[x, y] = c
    return img


def rounded_mask(size, radius):
    m = Image.new('L', size, 0)
    ImageDraw.Draw(m).rounded_rectangle((0, 0, size[0] - 1, size[1] - 1), radius, fill=255)
    return m


def finish(img, size):
    return img.resize((size, size), Image.LANCZOS)


def tile_base(size, glow=(70, 130, 255)):
    """Dark glass tile with a soft blue rim, like the reference dock."""
    S = size * SS
    r = int(S * 0.24)
    tile = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    body = vertical_gradient((S, S), (22, 40, 82, 255), (8, 16, 38, 255))
    tile.paste(body, (0, 0), rounded_mask((S, S), r))

    # top sheen
    sheen = vertical_gradient((S, S // 2), (255, 255, 255, 46), (255, 255, 255, 0))
    sheen_mask = Image.new('L', (S, S), 0)
    sheen_mask.paste(rounded_mask((S, S), r).crop((0, 0, S, S // 2)), (0, 0))
    layer = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    layer.paste(sheen, (0, 0))
    tile = Image.alpha_composite(tile, Image.composite(layer, Image.new('RGBA', (S, S)), sheen_mask))

    # rim
    rim = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(rim).rounded_rectangle((SS, SS, S - SS - 1, S - SS - 1), r - SS,
                                          outline=glow + (170,), width=int(SS * 1.6))
    return Image.alpha_composite(tile, rim)


def folder_shape(S, top=(90, 175, 255), bottom=(10, 95, 245)):
    img = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    back = (int(S * 0.10), int(S * 0.16), int(S * 0.90), int(S * 0.84))
    tab = (int(S * 0.10), int(S * 0.12), int(S * 0.45), int(S * 0.30))
    d.rounded_rectangle(tab, int(S * 0.05), fill=(30, 110, 235, 255))
    d.rounded_rectangle(back, int(S * 0.07), fill=(30, 110, 235, 255))
    front = vertical_gradient((S, S), top + (255,), bottom + (255,))
    fm = Image.new('L', (S, S), 0)
    ImageDraw.Draw(fm).rounded_rectangle(
        (int(S * 0.10), int(S * 0.28), int(S * 0.90), int(S * 0.84)), int(S * 0.07), fill=255)
    img.paste(front, (0, 0), fm)
    return img


def file_shape(S):
    img = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((int(S * 0.2), int(S * 0.08), int(S * 0.8), int(S * 0.92)),
                        int(S * 0.08), fill=(236, 242, 255, 255))
    for i, y in enumerate((0.34, 0.48, 0.62)):
        d.rounded_rectangle((int(S * 0.32), int(S * y), int(S * (0.68 if i < 2 else 0.56)),
                             int(S * y + S * 0.05)), int(S * 0.02), fill=(120, 140, 175, 255))
    return img


def gear_shape(S, color=(200, 210, 228, 255), teeth=8):
    img = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    cx = cy = S / 2
    ro, ri, rt = S * 0.30, S * 0.12, S * 0.40
    pts = []
    steps = teeth * 2
    for i in range(steps * 4):
        a = 2 * math.pi * i / (steps * 4)
        tooth = (i // 4) % 2 == 0
        r = rt if tooth else ro
        pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    d.polygon(pts, fill=color)
    d.ellipse((cx - ro, cy - ro, cx + ro, cy + ro), fill=color)
    d.ellipse((cx - ri, cy - ri, cx + ri, cy + ri), fill=(0, 0, 0, 0))
    return img


def logo_gray_alpha(width):
    src = Image.open('assets/logo.png').convert('RGBA')
    src = src.crop(src.getchannel('A').point(lambda a: 255 if a > 128 else 0).getbbox())
    h = round(src.height * width / src.width)
    return src.resize((width, h), Image.LANCZOS)


# ---------------------------------------------------------------- icons

def icon_hub(size):
    base = tile_base(size)
    S = size * SS
    logo = logo_gray_alpha(int(S * 0.58))
    base.alpha_composite(logo, ((S - logo.width) // 2, (S - logo.height) // 2))
    return finish(base, size)


def icon_files(size):
    base = tile_base(size)
    S = size * SS
    f = folder_shape(int(S * 0.70))
    base.alpha_composite(f, ((S - f.width) // 2, (S - f.height) // 2 + SS))
    return finish(base, size)


def icon_terminal(size):
    base = tile_base(size)
    S = size * SS
    d = ImageDraw.Draw(base)
    pad = int(S * 0.20)
    d.rounded_rectangle((pad, int(S * 0.24), S - pad, S - int(S * 0.24)), int(S * 0.06),
                        fill=(4, 8, 18, 255), outline=(90, 140, 255, 200), width=SS)
    font = ImageFont.truetype(MONO, int(S * 0.26))
    d.text((pad + int(S * 0.07), S // 2), '>_', font=font, fill=(110, 255, 160, 255), anchor='lm')
    return finish(base, size)


def icon_settings(size):
    base = tile_base(size)
    S = size * SS
    g = gear_shape(int(S * 0.72))
    base.alpha_composite(g, ((S - g.width) // 2, (S - g.height) // 2))
    return finish(base, size)


def calculator_shape(S):
    """Calculator: light body, dark display, keys with an orange column."""
    img = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    x0, y0, x1, y1 = S * 0.18, S * 0.06, S * 0.82, S * 0.94
    body = vertical_gradient((S, S), (246, 248, 252, 255), (200, 208, 222, 255))
    m = Image.new('L', (S, S), 0)
    ImageDraw.Draw(m).rounded_rectangle((x0, y0, x1, y1), S * 0.10, fill=255)
    img.paste(body, (0, 0), m)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((x0 + S * 0.07, y0 + S * 0.07, x1 - S * 0.07, y0 + S * 0.26),
                        S * 0.04, fill=(28, 36, 52, 255))
    d.rectangle((x1 - S * 0.30, y0 + S * 0.15, x1 - S * 0.11, y0 + S * 0.19), fill=(120, 230, 160, 255))
    kw = (x1 - x0 - S * 0.14 - 2 * S * 0.04) / 3
    for r in range(3):
        for c in range(3):
            kx = x0 + S * 0.07 + c * (kw + S * 0.04)
            ky = y0 + S * 0.34 + r * (S * 0.15)
            col = (255, 149, 0, 255) if c == 2 else (96, 106, 126, 255)
            d.rounded_rectangle((kx, ky, kx + kw, ky + S * 0.11), S * 0.03, fill=col)
    return img


def clock_shape(S):
    """Clock: white face, dark rim, hour marks, hands and an orange second hand."""
    img = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    c, r = S / 2, S * 0.44
    d.ellipse((c - r, c - r, c + r, c + r), fill=(30, 36, 48, 255))
    r2 = r * 0.86
    face = vertical_gradient((S, S), (255, 255, 255, 255), (222, 228, 238, 255))
    m = Image.new('L', (S, S), 0)
    ImageDraw.Draw(m).ellipse((c - r2, c - r2, c + r2, c + r2), fill=255)
    img.paste(face, (0, 0), m)
    d = ImageDraw.Draw(img)
    for i in range(12):
        a = math.radians(i * 30)
        r_in = r2 * (0.74 if i % 3 == 0 else 0.82)
        w = S * (0.045 if i % 3 == 0 else 0.025)
        d.line((c + math.sin(a) * r_in, c - math.cos(a) * r_in,
                c + math.sin(a) * r2 * 0.92, c - math.cos(a) * r2 * 0.92), fill=(40, 46, 60, 255), width=max(1, int(w)))
    def hand(angle, length, width, col):
        a = math.radians(angle)
        d.line((c, c, c + math.sin(a) * length, c - math.cos(a) * length), fill=col, width=int(width))
    hand(300, r2 * 0.5, S * 0.07, (28, 32, 44, 255))
    hand(60, r2 * 0.75, S * 0.05, (28, 32, 44, 255))
    hand(160, r2 * 0.8, S * 0.025, (255, 120, 30, 255))
    d.ellipse((c - S * 0.05, c - S * 0.05, c + S * 0.05, c + S * 0.05), fill=(255, 120, 30, 255))
    return img


def photos_shape(S):
    """Photos: a flower of overlapping coloured petals."""
    img = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    colors = [(255, 158, 0), (255, 214, 10), (120, 212, 70), (40, 200, 160),
              (50, 150, 255), (120, 90, 255), (220, 70, 220), (255, 70, 90)]
    c = S / 2
    for i, col in enumerate(colors):
        layer = Image.new('RGBA', (S, S), (0, 0, 0, 0))
        ImageDraw.Draw(layer).ellipse((c - S * 0.12, c - S * 0.44, c + S * 0.12, c - S * 0.02),
                                      fill=col + (205,))
        layer = layer.rotate(-i * 45, resample=Image.BICUBIC, center=(c, c))
        img.alpha_composite(layer)
    return img


def music_shape(S):
    """Music: a pink-red rounded square with a white double note."""
    img = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    body = vertical_gradient((S, S), (255, 94, 120, 255), (214, 30, 80, 255))
    m = Image.new('L', (S, S), 0)
    ImageDraw.Draw(m).rounded_rectangle((S * 0.1, S * 0.1, S * 0.9, S * 0.9), S * 0.2, fill=255)
    img.paste(body, (0, 0), m)
    d = ImageDraw.Draw(img)
    w = (255, 255, 255, 255)
    d.ellipse((S * 0.24, S * 0.58, S * 0.44, S * 0.74), fill=w)
    d.ellipse((S * 0.54, S * 0.52, S * 0.74, S * 0.68), fill=w)
    d.rectangle((S * 0.39, S * 0.26, S * 0.44, S * 0.66), fill=w)
    d.rectangle((S * 0.69, S * 0.20, S * 0.74, S * 0.60), fill=w)
    d.polygon([(S * 0.39, S * 0.26), (S * 0.74, S * 0.20), (S * 0.74, S * 0.30), (S * 0.39, S * 0.36)], fill=w)
    return img


def web_shape(S):
    """Web: a blue globe with white meridians and latitude lines."""
    img = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    c, r = S / 2, S * 0.42
    body = vertical_gradient((S, S), (80, 190, 255, 255), (20, 90, 230, 255))
    m = Image.new('L', (S, S), 0)
    ImageDraw.Draw(m).ellipse((c - r, c - r, c + r, c + r), fill=255)
    img.paste(body, (0, 0), m)
    lines = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(lines)
    col = (255, 255, 255, 230)
    lw = max(1, int(S * 0.035))
    d.ellipse((c - r, c - r, c + r, c + r), outline=col, width=lw)
    d.ellipse((c - r * 0.45, c - r, c + r * 0.45, c + r), outline=col, width=lw)
    d.line((c, c - r, c, c + r), fill=col, width=lw)
    d.line((c - r, c, c + r, c), fill=col, width=lw)
    for t in (-0.55, 0.55):
        y = c + r * t
        half = r * math.sqrt(1 - t * t)
        d.line((c - half, y, c + half, y), fill=col, width=lw)
    img.alpha_composite(lines)
    return img


def notes_shape(S):
    """Notes: a yellow notepad with lines and a darker top strip."""
    img = Image.new('RGBA', (S, S), (0, 0, 0, 0))
    m = Image.new('L', (S, S), 0)
    ImageDraw.Draw(m).rounded_rectangle((S * 0.14, S * 0.08, S * 0.86, S * 0.92), S * 0.12, fill=255)
    body = vertical_gradient((S, S), (255, 226, 92, 255), (255, 196, 40, 255))
    img.paste(body, (0, 0), m)
    d = ImageDraw.Draw(img)
    top = Image.new('L', (S, S), 0)
    ImageDraw.Draw(top).rectangle((0, 0, S, S * 0.26), fill=255)
    strip = Image.new('RGBA', (S, S), (235, 150, 20, 255))
    img.paste(strip, (0, 0), Image.composite(m, Image.new('L', (S, S), 0), top))
    for i in range(4):
        y = S * (0.40 + i * 0.13)
        d.line((S * 0.26, y, S * 0.74, y), fill=(180, 120, 20, 200), width=max(1, int(S * 0.035)))
    return img


def plain(shape_fn, size):
    return finish(shape_fn(size * SS), size)


# ---------------------------------------------------------------- glyphs (alpha)

def glyph(draw_fn, size):
    S = size * SS
    img = Image.new('L', (S, S), 0)
    draw_fn(ImageDraw.Draw(img), S)
    return img.resize((size, size), Image.LANCZOS)


def g_home(d, S):
    w = int(S * 0.09)
    d.polygon([(S * 0.5, S * 0.12), (S * 0.92, S * 0.50), (S * 0.08, S * 0.50)], fill=255)
    d.rectangle((S * 0.20, S * 0.46, S * 0.80, S * 0.88), fill=255)
    d.rectangle((S * 0.42, S * 0.62, S * 0.58, S * 0.88), fill=0)


def g_folder(d, S):
    w = int(S * 0.08)
    d.rounded_rectangle((S * 0.08, S * 0.22, S * 0.46, S * 0.40), S * 0.04, outline=255, width=w)
    d.rounded_rectangle((S * 0.08, S * 0.32, S * 0.92, S * 0.82), S * 0.06, outline=255, width=w)


def g_terminal(d, S):
    w = int(S * 0.09)
    d.line([(S * 0.14, S * 0.26), (S * 0.42, S * 0.50), (S * 0.14, S * 0.74)], fill=255, width=w, joint='curve')
    d.line([(S * 0.50, S * 0.76), (S * 0.86, S * 0.76)], fill=255, width=w)


def g_gear(d, S):
    g = gear_shape(S, color=(255, 255, 255, 255)).getchannel('A')
    d.bitmap((0, 0), g, fill=255)


def g_power(d, S):
    w = int(S * 0.09)
    d.arc((S * 0.14, S * 0.18, S * 0.86, S * 0.90), 300, 240, fill=255, width=w)
    d.line([(S * 0.5, S * 0.08), (S * 0.5, S * 0.50)], fill=255, width=w)


def g_search(d, S):
    w = int(S * 0.10)
    d.ellipse((S * 0.10, S * 0.10, S * 0.66, S * 0.66), outline=255, width=w)
    d.line([(S * 0.58, S * 0.58), (S * 0.90, S * 0.90)], fill=255, width=int(w * 1.2))


def g_chevron_left(d, S):
    w = int(S * 0.12)
    d.line([(S * 0.62, S * 0.18), (S * 0.32, S * 0.50), (S * 0.62, S * 0.82)], fill=255, width=w, joint='curve')


def g_chevron_right(d, S):
    w = int(S * 0.12)
    d.line([(S * 0.38, S * 0.18), (S * 0.68, S * 0.50), (S * 0.38, S * 0.82)], fill=255, width=w, joint='curve')


def g_close(d, S):
    w = int(S * 0.12)
    d.line([(S * 0.25, S * 0.25), (S * 0.75, S * 0.75)], fill=255, width=w)
    d.line([(S * 0.75, S * 0.25), (S * 0.25, S * 0.75)], fill=255, width=w)


def g_check(d, S):
    w = int(S * 0.14)
    d.line([(S * 0.18, S * 0.52), (S * 0.42, S * 0.76), (S * 0.84, S * 0.26)], fill=255, width=w, joint='curve')


# ---------------------------------------------------------------- output

def emit_rgba(name, img):
    img = img.convert('RGBA')
    w, h = img.size
    px = img.load()
    vals = []
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            vals.append('0x%02x%02x%02x%02x' % (a, r, g, b))
    out = ['static const unsigned int %s_px[%d] = {' % (name, w * h)]
    for i in range(0, len(vals), 12):
        out.append('    ' + ','.join(vals[i:i + 12]) + ',')
    out.append('};')
    out.append('const struct image %s = { %d, %d, %s_px };' % (name, w, h, name))
    return out


def emit_alpha(name, img, ctype='mask'):
    w, h = img.size
    data = img.tobytes()
    out = ['static const unsigned char %s_a[%d] = {' % (name, w * h)]
    for i in range(0, len(data), 32):
        out.append('    ' + ','.join(str(b) for b in data[i:i + 32]) + ',')
    out.append('};')
    out.append('const struct mask %s = { %d, %d, %s_a };' % (name, w, h, name))
    return out


def main():
    lines = ['/* Generated by tools/make_icons.py - do not edit. */',
             '#include "../include/matrixos.h"', '']

    for name, width in LOGO_SIZES:
        lines += emit_rgba(name, logo_gray_alpha(width))

    # App tiles are drawn by the kernel (the tile changes with the
    # Blue / Dark / Light mode); these are the pictures that go on top.
    lines += emit_rgba('art_folder', plain(folder_shape, 38))
    lines += emit_rgba('art_calculator', plain(calculator_shape, 38))
    lines += emit_rgba('art_calculator_small', plain(calculator_shape, 22))
    for name, fn in [('clock', clock_shape), ('photos', photos_shape),
                     ('music', music_shape), ('web', web_shape), ('notes', notes_shape)]:
        lines += emit_rgba('art_' + name, plain(fn, 38))
        lines += emit_rgba('art_' + name + '_small', plain(fn, 22))
    lines += emit_rgba('logo_tile', logo_gray_alpha(32))
    lines += emit_rgba('icon_folder', plain(folder_shape, 56))
    lines += emit_rgba('icon_folder_small', plain(folder_shape, 22))
    lines += emit_rgba('icon_file_small', plain(file_shape, 22))

    for name, fn, size in [('glyph_home', g_home, 22), ('glyph_folder', g_folder, 22),
                           ('glyph_terminal', g_terminal, 22), ('glyph_gear', g_gear, 22),
                           ('glyph_power', g_power, 22), ('glyph_search', g_search, 16),
                           ('glyph_left', g_chevron_left, 14), ('glyph_right', g_chevron_right, 14),
                           ('glyph_close', g_close, 10), ('glyph_check', g_check, 14),
                           ('glyph_gear_big', g_gear, 34)]:
        lines += emit_alpha(name, glyph(fn, size))

    open('kernel/icons.c', 'w', encoding='utf-8').write('\n'.join(lines) + '\n')

    # preview sheet for checking by eye
    prev = Image.new('RGBA', (560, 90), (10, 16, 34, 255))
    x = 10
    prev = Image.new('RGBA', (900, 90), (10, 16, 34, 255))
    for img in (icon_hub(52), icon_files(52), plain(calculator_shape, 52), icon_settings(52),
                plain(folder_shape, 56), logo_gray_alpha(60), plain(clock_shape, 52),
                plain(photos_shape, 52), plain(music_shape, 52), plain(web_shape, 52),
                plain(notes_shape, 52)):
        prev.alpha_composite(img, (x, 15))
        x += 75
    for fn in (g_home, g_folder, g_terminal, g_gear, g_power):
        m = glyph(fn, 22)
        prev.paste(Image.new('RGBA', m.size, (255, 255, 255, 255)), (x, 30), m)
        x += 28
    prev.save('/tmp/icons_preview.png')
    print('wrote kernel/icons.c')


if __name__ == '__main__':
    main()
