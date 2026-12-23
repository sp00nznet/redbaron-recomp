"""hdcheck.py - the HD and smooth settings change the picture and nothing else.

Flies one script three times, headless and muted: as the game is, with --hd at
the game's own size, and with --hd --smooth. The game's memory at the end must be
the same byte for byte, and the redrawn world must match the game's own picture
to within a pixel nearly everywhere.

    py -3 tools/hdcheck.py [--exe build/Release/redbaron.exe] [--data game] [--out work/hdcheck]
"""
import argparse, os, subprocess, sys, tempfile

KEYS = ('3000:ESC,6000:DOWN,7000:ENTER,10000:ENTER,14000:ENTER,16500:DOWN,17500:ENTER,22000:LEFT+1500,'
        '25000:SPACE+3000,30000:F7,35000:RIGHT+2000,40000:F2,44000:F3,48000:F5,52000:F9')
SHOTS = range(20000, 60000, 2500)


def rows(path):
    d = open(path, 'rb').read()
    at, w = int.from_bytes(d[10:14], 'little'), int.from_bytes(d[18:22], 'little')
    px = memoryview(d)[at:].cast('I')
    return w, [px[i:i + w].tolist() for i in range(0, len(px), w)]


def far(a, b):
    """Pixels of a that no pixel of b within one of them has, in percent."""
    (w, a), (_, b) = a, b
    n = 0
    for y, row in enumerate(a):
        for x, c in enumerate(row):
            if b[y][x] != c and not any(c in b[j][max(0, x - 1):x + 2] for j in range(max(0, y - 1), min(len(b), y + 2))):
                n += 1
    return 100 * n / (w * len(a))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--exe', default='build/Release/redbaron.exe')
    ap.add_argument('--data', default='game')
    ap.add_argument('--out', default='work/hdcheck')
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    mem = {}
    for name, opts in (('classic', ['--classic']), ('hd', ['--hd', '--size', '320x200']),
                       ('smooth', ['--hd', '--smooth', '--size', '1280x960'])):
        dump = os.path.join(a.out, name + '.bin')
        subprocess.run([os.path.abspath(a.exe), '--headless', '--mute', '--watchdog', '300', '--seconds', '60', '--data', a.data,
                        '--save', tempfile.mkdtemp(dir=a.out), '--keys', KEYS,
                        '--shot-at', ','.join(f'{t}:{a.out}/{name}{t}.bmp' for t in SHOTS)] + opts,
                       env=dict(os.environ, RB_MEMDUMP=dump, PCRECOMP_MUTE='1'), check=True, stdin=subprocess.DEVNULL)
        mem[name] = open(dump, 'rb').read()
    same = mem['classic'] == mem['hd'] == mem['smooth']
    worst = max(far(rows(f'{a.out}/classic{t}.bmp'), rows(f'{a.out}/hd{t}.bmp')) for t in SHOTS)
    print(f"the game's memory after 60 s: {'the same' if same else 'DIFFERENT'}; "
          f"the picture: at most {worst:.2f}% of it further than a pixel off")
    ok = same and worst < 0.5
    print('PASS' if ok else 'FAIL')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
