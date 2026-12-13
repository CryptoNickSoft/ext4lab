#!/usr/bin/env python3
import struct, sys, time

BS = 4096
BLOCKS = int(sys.argv[2]) if len(sys.argv) > 2 else 8192
BPG = 32768
IPG = 1024
INODES = 1024
INODE_SIZE = 256
DESC_SIZE = 64
ROOT_INO = 2

FEAT_COMPAT = 0x0020
FEAT_INCOMPAT = 0x0002 | 0x0040 | 0x0080 | 0x0200
FEAT_RO = 0x0001 | 0x0002 | 0x0008 | 0x0020 | 0x0040 | 0x0400

POLY = 0x82F63B78
_tab = None
def tab():
    global _tab
    if _tab is None:
        t = []
        for i in range(256):
            c = i
            for _ in range(8):
                c = (c >> 1) ^ (POLY if (c & 1) else 0)
            t.append(c & 0xffffffff)
        _tab = t
    return _tab

def crc32c(crc, data):
    t = tab()
    for b in data:
        crc = t[(crc ^ b) & 0xFF] ^ (crc >> 8)
    return crc & 0xffffffff

UUID = bytes.fromhex("112233445566778899aabbccddeeff00")
SEED = crc32c(0xFFFFFFFF, UUID)
NOW = int(time.time())

img = bytearray(BS * BLOCKS)
used_blocks = set(range(68))
nextblk = 68

def alloc(n):
    global nextblk
    s = nextblk
    for i in range(n):
        used_blocks.add(nextblk + i)
    nextblk += n
    return s

def wr(off, data):
    img[off:off + len(data)] = data

blk_root = alloc(1)
blk_hello = alloc(1)
blk_big = alloc(49)
blk_frag1 = alloc(1)
blk_docs = alloc(1)
blk_readme = alloc(1)
blk_sub = alloc(1)
blk_deep = alloc(1)
blk_frag2 = alloc(2)
blk_empty = alloc(1)
blk_bdroot = alloc(1)
blk_bdleaf = alloc(1)
blk_f = [alloc(1) for _ in range(4)]

used_inodes = set(range(1, 25))
dirs = {ROOT_INO, 13, 15, 18, 19}
free_blocks = BLOCKS - len(used_blocks)
free_inodes = INODES - len(used_inodes)

sb = bytearray(1024)
def sw32(o, v): struct.pack_into('<I', sb, o, v & 0xffffffff)
def sw16(o, v): struct.pack_into('<H', sb, o, v & 0xffff)
sw32(0x00, INODES); sw32(0x04, BLOCKS); sw32(0x08, 0)
sw32(0x0C, free_blocks); sw32(0x10, free_inodes)
sw32(0x14, 0); sw32(0x18, 2); sw32(0x1C, 2)
sw32(0x20, BPG); sw32(0x24, BPG); sw32(0x28, IPG)
sw32(0x2C, NOW); sw32(0x30, NOW)
sw16(0x34, 1); sw16(0x36, 0xFFFF); sw16(0x38, 0xEF53)
sw16(0x3A, 1); sw16(0x3C, 1); sw16(0x3E, 0)
sw32(0x40, NOW); sw32(0x44, 0); sw32(0x48, 0); sw32(0x4C, 1)
sw16(0x50, 0); sw16(0x52, 0); sw32(0x54, 11)
sw16(0x58, INODE_SIZE); sw16(0x5A, 0)
sw32(0x5C, FEAT_COMPAT); sw32(0x60, FEAT_INCOMPAT); sw32(0x64, FEAT_RO)
sb[0x68:0x78] = UUID
sb[0x78:0x80] = b"TESTVOL\0"
sw16(0xFE, DESC_SIZE)
sw32(0x108, NOW)
sw16(0x15C, 32); sw16(0x15E, 32)
sb[0x175] = 1
sb[0x3FC:0x400] = struct.pack('<I', crc32c(0xFFFFFFFF, sb[0:0x3FC]))
wr(1024, sb)

def drec(ino, name, ftype, rec_len):
    b = name.encode()
    body = struct.pack('<IHBB', ino, rec_len, len(b), ftype) + b
    if len(body) > rec_len:
        raise ValueError("rec_len too small")
    return body + b'\0' * (rec_len - len(body))

def dir_block(entries, dino):
    usable = BS - 12
    blk = bytearray(BS)
    off = 0
    for idx, (ino, name, ftype) in enumerate(entries):
        need = 8 + ((len(name.encode()) + 3) & ~3)
        rec = usable - off if idx == len(entries) - 1 else need
        body = drec(ino, name, ftype, rec)
        blk[off:off + len(body)] = body
        off += rec
    struct.pack_into('<IHBB', blk, BS - 12, 0, 12, 0, 0xDE)
    seed = crc32c(SEED, struct.pack('<I', dino))
    seed = crc32c(seed, b'\0\0\0\0')
    struct.pack_into('<I', blk, BS - 4, crc32c(seed, blk[BS - 12:BS - 4]))
    return blk

def inode_csum(ino, raw):
    crc = crc32c(SEED, struct.pack('<I', ino))
    crc = crc32c(crc, raw[0x64:0x68])
    crc = crc32c(crc, raw[0x00:0x7C])
    crc = crc32c(crc, b'\0\0')
    crc = crc32c(crc, raw[0x7E:0x80])
    crc = crc32c(crc, raw[0x80:0x82])
    crc = crc32c(crc, b'\0\0')
    crc = crc32c(crc, raw[0x84:INODE_SIZE])
    return crc

ITABLE = 4
def inode_off(ino):
    return ITABLE * BS + (ino - 1) * INODE_SIZE

def put_inode(ino, mode, links, size, blocks512, extents=None, fast_symlink=None,
              flags=0x80000, index=False):
    raw = bytearray(INODE_SIZE)
    struct.pack_into('<H', raw, 0x00, mode)
    struct.pack_into('<I', raw, 0x04, size & 0xffffffff)
    struct.pack_into('<I', raw, 0x08, NOW)
    struct.pack_into('<I', raw, 0x0C, NOW)
    struct.pack_into('<I', raw, 0x10, NOW)
    struct.pack_into('<H', raw, 0x1A, links)
    struct.pack_into('<I', raw, 0x1C, blocks512 & 0xffffffff)
    struct.pack_into('<I', raw, 0x20, flags | (0x1000 if index else 0))
    struct.pack_into('<I', raw, 0x6C, (size >> 32) & 0xffffffff)
    if fast_symlink is not None:
        b = fast_symlink.encode()
        raw[0x28:0x28 + len(b)] = b
    elif extents:
        struct.pack_into('<HHHHI', raw, 0x28, 0xF30A, len(extents), 4, 0, 0)
        o = 0x28 + 12
        for (lblk, pblk, n, uninit) in extents:
            ln = (n + 32768) if uninit else n
            struct.pack_into('<IHHI', raw, o, lblk, ln, (pblk >> 32) & 0xffff, pblk & 0xffffffff)
            o += 12
    struct.pack_into('<H', raw, 0x80, 32)
    c = inode_csum(ino, raw)
    struct.pack_into('<H', raw, 0x7C, c & 0xFFFF)
    struct.pack_into('<H', raw, 0x82, (c >> 16) & 0xFFFF)
    wr(inode_off(ino), raw)

root_entries = [
    (ROOT_INO, ".", 2), (ROOT_INO, "..", 2),
    (11, "hello.txt", 1), (12, "big.bin", 1), (24, "frag.bin", 1),
    (13, "docs", 2), (17, "link", 7), (18, "empty", 2), (19, "bigdir", 2),
]
docs_entries = [(13, ".", 2), (ROOT_INO, "..", 2), (14, "readme.md", 1), (15, "sub", 2)]
sub_entries = [(15, ".", 2), (13, "..", 2), (16, "deep.txt", 1)]
empty_entries = [(18, ".", 2), (ROOT_INO, "..", 2)]
bd_entries = [(20, "f0", 1), (21, "f1", 1), (22, "f2", 1), (23, "f3", 1)]

wr(blk_root * BS, dir_block(root_entries, ROOT_INO))
wr(blk_docs * BS, dir_block(docs_entries, 13))
wr(blk_sub * BS, dir_block(sub_entries, 15))
wr(blk_empty * BS, dir_block(empty_entries, 18))
wr(blk_bdleaf * BS, dir_block(bd_entries, 19))

bx = bytearray(BS)
struct.pack_into('<IHBB', bx, 0, 19, 12, 1, 2); bx[8:9] = b'.'
struct.pack_into('<IHBB', bx, 12, ROOT_INO, BS - 12, 2, 2); bx[20:22] = b'..'
wr(blk_bdroot * BS, bx)

wr(blk_hello * BS, b"Hello from ext4!\n")
big = bytes(((i * 7 + 3) & 0xFF) for i in range(200000))
wr(blk_big * BS, big)
wr(blk_frag1 * BS, b"A" * BS)
wr(blk_frag2 * BS, b"B" * (2 * BS))
wr(blk_readme * BS, b"# readme\nline two\n")
wr(blk_deep * BS, b"deep content\n")
for i, b in enumerate(blk_f):
    wr(b * BS, ("file %d\n" % i).encode())

for ino in range(1, 11):
    raw = bytearray(INODE_SIZE)
    c = inode_csum(ino, raw)
    struct.pack_into('<H', raw, 0x7C, c & 0xFFFF)
    struct.pack_into('<H', raw, 0x82, (c >> 16) & 0xFFFF)
    wr(inode_off(ino), raw)

put_inode(ROOT_INO, 0o40755, 5, BS, BS // 512, extents=[(0, blk_root, 1, False)])
put_inode(13, 0o40755, 3, BS, BS // 512, extents=[(0, blk_docs, 1, False)])
put_inode(15, 0o40755, 2, BS, BS // 512, extents=[(0, blk_sub, 1, False)])
put_inode(18, 0o40755, 2, BS, BS // 512, extents=[(0, blk_empty, 1, False)])
put_inode(19, 0o40755, 2, 2 * BS, 2 * BS // 512,
          extents=[(0, blk_bdroot, 1, False), (1, blk_bdleaf, 1, False)], index=True)

put_inode(11, 0o100644, 1, 17, 8, extents=[(0, blk_hello, 1, False)])
put_inode(12, 0o100644, 1, 200000, 392, extents=[(0, blk_big, 49, False)])
put_inode(14, 0o100644, 1, 20, 8, extents=[(0, blk_readme, 1, False)])
put_inode(16, 0o100644, 1, 13, 8, extents=[(0, blk_deep, 1, False)])
put_inode(17, 0o120777, 1, 10, 0, fast_symlink="/hello.txt", flags=0)
put_inode(24, 0o100644, 1, 3 * BS, 24,
          extents=[(0, blk_frag1, 1, False), (1, blk_frag2, 2, False)])
for i in range(4):
    put_inode(20 + i, 0o100644, 1, 7, 8, extents=[(0, blk_f[i], 1, False)])

bm = bytearray(BS)
for b in used_blocks:
    bm[b >> 3] |= (1 << (b & 7))
wr(2 * BS, bm)
ibm = bytearray(BS)
for i in used_inodes:
    ibm[(i - 1) >> 3] |= (1 << ((i - 1) & 7))
wr(3 * BS, ibm)

gd = bytearray(DESC_SIZE)
struct.pack_into('<III', gd, 0x00, 2, 3, 4)
struct.pack_into('<HHH', gd, 0x0C, free_blocks, free_inodes, len(dirs))
bc = crc32c(SEED, bm[0:BPG // 8])
struct.pack_into('<H', gd, 0x18, bc & 0xFFFF)
struct.pack_into('<H', gd, 0x38, (bc >> 16) & 0xFFFF)
ic = crc32c(SEED, ibm[0:IPG // 8])
struct.pack_into('<H', gd, 0x1A, ic & 0xFFFF)
struct.pack_into('<H', gd, 0x3A, (ic >> 16) & 0xFFFF)
struct.pack_into('<H', gd, 0x1C, INODES - len(used_inodes))
g = crc32c(SEED, struct.pack('<I', 0))
g = crc32c(g, gd[0:0x1E])
g = crc32c(g, gd[0x20:DESC_SIZE])
struct.pack_into('<H', gd, 0x1E, g & 0xFFFF)
wr(BS, gd)

out = sys.argv[1] if len(sys.argv) > 1 else "test.ext4"
with open(out, "wb") as f:
    f.write(img)
print("written", out, len(img), "free_blocks", free_blocks, "free_inodes", free_inodes,
      "used_blocks", len(used_blocks))