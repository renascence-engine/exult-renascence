#!/usr/bin/env python3
"""ublock.py: print floats of a dumped uniform block.   ublock.py <uniform_blockN.bin> <first float> <count>"""
import struct, sys
d = open(sys.argv[1], 'rb').read()
f, n = int(sys.argv[2]), int(sys.argv[3])
v = struct.unpack('<%df' % (len(d) // 4), d)
print(' '.join('%.3f' % x for x in v[f:f + n]))
