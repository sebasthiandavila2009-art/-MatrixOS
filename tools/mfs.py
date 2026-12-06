#!/usr/bin/env python3
"""
MatrixFS 2 disk tool: copy files onto (and off) a MatrixOS disk image
while MatrixOS isn't running.

  python3 tools/mfs.py ls  build/matrixos.img [/Folder]
  python3 tools/mfs.py put build/matrixos.img photo.jpg /Documents/photo.jpg
  python3 tools/mfs.py get build/matrixos.img /Documents/note.txt note.txt
  python3 tools/mfs.py mkdir build/matrixos.img /Pictures

Close QEMU first: MatrixOS keeps the file list in memory and would
overwrite the changes.
"""
import struct, sys

SECTOR = 512
BLOCK = 4096
FS_START = 16384 * SECTOR          # byte offset of block 0
MAX_INODES = 2048
INODE_SIZE = 128
INODE_BLOCK = 2
DIRECT = 12
PER_INDIRECT = BLOCK // 4
NAME_MAX = 64
TYPE_FILE, TYPE_DIR = 1, 2
INODE_FMT = '<BBBBII12II64s'       # used type flags pad size parent direct[12] indirect name


class Disk:
    def __init__(self, path):
        self.f = open(path, 'r+b')
        self.f.seek(FS_START)
        sb = self.f.read(16)
        if sb[:4] != b'MXF2':
            sys.exit('This disk has no MatrixFS 2 on it yet: start MatrixOS once first.')
        self.block_count = struct.unpack('<I', sb[8:12])[0]
        self.bitmap = bytearray(self.read_block(1))
        table = b''.join(self.read_block(INODE_BLOCK + i) for i in range(MAX_INODES * INODE_SIZE // BLOCK))
        self.inodes = [list(struct.unpack(INODE_FMT, table[i * INODE_SIZE:(i + 1) * INODE_SIZE]))
                       for i in range(MAX_INODES)]

    def read_block(self, b):
        self.f.seek(FS_START + b * BLOCK)
        return self.f.read(BLOCK).ljust(BLOCK, b'\0')

    def write_block(self, b, data):
        self.f.seek(FS_START + b * BLOCK)
        self.f.write(data.ljust(BLOCK, b'\0'))

    def save_inode(self, i):
        data = struct.pack(INODE_FMT, *self.inodes[i])
        self.f.seek(FS_START + INODE_BLOCK * BLOCK + i * INODE_SIZE)
        self.f.write(data)

    def save_bitmap(self):
        self.write_block(1, bytes(self.bitmap))

    def alloc_block(self):
        for b in range(INODE_BLOCK + MAX_INODES * INODE_SIZE // BLOCK, self.block_count):
            if not self.bitmap[b >> 3] & (1 << (b & 7)):
                self.bitmap[b >> 3] |= 1 << (b & 7)
                return b
        sys.exit('The disk is full.')

    def free_block(self, b):
        self.bitmap[b >> 3] &= ~(1 << (b & 7)) & 255

    @staticmethod
    def name(n):
        return n[19].split(b'\0')[0].decode('latin-1')

    def children(self, parent):
        return [i for i, n in enumerate(self.inodes) if n[0] and i != 0 and n[5] == parent]

    def resolve(self, path):
        cur = 0
        for part in [p for p in path.split('/') if p]:
            match = [i for i in self.children(cur) if self.name(self.inodes[i]).lower() == part.lower()]
            if not match:
                return -1
            cur = match[0]
        return cur

    def new_inode(self, parent, name, kind):
        for i in range(1, MAX_INODES):
            if not self.inodes[i][0]:
                self.inodes[i] = [1, kind, 0, 0, 0, parent] + [0] * DIRECT + [0, name.encode('latin-1')[:NAME_MAX - 1]]
                return i
        sys.exit('No room for more files (2048 at most).')

    def blocks_of(self, i):
        n = self.inodes[i]
        blocks = [b for b in n[6:6 + DIRECT] if b]
        if n[18]:
            blocks += [b for b in struct.unpack('<%dI' % PER_INDIRECT, self.read_block(n[18])) if b]
        return blocks

    def read_file(self, i):
        size = self.inodes[i][4]
        return b''.join(self.read_block(b) for b in self.blocks_of(i))[:size]

    def write_file(self, i, data):
        n = self.inodes[i]
        need = (len(data) + BLOCK - 1) // BLOCK
        if need > DIRECT + PER_INDIRECT:
            sys.exit('Too big: MatrixFS files can be up to %d KB.' % ((DIRECT + PER_INDIRECT) * 4))
        for b in self.blocks_of(i):
            self.free_block(b)
        if n[18]:
            self.free_block(n[18])
        blocks = [self.alloc_block() for _ in range(need)]
        for k, b in enumerate(blocks):
            self.write_block(b, data[k * BLOCK:(k + 1) * BLOCK])
        direct = blocks[:DIRECT] + [0] * (DIRECT - len(blocks[:DIRECT]))
        indirect = 0
        if len(blocks) > DIRECT:
            indirect = self.alloc_block()
            rest = blocks[DIRECT:]
            self.write_block(indirect, struct.pack('<%dI' % len(rest), *rest))
        n[4] = len(data)
        n[6:6 + DIRECT] = direct
        n[18] = indirect
        self.save_inode(i)
        self.save_bitmap()

    def mkdirs(self, path):
        cur = 0
        for part in [p for p in path.split('/') if p]:
            match = [i for i in self.children(cur) if self.name(self.inodes[i]).lower() == part.lower()]
            if match:
                cur = match[0]
                if self.inodes[cur][1] != TYPE_DIR:
                    sys.exit('%s is a file, not a folder.' % part)
            else:
                cur = self.new_inode(cur, part, TYPE_DIR)
                self.save_inode(cur)
        return cur


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    cmd, image = sys.argv[1], sys.argv[2]
    d = Disk(image)

    if cmd == 'ls':
        path = sys.argv[3] if len(sys.argv) > 3 else '/'
        i = d.resolve(path)
        if i < 0:
            sys.exit('Not found: ' + path)
        for c in sorted(d.children(i), key=lambda c: (d.inodes[c][1] != TYPE_DIR, d.name(d.inodes[c]).lower())):
            n = d.inodes[c]
            print('%-40s %s' % (d.name(n), 'folder' if n[1] == TYPE_DIR else '%d bytes' % n[4]))
    elif cmd == 'put' and len(sys.argv) == 5:
        data = open(sys.argv[3], 'rb').read()
        dest = sys.argv[4]
        folder, _, name = dest.rstrip('/').rpartition('/')
        if not name:
            sys.exit('Give the full path on the MatrixOS disk, like /Documents/photo.jpg')
        parent = d.mkdirs(folder)
        i = d.resolve(dest)
        if i < 0:
            i = d.new_inode(parent, name, TYPE_FILE)
        elif d.inodes[i][1] == TYPE_DIR:
            sys.exit(dest + ' is a folder.')
        d.write_file(i, data)
        print('Copied %s to %s (%d KB)' % (sys.argv[3], dest, (len(data) + 1023) // 1024))
    elif cmd == 'get' and len(sys.argv) == 5:
        i = d.resolve(sys.argv[3])
        if i < 0 or d.inodes[i][1] != TYPE_FILE:
            sys.exit('Not a file: ' + sys.argv[3])
        open(sys.argv[4], 'wb').write(d.read_file(i))
    elif cmd == 'mkdir' and len(sys.argv) == 4:
        d.mkdirs(sys.argv[3])
    else:
        sys.exit(__doc__)


if __name__ == '__main__':
    main()
