"""Build build/Icons.pack, the app icons, saved in MatrixFS as /System/Icons.pack.

Source pictures: assets/icons/NAME.png, 128x128 with transparency.
The Calendar icon is blank: MatrixOS writes the month and day on it.

Pack layout (little-endian):
    char magic[4] = "MXIC"; u32 version = 2; u32 count; u32 size;
    then per picture: char name[16]; u32 offset (bytes from the start); u32 w, h;
    then the pictures, w*h pixels each, as u32 0xAARRGGBB.
The icons are size x size; extra pictures (like the laptop in Settings)
keep their own size.

Run from the repo root (needs Pillow): python3 tools/make_icon_pack.py
"""
import os
import struct
from PIL import Image

# Order matters: it's the ICON_* numbering in include/matrixos.h.
ICONS = ['hub', 'files', 'terminal', 'settings', 'calculator', 'generic',
         'clock', 'photos', 'music', 'web', 'notes', 'snake', 'videos',
         'mail', 'calendar', 'mcloud', 'trash']
EXTRA = ['laptop']          # pictures kept at their own size, after the icons
SIZE = 128
OUT = 'build/Icons.pack'


def main():
    names = ICONS + EXTRA
    header = bytearray(b'MXIC' + struct.pack('<III', 2, len(names), SIZE))
    offset = len(header) + 28 * len(names)
    body = bytearray()

    for name in names:
        img = Image.open('assets/icons/%s.png' % name).convert('RGBA')
        if name in ICONS:
            img = img.resize((SIZE, SIZE), Image.LANCZOS)
        header += name.encode().ljust(16, b'\0') + struct.pack('<III', offset + len(body), *img.size)
        for r, g, b, a in img.get_flattened_data() if hasattr(img, 'get_flattened_data') else img.getdata():
            body += struct.pack('<I', (a << 24) | (r << 16) | (g << 8) | b)

    os.makedirs('build', exist_ok=True)
    open(OUT, 'wb').write(bytes(header) + bytes(body))
    print('%s: %d pictures, %d KB' % (OUT, len(names), (len(header) + len(body)) // 1024))


if __name__ == '__main__':
    main()
