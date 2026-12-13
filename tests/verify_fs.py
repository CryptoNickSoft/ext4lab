#!/usr/bin/env python3
import struct, sys, hashlib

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

class Fs:
    def __init__(self, path):
        self.d = open(path, "rb").read()
        self.sb = self.d[1024:2048]
        assert struct.unpack_from('<H', self.sb, 0x38)[0] == 0xEF53, "bad magic"
        self.bs = 1024 << struct.unpack_from('<I', self.sb, 0x18)[0]
        self.bpg = struct.unpack_from('<I', self.sb, 0x20)[0]
        self.ipg = struct.unpack_from('<I', self.sb, 0x28)[0]
        self.isz = struct.unpack_from('<H', self.sb, 0x58)[0] or 128
        self.blocks = struct.unpack_from('<I', self.sb, 0x04)[0] | (struct.unpack_from('<I', self.sb, 0x150)[0] << 32)
        self.inodes = struct.unpack_from('<I', self.sb, 0x00)[0]
        self.desc = struct.unpack_from('<H', self.sb, 0xFE)[0]
        if self.desc < 32: self.desc = 32
        self.groups = (self.blocks - struct.unpack_from('<I', self.sb, 0x14)[0] + self.bpg - 1) // self.bpg
        uuid = self.sb[0x68:0x78]
        self.seed = crc32c(0xFFFFFFFF, uuid)
        self.gdt = self.d[self.bs:(self.bs + self.groups * self.desc)]
        self.errors = []
        self.warns = []

    def gd(self, g):
        return self.gdt[g * self.desc:(g + 1) * self.desc]

    def gdv(self, g, fmt, o):
        return struct.unpack_from(fmt, self.gd(g), o)[0]

    def inode_off(self, ino):
        g = (ino - 1) // self.ipg
        idx = (ino - 1) % self.ipg
        t = self.gdv(g, '<I', 0x08) | (self.gdv(g, '<I', 0x28) << 32)
        return t * self.bs + idx * self.isz

    def inode(self, ino):
        return self.d[self.inode_off(ino):self.inode_off(ino) + self.isz]

    def inode_csum(self, ino, raw):
        crc = crc32c(self.seed, struct.pack('<I', ino))
        crc = crc32c(crc, raw[0x64:0x68])
        crc = crc32c(crc, raw[0x00:0x7C])
        crc = crc32c(crc, b'\0\0')
        crc = crc32c(crc, raw[0x7E:0x80])
        crc = crc32c(crc, raw[0x80:0x82])
        crc = crc32c(crc, b'\0\0')
        crc = crc32c(crc, raw[0x84:self.isz])
        return crc

    def read_file(self, ino):
        raw = self.inode(ino)
        size = struct.unpack_from('<I', raw, 0x04)[0] | (struct.unpack_from('<I', raw, 0x6C)[0] << 32)
        flags = struct.unpack_from('<I', raw, 0x20)[0]
        out = bytearray(size)
        covered = 0
        if flags & 0x80000:
            hdr = raw[0x28:0x34]
            magic, entries, mx, depth, gen = struct.unpack('<HHHHI', hdr)
            assert magic == 0xF30A, "bad extent magic"
            def walk(node):
                m, e, mx2, dep, g = struct.unpack_from('<HHHHI', node, 0)
                if dep == 0:
                    for i in range(e):
                        blk, ln, hi, lo = struct.unpack_from('<IHHI', node, 12 + i * 12)
                        uninit = ln > 32768
                        n = ln - 32768 if uninit else ln
                        phys = (hi << 32) | lo
                        for k in range(n):
                            if not uninit:
                                src = (phys + k) * self.bs
                                dst = (blk + k) * self.bs
                                if dst < size:
                                    take = min(self.bs, size - dst)
                                    out[dst:dst + take] = self.d[src:src + take]
                else:
                    for i in range(e):
                        blk, lo, hi, _ = struct.unpack_from('<IIHH', node, 12 + i * 12)
                        child = (hi << 32) | lo
                        walk(self.d[child * self.bs:(child + 1) * self.bs])
            walk(raw[0x28:0x28 + 60])
        else:
            for i in range(12):
                b = struct.unpack_from('<I', raw, 0x28 + i * 4)[0]
                if b:
                    dst = i * self.bs
                    if dst < size:
                        take = min(self.bs, size - dst)
                        out[dst:dst + take] = self.d[b * self.bs:b * self.bs + take]
        return bytes(out)

    def dir_entries(self, ino):
        raw = self.inode(ino)
        size = struct.unpack_from('<I', raw, 0x04)[0]
        data = self.read_file(ino)
        res = []
        for boff in range(0, size, self.bs):
            blk = data[boff:boff + self.bs]
            o = 0
            while o + 8 <= self.bs:
                i, rl, nl, ft = struct.unpack_from('<IHBB', blk, o)
                if rl < 8 or o + rl > self.bs: break
                if i == 0 and ft == 0xDE and nl == 0 and rl == 12: break
                if i != 0 and nl > 0:
                    nm = blk[o + 8:o + 8 + nl].decode('utf-8', 'replace')
                    res.append((nm, i, ft))
                o += rl
        return res

    def dir_tail_ok(self, ino):
        raw = self.inode(ino)
        gen = raw[0x64:0x68]
        size = struct.unpack_from('<I', raw, 0x04)[0]
        data = self.read_file(ino)
        bad = 0
        for boff in range(0, size, self.bs):
            blk = data[boff:boff + self.bs]
            if len(blk) < self.bs: break
            i, rl, nl, ft = struct.unpack_from('<IHBB', blk, self.bs - 12)
            if not (i == 0 and rl == 12 and nl == 0 and ft == 0xDE):
                continue
            stored = struct.unpack_from('<I', blk, self.bs - 4)[0]
            seed = crc32c(self.seed, struct.pack('<I', ino))
            seed = crc32c(seed, gen)
            calc = crc32c(seed, blk[self.bs - 12:self.bs - 4])
            if stored != calc:
                bad += 1
        return bad

    def check(self):
        if self.sb[0x3FC:0x400] != struct.pack('<I', crc32c(0xFFFFFFFF, self.sb[0:0x3FC])):
            self.errors.append("bad superblock checksum")
        totalFb = 0
        totalFi = 0
        for g in range(self.groups):
            gdd = self.gd(g)
            calc = crc32c(self.seed, struct.pack('<I', g))
            calc = crc32c(calc, gdd[0:0x1E])
            calc = crc32c(calc, gdd[0x20:self.desc])
            if struct.unpack_from('<H', gdd, 0x1E)[0] != (calc & 0xFFFF):
                self.errors.append(f"group {g}: bad descriptor checksum")
            bmblk = struct.unpack_from('<I', gdd, 0x00)[0]
            bm = self.d[bmblk * self.bs:(bmblk + 1) * self.bs]
            if struct.unpack_from('<H', gdd, 0x18)[0] != (crc32c(self.seed, bm[0:self.bpg // 8]) & 0xFFFF):
                self.errors.append(f"group {g}: bad block bitmap checksum")
            nblk = min(self.bpg, self.blocks - g * self.bpg)
            used = sum(bin(bm[i]).count("1") for i in range((nblk + 7) // 8))
            used = sum(bin(bm[i] & (0xFF if i * 8 + 8 <= nblk else (1 << (nblk - i * 8)) - 1)).count("1")
                       for i in range((nblk + 7) // 8))
            fb = struct.unpack_from('<H', gdd, 0x0C)[0]
            if nblk - used != fb:
                self.errors.append(f"group {g}: free blocks {nblk-used} != {fb}")
            totalFb += fb
            ibblk = struct.unpack_from('<I', gdd, 0x04)[0]
            ib = self.d[ibblk * self.bs:(ibblk + 1) * self.bs]
            if struct.unpack_from('<H', gdd, 0x1A)[0] != (crc32c(self.seed, ib[0:self.ipg // 8]) & 0xFFFF):
                self.errors.append(f"group {g}: bad inode bitmap checksum")
            iu = sum(bin(ib[i]).count("1") for i in range(self.ipg // 8))
            fi = struct.unpack_from('<H', gdd, 0x0E)[0]
            if self.ipg - iu != fi:
                self.errors.append(f"group {g}: free inodes {self.ipg-iu} != {fi}")
            totalFi += fi
        sbFb = struct.unpack_from('<I', self.sb, 0x0C)[0]
        sbFi = struct.unpack_from('<I', self.sb, 0x10)[0]
        if totalFb != sbFb:
            self.errors.append(f"free blocks sum {totalFb} != sb {sbFb}")
        if totalFi != sbFi:
            self.errors.append(f"free inodes sum {totalFi} != sb {sbFi}")
        # inode checksums for used inodes
        for g in range(self.groups):
            ibblk = struct.unpack_from('<I', self.gd(g), 0x04)[0]
            ib = self.d[ibblk * self.bs:(ibblk + 1) * self.bs]
            t = struct.unpack_from('<I', self.gd(g), 0x08)[0]
            for idx in range(self.ipg):
                if not ((ib[idx >> 3] >> (idx & 7)) & 1):
                    continue
                ino = g * self.ipg + idx + 1
                raw = self.inode(ino)
                links = struct.unpack_from('<H', raw, 0x1A)[0]
                mode = struct.unpack_from('<H', raw, 0x00)[0]
                if links == 0 and mode == 0:
                    continue
                c = self.inode_csum(ino, raw)
                lo = struct.unpack_from('<H', raw, 0x7C)[0]
                hi = struct.unpack_from('<H', raw, 0x82)[0] if self.isz > 128 else 0
                if ((hi << 16) | lo) != c:
                    self.errors.append(f"inode {ino}: bad checksum")
        for ino in self.all_dirs():
            b = self.dir_tail_ok(ino)
            if b:
                self.errors.append(f"dir inode {ino}: {b} bad dir tail checksum(s)")
        for d in self.all_dirs():
            subdirs = sum(1 for nm, i, ft in self.dir_entries(d) if nm not in (".", "..") and ft == 2)
            links = struct.unpack_from('<H', self.inode(d), 0x1A)[0]
            if links != 2 + subdirs and links < 65000:
                self.errors.append(f"dir {d}: links {links} != {2 + subdirs}")

    def all_dirs(self):
        res = [2]
        stack = [2]
        seen = set()
        while stack:
            d = stack.pop()
            if d in seen: continue
            seen.add(d)
            try:
                ents = self.dir_entries(d)
            except Exception:
                continue
            for nm, i, ft in ents:
                if nm in (".", ".."): continue
                if ft == 2 and i not in seen:
                    res.append(i)
                    stack.append(i)
        return res

    def find(self, path):
        cur = 2
        for part in [p for p in path.split('/') if p]:
            for nm, i, ft in self.dir_entries(cur):
                if nm == part:
                    cur = i
                    break
            else:
                return None
        return cur

fs = Fs(sys.argv[1])
fs.check()
for w in fs.warns:
    print("WARN:", w)
for e in fs.errors:
    print("ERROR:", e)
if not fs.errors:
    print("verify: OK")

for p in ["/hello.txt", "/big.bin", "/frag.bin", "/docs/readme.md", "/docs/sub/deep.txt"]:
    i = fs.find(p)
    if i is None:
        print("MISSING:", p)
        continue
    data = fs.read_file(i)
    print("SHA256", p, hashlib.sha256(data).hexdigest())

for p in ["/", "/docs", "/empty", "/bigdir"]:
    i = fs.find(p)
    if i is None:
        print("MISSING DIR:", p)
        continue
    print("DIR", p, "->", [nm for nm, _, _ in fs.dir_entries(i) if nm not in (".", "..")])

sys.exit(1 if fs.errors else 0)