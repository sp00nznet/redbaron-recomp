#!/usr/bin/env python3
"""
volume.py - Dynamix's resource archive (VOLUME.RMF + VOLUME.00x), the chunks
inside its files, and the LZW they are packed with.

    py tools/volume.py game            # list the archive
    py tools/volume.py game OUTDIR     # and write every file out
    py tools/volume.py                 # self-check, no game needed

VOLUME.RMF: 4 bytes (how names hash), u16 volumes, then per volume a 13-byte
name, u16 count and count * {u32 hash, u32 offset}; at the offset are the
file's 13-byte name, u32 length and its bytes. A chunk is a 4-byte tag and a
u32 length whose top bit says it holds chunks; a packed one starts with a
method byte (0 stored, 2 LZW) and the u32 unpacked length.
"""
import os
import struct
import sys


def read(folder):
    """{file name: bytes} of the archive in folder."""
    rmf = open(os.path.join(folder, 'VOLUME.RMF'), 'rb').read()
    n, = struct.unpack_from('<H', rmf, 4)
    p, out = 6, {}
    for _ in range(n):
        name = rmf[p:p + 13].split(b'\0')[0].decode('ascii')
        files, = struct.unpack_from('<H', rmf, p + 13)
        p += 15
        if not files:                              # the CD's VOLUME.008: listed, empty, not on the disc
            continue
        vol = open(os.path.join(folder, os.path.basename(name)), 'rb').read()
        for _ in range(files):
            _, at = struct.unpack_from('<II', rmf, p)
            p += 8
            size, = struct.unpack_from('<I', vol, at + 13)
            out[vol[at:at + 13].split(b'\0')[0].decode('ascii')] = vol[at + 17:at + 17 + size]
    return out


def lzw(src, size):
    """9-12 bit codes, low bit first, in groups of eight: a reset (256) or a
    wider code starts at the next group."""
    out, pos, width, group = bytearray(), 0, 9, 0
    table = [bytes([i]) for i in range(256)] + [b'']
    prev = None
    while len(out) < size and pos + width <= len(src) * 8:
        b = pos >> 3
        code = int.from_bytes(src[b:b + 4], 'little') >> (pos & 7) & (1 << width) - 1
        pos += width
        group = (group + 1) & 7
        if code == 256:
            pos += width * (-group & 7)
            width, group, prev = 9, 0, None
            del table[257:]
            continue
        s = table[code] if code < len(table) else prev + prev[:1]
        if prev is not None and len(table) < 4096:
            table.append(prev + s[:1])
            if len(table) == 1 << width and width < 12:
                pos += width * (-group & 7)
                width, group = width + 1, 0
        out += s
        prev = s
    return bytes(out)


def chunk(data, *path):
    """The unpacked bytes of e.g. chunk(d, 'OVL:', 'VGA:')."""
    for tag in path:
        p = 0
        while data[p:p + 4] != tag.encode():
            p += 8 + (struct.unpack_from('<I', data, p + 4)[0] & 0x7FFFFFFF)
            if p >= len(data):
                raise KeyError(tag)
        data = data[p + 8:p + 8 + (struct.unpack_from('<I', data, p + 4)[0] & 0x7FFFFFFF)]
    method, size = data[0], struct.unpack_from('<I', data, 1)[0]
    if method not in (0, 2):
        raise ValueError(f'{path}: packing method {method}')
    out = data[5:5 + size] if method == 0 else lzw(data[5:], size)
    if len(out) != size:
        raise ValueError(f'{path}: {len(out)} bytes unpacked, {size} expected')
    return out


def _selftest():
    codes = [65, 66, 257, 259, 256, 67]            # A B AB ABA, reset, C
    bits = pos = 0
    for i, c in enumerate(codes):
        bits |= c << pos
        pos += 9
        if c == 256:
            pos = (i // 8 + 1) * 72
    packed = bits.to_bytes(pos // 8 + 1, 'little')
    assert lzw(packed, 8) == b'ABABABAC', lzw(packed, 8)
    body = b'\x02' + struct.pack('<I', 8) + packed
    inner = b'VGA:' + struct.pack('<I', len(body)) + body
    d = b'XXX:' + struct.pack('<I', 1) + b'z' + b'OVL:' + struct.pack('<I', len(inner) | 1 << 31) + inner
    assert chunk(d, 'OVL:', 'VGA:') == b'ABABABAC'
    print('volume: ok')


if __name__ == '__main__':
    if len(sys.argv) < 2:
        _selftest()
        sys.exit()
    for fname, body in read(sys.argv[1]).items():
        print(f'{fname:13} {len(body):7}')
        if len(sys.argv) > 2:
            os.makedirs(sys.argv[2], exist_ok=True)
            open(os.path.join(sys.argv[2], os.path.basename(fname)), 'wb').write(body)
