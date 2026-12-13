"""Write the art set: a FLEX file with the palette (record 0), the manifest (record 1), then sprites.

Sprite record: u16 w, u16 h, s16 hotx, s16 hoty, then w*h palette indices packed with PackBits.
Format reference: gumps/Hires_assets.h.
"""
import struct


def packbits(data):
    out = bytearray()
    i, n = 0, len(data)
    while i < n:
        j = i
        while j + 1 < n and data[j + 1] == data[i] and j - i < 127:
            j += 1
        run = j - i + 1
        if run >= 3:
            out += bytes([257 - run, data[i]])
            i += run
            continue
        k = i
        while k < n and k - i < 128 and not (k + 2 < n and data[k] == data[k + 1] == data[k + 2]):
            k += 1
        k = max(k, i + 1)
        out += bytes([k - i - 1]) + bytes(data[i:k])
        i = k
    return bytes(out)


def sprite_record(w, h, hotx, hoty, flat):
    return struct.pack("<HHhh", w, h, hotx, hoty) + packbits(bytes(flat))


def write_flex(path, title, records):
    head = bytearray(0x80)
    head[:len(title)] = title.encode("ascii")[:0x4F]
    struct.pack_into("<III", head, 0x50, 0xFFFF1A00, len(records), 0xCC)
    table = bytearray(len(records) * 8)
    body = bytearray()
    base = 0x80 + len(records) * 8
    for i, r in enumerate(records):
        struct.pack_into("<II", table, i * 8, base + len(body), len(r))
        body += r
    open(path, "wb").write(bytes(head) + bytes(table) + bytes(body))
