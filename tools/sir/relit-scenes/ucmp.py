#!/usr/bin/env python3
"""ucmp.py: the floats that differ between two dumped uniform blocks.   ucmp.py <a.bin> <b.bin> [max lines]"""
import struct, sys
a = open(sys.argv[1], 'rb').read()
b = open(sys.argv[2], 'rb').read()
n = min(len(a), len(b)) // 4
va = struct.unpack('<%df' % n, a[:n * 4])
vb = struct.unpack('<%df' % n, b[:n * 4])
m = int(sys.argv[3]) if len(sys.argv) > 3 else 40
c = 0
for i in range(n):
    if va[i] != vb[i] and not (va[i] != va[i] and vb[i] != vb[i]):
        print(i, '%.4f' % va[i], '%.4f' % vb[i])
        c += 1
        if c >= m:
            break
print(c, 'shown')
