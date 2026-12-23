"""livetest.py - check that real window input reaches the game.

Runs the built game in its normal window (not --headless) on a private,
invisible desktop with a unique name, and drives it with real WM_KEYDOWN /
WM_KEYUP messages posted to that window, the path a person's keyboard takes.
Frames come from the game's own framebuffer (--shot-at). Nothing appears on the
real screens; muted; a watchdog ends it whatever happens.

    py -3 tools/livetest.py [--exe build/Release/redbaron.exe] [--out work/live]

Passes if the menus answer the keys down to a flown mission, the horizon rolls
while Left is held, and the flying loop keeps its pace on the wall clock.
"""
import argparse, ctypes, ctypes.wintypes as W, os, re, subprocess, sys, tempfile, time

u32, k32 = ctypes.windll.user32, ctypes.windll.kernel32
u32.CreateDesktopW.restype = W.HANDLE
KEYS = {'ENTER': (0x0D, 0x1C), 'ESC': (0x1B, 0x01), 'SPACE': (0x20, 0x39),        # vk, scancode
        'LEFT': (0x25, 0x14B), 'DOWN': (0x28, 0x150)}


class SI(ctypes.Structure):
    _fields_ = [('cb', W.DWORD), ('r', W.LPWSTR), ('desk', W.LPWSTR), ('t', W.LPWSTR)] + \
               [(f'd{i}', W.DWORD) for i in range(8)] + [('show', W.WORD), ('cb2', W.WORD),
               ('r2', ctypes.c_void_p), ('i', W.HANDLE), ('o', W.HANDLE), ('e', W.HANDLE)]


class PI(ctypes.Structure):
    _fields_ = [('hp', W.HANDLE), ('ht', W.HANDLE), ('pid', W.DWORD), ('tid', W.DWORD)]


def window_of(pid, desk):
    found = []
    cb = ctypes.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
    def f(h, _):
        p = W.DWORD(); u32.GetWindowThreadProcessId(h, ctypes.byref(p))
        if p.value == pid and u32.IsWindowVisible(h):
            found.append(h)
        return True
    u32.EnumDesktopWindows(W.HANDLE(desk), cb(f), 0)
    return found[0] if found else None


def key(h, name, down):
    vk, sc = KEYS[name]
    lp = 1 | sc << 16 | (0xC0000000 if not down else 0)
    if not u32.PostMessageW(W.HWND(h), 0x0100 if down else 0x0101, vk, W.LPARAM(ctypes.c_int32(lp & 0xFFFFFFFF).value)):
        print(f'key {name} not posted to window {h}: error {k32.GetLastError()}')


def pixels(path):
    d = open(path, 'rb').read()
    return d[int.from_bytes(d[10:14], 'little'):]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--exe', default='build/Release/redbaron.exe')
    ap.add_argument('--out', default='work/live')
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    name = f'redbaron_live_{os.getpid()}'                       # unique per run
    desk = u32.CreateDesktopW(name, None, None, 0, 0x10000000, None)
    shots = [f'{a.out}/live{t}.bmp' for t in (30000, 33000, 36000)]
    for s in shots:
        if os.path.exists(s): os.remove(s)
    cmd = [os.path.abspath(a.exe), '--mute', '--seconds', '42', '--watchdog', '80', '--save', tempfile.mkdtemp(dir=a.out),
           '--shot-at', ','.join(f'{t}:{s}' for t, s in zip((30000, 33000, 36000), shots))]
    log = open(f'{a.out}/live.log', 'w')
    import msvcrt
    hl = msvcrt.get_osfhandle(log.fileno()); os.set_handle_inheritable(hl, True)
    si = SI(); si.cb = ctypes.sizeof(si); si.desk = name; si.d7 = 0x100; si.o = si.e = hl
    pi = PI()
    if not k32.CreateProcessW(None, ctypes.create_unicode_buffer(subprocess.list2cmdline(cmd)), None, None,
                              True, 0, None, None, ctypes.byref(si), ctypes.byref(pi)):
        raise OSError(ctypes.GetLastError())
    t0 = time.time()
    h = None
    while h is None and time.time() - t0 < 20:
        time.sleep(0.2); h = window_of(pi.pid, desk)
    if h is None:
        k32.TerminateProcess(pi.hp, 1)
        sys.exit('no window on the private desktop (run this from a logged-in session, not over ssh)')
    # past the title; Fly Single Mission; Historic Mission; Begin; no tape
    for t, k in [(5, 'ESC'), (9, 'DOWN'), (10, 'ENTER'), (14, 'ENTER'), (18, 'ENTER'), (25, 'DOWN'), (26, 'ENTER')]:
        while time.time() - t0 < t: time.sleep(0.05)
        h = window_of(pi.pid, desk) or h                        # the presenter makes a new one if Direct3D fails
        key(h, k, True); time.sleep(0.12); key(h, k, False)
    for t, k in [(31, 'LEFT'), (34, 'SPACE')]:                  # held
        while time.time() - t0 < t: time.sleep(0.05)
        key(h, k, True); time.sleep(1.5 if k == 'LEFT' else 3); key(h, k, False)
    while time.time() - t0 < 85 and k32.WaitForSingleObject(pi.hp, 200): pass
    subprocess.run(['taskkill', '/F', '/T', '/PID', str(pi.pid)], capture_output=True)   # by PID only
    u32.CloseDesktop(W.HANDLE(desk)); log.close()
    text = open(f'{a.out}/live.log').read()
    print(text)
    m = re.search(r'(\d+) frames flown, ([\d.]+) a second; the war ran at ([\d.]+)', text)
    level, banked = (pixels(s) if os.path.exists(s) else b'' for s in shots[:2])
    rolled = sum(x != y for x, y in zip(level, banked)) / max(len(level), 1)
    print(f'{rolled:.0%} of the picture changed under a held Left; frames in {a.out}')
    ok = m and int(m[1]) > 100 and 0.93 < float(m[3]) < 1.07 and rolled > 0.05
    print('PASS' if ok else 'FAIL')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
