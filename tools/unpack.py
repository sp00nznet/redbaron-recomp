#!/usr/bin/env python3
"""Lay your Red Baron CD out for the lift and the host.

    py -3 tools/unpack.py RedBaron.iso [game]

Takes the CD's image, or the disc's drive or a folder with its REDBARON
directory, and copies that directory (without the Windows manual and
installer) to game/. The lift is of the CD's own programs, Dynamix's June 1994
build: the one it made "to run smoothly and correctly on any machine". A hard
disk copy patched by the 1992 Expansion Disk has older ones, and is refused.
"""
import os
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lift import PCR                                        # noqa: E402
sys.path.insert(0, os.path.join(PCR, 'tools', 'assets'))
from iso_peek import Reader, walk                           # noqa: E402

CRC = {'PS.EXE': 0xF4FD40AA, 'RB.EXE': 0x1AB383E5, 'RBMB.EXE': 0x3E1B0C92}
WINDOWS = ('.DLL', '.MVB', '.ICO', '.PIF', '.INC', '.LST', '.INF', '.MST', '.HLP', '.SCR', '.TXT')
SKIP = ('SETUP.EXE', '_MSTEST.EXE', 'MVIEWER2.EXE', 'WINDYN.EXE', 'WININST.EXE', 'INST.EXE', 'BOOTDISK.EXE',
        'INSTALL.BAT', 'RC2CP.EXE')


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    src, game = sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else 'game'
    files = {}
    if os.path.isdir(src):
        if os.path.isdir(os.path.join(src, 'REDBARON')):
            src = os.path.join(src, 'REDBARON')
        for d, _, names in os.walk(src):
            for n in names:
                p = os.path.join(d, n)
                files[os.path.relpath(p, src).replace('\\', '/').upper()] = lambda p=p: open(p, 'rb').read()
    else:
        r = Reader(src)
        for p, off, size in walk(r):
            if p.upper().startswith('REDBARON/'):
                files[p.upper()[9:].split(';')[0].rstrip('.')] = lambda off=off, size=size: r.read(off, size)
    for n, crc in CRC.items():
        if n not in files:
            sys.exit(f'unpack: no {n} in {src}: this is not the Red Baron CD')
        if zlib.crc32(files[n]()) != crc:
            sys.exit(f'unpack: {n} is not the CD\'s (June 1994). A hard disk copy with the Expansion Disk on it has '
                     'older programs; give this the CD, or its image.')
    n = 0
    for p, get in sorted(files.items()):
        parts = p.split('/')
        if p in SKIP or p.endswith(WINDOWS) or len(parts) > 2 or '..' in parts or ':' in p:
            continue
        out = os.path.join(game, *parts)
        os.makedirs(os.path.dirname(out), exist_ok=True)
        with open(out, 'wb') as f:
            f.write(get())
        n += 1
    print(f'unpack: {n} files from the CD in {game}')


if __name__ == '__main__':
    main()
