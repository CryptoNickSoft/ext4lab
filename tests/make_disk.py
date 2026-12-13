#!/usr/bin/env python3
import struct, sys

src, dst = sys.argv[1], sys.argv[2]
data = open(src, "rb").read()
start_lba = 2048
total = (start_lba * 512) + len(data)
img = bytearray(total)
img[start_lba * 512:start_lba * 512 + len(data)] = data
e = 446
img[e + 0] = 0x00
img[e + 4] = 0x83
struct.pack_into('<I', img, e + 8, start_lba)
struct.pack_into('<I', img, e + 12, len(data) // 512)
img[510] = 0x55
img[511] = 0xAA
open(dst, "wb").write(img)
print("written", dst, total, "partition bytes", len(data))