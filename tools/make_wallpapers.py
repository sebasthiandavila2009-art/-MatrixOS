"""Build the wallpaper packs.

Source pictures live in assets/wallpapers/*.jpg (the MATRIXBOOK set).
Each one is stored twice in a pack: a full picture (scaled to the
screen when loaded) and a 160x90 thumbnail for Settings, both raw RGB.

Two packs are made:
    assets/wallpapers.bin       small (576x324), written to the disk at
                                sector 2048 - used when the big one is missing
    build/Wallpapers.pack       sharp (1280x720), saved in MatrixFS as
                                /System/Wallpapers.pack

Pack layout (offsets in 512-byte sectors from the start of the pack):
    sector 0: header
        char magic[4] = "MXWP"; u32 version = 1; u32 count;
        u32 full_w, full_h, thumb_w, thumb_h;
        then per wallpaper: char name[16]; u32 full_sector; u32 thumb_sector;
    then the image data, each image starting on a sector boundary.

Run from the repo root (needs Pillow):
    python3 tools/make_wallpapers.py
    python3 tools/make_wallpapers.py --hd-only     # just the big pack
"""
import struct
import sys
from PIL import Image

WALLPAPERS = [            # order = Settings order; first is the default
    ('Iridescent Blue', 'assets/wallpapers/iridescent.jpg'),
    ('Blue Purple', 'assets/wallpapers/blue-purple.jpg'),
    ('Emerald Green', 'assets/wallpapers/emerald.jpg'),
    ('Crimson Red', 'assets/wallpapers/crimson.jpg'),
    ('Twilight', 'assets/wallpapers/twilight.jpg'),
    ('Silver Dunes', 'assets/wallpapers/silver-dunes.jpg'),
    ('Sunset Coast', 'assets/wallpapers/sunset.jpg'),
    ('Ice White', 'assets/wallpapers/ice.jpg'),
]
SMALL = (576, 324)
HD = (1280, 720)
THUMB = (160, 90)


def crop_16_9(img):
    w, h = img.size
    if w / h > 16 / 9:
        nw = round(h * 16 / 9)
        x = (w - nw) // 2
        return img.crop((x, 0, x + nw, h))
    nh = round(w * 9 / 16)
    y = (h - nh) // 2
    return img.crop((0, y, w, y + nh))


def sectors(nbytes):
    return (nbytes + 511) // 512


def build(FULL, OUT):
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
    import os
    os.makedirs('build', exist_ok=True)
    if '--hd-only' not in sys.argv:
        build(SMALL, 'assets/wallpapers.bin')
    build(HD, 'build/Wallpapers.pack')
