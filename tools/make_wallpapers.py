"""Build assets/wallpapers.bin, the wallpaper pack written to the disk image.

Source images live in assets/wallpapers/*.png. Each one is stored twice:
a full 800x450 picture (scaled up to the screen when loaded) and a
160x90 thumbnail for the Settings app, both as raw RGB.

Pack layout (all offsets in 512-byte sectors from the start of the pack):
    sector 0: header
        char magic[4] = "MXWP"; u32 version = 1; u32 count;
        u32 full_w, full_h, thumb_w, thumb_h;
        then per wallpaper: char name[16]; u32 full_sector; u32 thumb_sector;
    then the image data, each image starting on a sector boundary.

Run from the repo root (needs Pillow):
    python3 tools/make_wallpapers.py            # rebuild the pack
    python3 tools/make_wallpapers.py --import   # re-crop the reference images
The generated pack is committed, so normal builds don't need Python.
"""
import struct
import sys
from PIL import Image

WALLPAPERS = [            # order = Settings order; first is the default
    ('Blue', 'assets/wallpapers/blue.png'),
    ('Silver', 'assets/wallpapers/silver.png'),
    ('Pink', 'assets/wallpapers/pink.png'),
    ('Red', 'assets/wallpapers/red.png'),
    ('Spectrum', 'assets/wallpapers/spectrum.png'),
]
FULL = (800, 450)
THUMB = (160, 90)
OUT = 'assets/wallpapers.bin'


def crop_16_9(img):
    w, h = img.size
    if w / h > 16 / 9:
        nw = round(h * 16 / 9)
        x = (w - nw) // 2
        return img.crop((x, 0, x + nw, h))
    nh = round(w * 9 / 16)
    y = (h - nh) // 2
    return img.crop((0, y, w, y + nh))


def import_references(grid_path, spectrum_path):
    """Cut the 2x2 reference grid into four wallpapers (+ the spectrum one)."""
    grid = Image.open(grid_path).convert('RGB')
    inset = 3
    quads = {
        'silver': (0, 0, 790, 490),
        'blue': (798, 0, 1586, 490),
        'pink': (0, 497, 790, 992),
        'red': (798, 497, 1586, 992),
    }
    for name, (x0, y0, x1, y1) in quads.items():
        q = grid.crop((x0 + inset, y0 + inset, x1 - inset, y1 - inset))
        crop_16_9(q).save('assets/wallpapers/%s.png' % name)
    crop_16_9(Image.open(spectrum_path).convert('RGB')).save('assets/wallpapers/spectrum.png')


def sectors(nbytes):
    return (nbytes + 511) // 512


def main():
    if '--import' in sys.argv:
        args = [a for a in sys.argv[1:] if a != '--import']
        import_references(args[0], args[1])

    header = bytearray(b'MXWP' + struct.pack('<IIIIII', 1, len(WALLPAPERS),
                                             FULL[0], FULL[1], THUMB[0], THUMB[1]))
    body = bytearray()
    next_sector = 1
    entries = []

    for name, path in WALLPAPERS:
        img = crop_16_9(Image.open(path).convert('RGB'))
        full = img.resize(FULL, Image.LANCZOS).tobytes()
        thumb = img.resize(THUMB, Image.LANCZOS).tobytes()

        full_sector = next_sector
        body += full + bytes(sectors(len(full)) * 512 - len(full))
        next_sector += sectors(len(full))

        thumb_sector = next_sector
        body += thumb + bytes(sectors(len(thumb)) * 512 - len(thumb))
        next_sector += sectors(len(thumb))

        entries.append((name, full_sector, thumb_sector))

    for name, fs, ts in entries:
        header += name.encode()[:15].ljust(16, b'\0') + struct.pack('<II', fs, ts)

    header += bytes(512 - len(header))
    open(OUT, 'wb').write(bytes(header) + bytes(body))
    print('%s: %d wallpapers, %d sectors' % (OUT, len(entries), next_sector))


if __name__ == '__main__':
    main()
