/*
 * host.c - the modern machine's side: pictures to pcrecomp's shared presenter
 * (runtime/present, docs/PRESENT.md there), its keys and pad back as PC
 * scancodes, waveOut -- or, with --headless, none of that: frames are composed
 * offscreen, so a run never touches the desktop.
 *
 * Scripted input (--keys "ms:KEY,...") presses and releases keys at fixed
 * points in emulated time, which is how the harness walks the menus.
 */
#include "machine.h"
#include "present/present.h"
#include "hd3d.h"
#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#endif

#define FRAME_MAX (640 * 480)
static uint32_t frame[FRAME_MAX];             /* the game thread composes here */
static int fw = 320, fh = 200;                /* its size, and what the mouse is measured in */
int g_size_w = 1440, g_size_h = 1080;         /* --size: the pictures --headless --hd writes */

/* ---- the picture for the window: composed by the game's thread, shown by the window's */

#ifdef _WIN32
static CRITICAL_SECTION lock;
static uint32_t ready[FRAME_MAX], shown[FRAME_MAX];
static int rw, rh, rgraph;
static int mw = 320, mh = 200;                /* what the window showed last: the mouse is in it */

static int rb_frame(present_frame *f)
{
    EnterCriticalSection(&lock);
    int w = rw, h = rh, graph = rgraph, fresh = 0;
    if (graph) fresh = hd_take(); else memcpy(shown, ready, (size_t)w * h * 4);
    LeaveCriticalSection(&lock);
    if (graph) {                              /* our own drawing (hd3d.c), at the window's size */
        static uint32_t *big; static int bw, bh, moving, was;
        int cw = 0, ch = 0;
        if (g_hd) { present_client(&cw, &ch); if (cw * 3 > ch * 4) cw = ch * 4 / 3; else ch = cw * 3 / 4; }
        if (cw > 3840) { cw = 3840; ch = 2880; }
        if (cw < 320 || ch < 200) { cw = 320; ch = rh; }
        if (cw != bw || ch != bh) { free(big); big = malloc((size_t)cw * ch * 4); bw = cw; bh = ch; fresh = 1; }
        if (!big) { bw = 0; return 0; }
        if (fresh || moving || was != g_hd * 2 + g_smooth) moving = hd_compose(big, cw, ch, 0);
        was = g_hd * 2 + g_smooth;
        mw = cw; mh = ch;
        *f = (present_frame){ .px = big, .w = cw, .h = ch, .bpp = 32, .aspect_w = 4, .aspect_h = 3 };
        return 1;
    }
    if (!w) return 0;
    mw = w; mh = h;
    *f = (present_frame){ .px = shown, .w = w, .h = h, .bpp = 32, .aspect_w = 4, .aspect_h = 3 };
    return 1;
}

static void rb_key(int sc, int down)
{
    static uint8_t held[512];
    int k = (sc & 0x7F) | ((sc & 0xFF00) ? 0x100 : 0);
    if (held[k] == !!down) return;            /* the game does its own repeat; nor a key-up whose press a menu took */
    held[k] = (uint8_t)down;
    if (k & 0x100) kbd_scancode(0xE0);
    kbd_scancode((uint8_t)((k & 0x7F) | (down ? 0 : 0x80)));
}

/* The pad on the game port: the left stick is the stick, the right one the
 * rudder and (with the triggers) the throttle, which the game steps up and
 * down while it is held. controller.ini's JOY1 and JOY2 are its two buttons. */
static float pad_axis(float v)
{
    float m = v < 0 ? -v : v;
    m = m < 0.15f ? 0 : m > 0.95f ? 1 : (m - 0.15f) / 0.80f;
    return v < 0 ? -m : m;
}

static void rb_pad(const present_pad *p, unsigned buttons)
{
    float a[4] = { pad_axis(p->lx), pad_axis(p->ly), pad_axis(p->rx), pad_axis(p->ry) + p->lt - p->rt };
    for (int i = 0; i < 4; i++) g_joy.axis[i] = (int)((a[i] < -1 ? -1 : a[i] > 1 ? 1 : a[i]) * 1000);
    g_joy.buttons = buttons & 15;
}

static const char pad_defaults[] =
    "; Red Baron's pad. The left stick flies, the right stick is the rudder\n"
    "; (left, right) and the throttle (up, down); so are the triggers: right up,\n"
    "; left down. JOY1 and JOY2 are the game's joystick buttons: fire, and hold\n"
    "; for the rudder on the stick. Anything else is a key: ENTER, ESCAPE, F1..F12, A..Z\n"
    "a = JOY1\n"
    "b = JOY2\n"
    "x = U\n"
    "y = F7\n"
    "lb = F3\n"
    "rb = F4\n"
    "start = ESCAPE\n"
    "back = F10\n"
    "left_stick = C\n"
    "right_stick = F1\n"
    "dpad_up = UPARROW\n"
    "dpad_down = DOWNARROW\n"
    "dpad_left = LEFTARROW\n"
    "dpad_right = RIGHTARROW\n"
    "stick_deadzone = 0.3\n";

static void rb_mouse(int x, int y, int buttons) { mouse_abs((x + 0.5) / mw, (y + 0.5) / mh, buttons); }
static void rb_mute(int on) { g_opt.mute = on; }

static void rb_menu(void *m)
{
    AppendMenuA((HMENU)m, MF_STRING | (g_hd ? MF_CHECKED : 0), 1, "World at the window's resolution");
    AppendMenuA((HMENU)m, MF_STRING | (g_smooth ? MF_CHECKED : 0), 2, "Smooth motion between the game's frames");
}

static void rb_command(int id)
{
    if (id == 1) present_ini_set_int(present_title.section, "hd", g_hd = !g_hd);
    if (id == 2) present_ini_set_int(present_title.section, "smooth", g_smooth = !g_smooth);
}

present_hooks present_title = {
    .name = "Red Baron", .section = "display", .scale = PRESENT_SHARP,
    .game_keys = PRESENT_KEY_F9 | PRESENT_KEY_F10,      /* the sim's views and its detail menu */
    .menu_key = 0x44, .menu_label = "Detail and realism (the game's F10)",
    .frame = rb_frame, .key = rb_key, .mouse = rb_mouse, .mute = rb_mute,
    .menu = rb_menu, .command = rb_command,
};
#else
#error "Windows only so far (the presenter has an SDL2 side: pcrecomp docs/PRESENT.md)"
#endif

/* ---- the log and the test harness's files ---------------------------------- */

static FILE *wav_out;
static uint64_t wav_samples;

static void wav_header(FILE *f, uint32_t frames)
{
    uint32_t data = frames * 4, riff = 36 + data, fmt = 16, rate = AUDIO_RATE, br = AUDIO_RATE * 4;
    uint16_t pcm = 1, ch = 2, ba = 4, bits = 16;
    fseek(f, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    fwrite(&fmt, 4, 1, f); fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&rate, 4, 1, f);
    fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
}

/* The game's own frame, as a BMP. */
void host_snapshot(const char *path)
{
    uint32_t *px = frame;
    vga_compose(frame, &fw, &fh);
    if (g_opt.headless && (g_hd || g_smooth) && vga_mode() == 0x13 && (px = malloc((size_t)g_size_w * g_size_h * 4)) != NULL) {
        hd_capture(); hd_take();
        fw = g_hd ? g_size_w : 320; fh = g_hd ? g_size_h : fh;
        hd_compose(px, fw, fh, 0);
    }
    FILE *f = fopen(path, "wb");
    if (!f) return;
    uint32_t img = (uint32_t)(fw * fh * 4);
    struct { uint32_t size, zero, off, hs; int32_t w, h; uint16_t planes, bpp; uint32_t comp, img, rest[4]; } b =
        { 54 + img, 0, 54, 40, fw, -fh, 1, 32, 0, img, { 0 } };
    fwrite("BM", 1, 2, f); fwrite(&b, 52, 1, f); fwrite(px, 4, (size_t)fw * fh, f);
    fclose(f);
    if (px != frame) free(px);
}

/* --shot-at "ms:file,...": frames at fixed points in emulated time */
static void shots_due(uint64_t now)
{
    static const char *p;
    static int init;
    if (!init) { init = 1; p = g_opt.shots; }
    while (p && *p) {
        double ms; char path[260]; int n = 0;
        if (sscanf(p, "%lf:%259[^,]%n", &ms, path, &n) < 2) { p = NULL; return; }
        if (now < (uint64_t)(ms * PIT_HZ / 1000.0)) return;
        host_snapshot(path);
        p += n; if (*p == ',') p++;
    }
}

/* ---- scripted keys ----------------------------------------------------------- */

/* sc 0: a click at x,y; -1, -2: the stick, the rudder and throttle at x,y; -3: joystick button x */
typedef struct { uint64_t at; int16_t sc; uint8_t up; int16_t x, y; } KeyEv;
static KeyEv kev[2048];
static int nkev, kev_i;

static int key_by_name(const char *s)
{
    static const struct { const char *n; int sc; } t[] = {
        {"ESC",1},{"ENTER",0x1C},{"SPACE",0x39},{"UP",0x48|0x100},{"DOWN",0x50|0x100},
        {"LEFT",0x4B|0x100},{"RIGHT",0x4D|0x100},{"CTRL",0x1D},{"ALT",0x38},{"SHIFT",0x2A},
        {"TAB",0x0F},{"BKSP",0x0E},{"Y",0x15},{"N",0x31},{"F1",0x3B},{"F2",0x3C},{"F3",0x3D},
        {"F4",0x3E},{"F5",0x3F},{"F6",0x40},{"F7",0x41},{"F8",0x42},{"F9",0x43},{"F10",0x44},
        {"MINUS",0x0C},{"EQUALS",0x0D},{"KP5",0x4C},{"KPPLUS",0x4E},{"KPMINUS",0x4A},{"INS",0x52},{"DEL",0x53},
        {"LBRACKET",0x1A},{"RBRACKET",0x1B},{"COMMA",0x33},{"DOT",0x34},{"KP8",0x48},{"KP2",0x50},{"KP4",0x4B},{"KP6",0x4D},{"1",2},{"2",3},{"3",4},{"4",5},{"5",6},{"6",7},{"7",8},{"8",9},{"9",10},{"0",11},
        {"Q",0x10},{"W",0x11},{"E",0x12},{"R",0x13},{"T",0x14},{"U",0x16},{"I",0x17},{"O",0x18},{"P",0x19},
        {"A",0x1E},{"S",0x1F},{"D",0x20},{"F",0x21},{"G",0x22},{"H",0x23},{"J",0x24},{"K",0x25},{"L",0x26},
        {"Z",0x2C},{"X",0x2D},{"C",0x2E},{"V",0x2F},{"B",0x30},{"M",0x32},{NULL,0}};
    for (int i = 0; t[i].n; i++) if (!_stricmp(s, t[i].n)) return t[i].sc;
    return (int)strtol(s, NULL, 16);
}

static void keys_parse(void)
{
    const char *p = g_opt.keys;
    while (p && *p && nkev < 2000) {
        char name[32]; double ms; int hold = 120, n = 0;
        if (sscanf(p, "%lf:%31[^,]%n", &ms, name, &n) < 2) break;
        char *h = strchr(name, '+');            /* KEY+holdms */
        if (h) { *h = 0; hold = atoi(h + 1); }
        uint64_t at = (uint64_t)(ms * PIT_HZ / 1000.0);
        int cx, cy;
        if (sscanf(name, "CLICK@%d;%d", &cx, &cy) == 2) {   /* left click at game coordinates */
            kev[nkev++] = (KeyEv){ at, 0, 0, (int16_t)cx, (int16_t)cy };
            kev[nkev++] = (KeyEv){ at + (uint64_t)(hold * PIT_HZ / 1000.0), 0, 1, (int16_t)cx, (int16_t)cy };
            p += n; if (*p == ',') p++;
            continue;
        }
        if (sscanf(name, "MOVE@%d;%d", &cx, &cy) == 2) {    /* pointer there, no button */
            kev[nkev++] = (KeyEv){ at, 0, 1, (int16_t)cx, (int16_t)cy };
            p += n; if (*p == ',') p++;
            continue;
        }
        if (sscanf(name, "STICK@%d;%d", &cx, &cy) == 2 || sscanf(name, "RUDDER@%d;%d", &cx, &cy) == 2) {   /* -1000..1000, stays there */
            kev[nkev++] = (KeyEv){ at, name[0] == 'S' ? -1 : -2, 0, (int16_t)cx, (int16_t)cy };
            p += n; if (*p == ',') p++;
            continue;
        }
        if (sscanf(name, "JOY%d", &cx) == 1) {
            kev[nkev++] = (KeyEv){ at, -3, 0, (int16_t)cx, 0 };
            kev[nkev++] = (KeyEv){ at + (uint64_t)(hold * PIT_HZ / 1000.0), -3, 1, (int16_t)cx, 0 };
            p += n; if (*p == ',') p++;
            continue;
        }
        int sc = !strcmp(name, "CLOSE") ? -4 : key_by_name(name);        /* the window's close button */
        kev[nkev++] = (KeyEv){ at, (int16_t)sc, 0, 0, 0 };
        kev[nkev++] = (KeyEv){ at + (uint64_t)(hold * PIT_HZ / 1000.0), (int16_t)sc, 1, 0, 0 };
        p += n; if (*p == ',') p++;
    }
    /* sort by time (insertion; small) */
    for (int i = 1; i < nkev; i++)
        for (int j = i; j > 0 && kev[j].at < kev[j - 1].at; j--) { KeyEv t = kev[j]; kev[j] = kev[j - 1]; kev[j - 1] = t; }
}

static void keys_due(void)
{
    while (kev_i < nkev && kev[kev_i].at <= pit_now()) {
        int sc = kev[kev_i].sc;
        if (!sc) { mouse_abs((kev[kev_i].x + 0.5) / 320, (kev[kev_i].y + 0.5) / 200, kev[kev_i].up ? 0 : 1); kev_i++; continue; }
        if (sc == -4) { g_quit = 2; kev_i++; continue; }
        if (sc == -3) { unsigned b = 1u << ((kev[kev_i].x - 1) & 3); if (kev[kev_i].up) g_joy.buttons &= ~b; else g_joy.buttons |= b; kev_i++; continue; }
        if (sc < 0) { int *a = &g_joy.axis[sc == -1 ? 0 : 2]; a[0] = kev[kev_i].x; a[1] = kev[kev_i].y; kev_i++; continue; }
        if (sc & 0x100) kbd_scancode(0xE0);
        kbd_scancode((uint8_t)((sc & 0x7F) | (kev[kev_i].up ? 0x80 : 0)));
        kev_i++;
    }
}

/* ---- sound -------------------------------------------------------------- */

/* waveOut: a ring the main thread fills and a few buffers cycling under it */
#define WBUF 8
#define WLEN 1024
static HWAVEOUT wout;
static WAVEHDR whdr[WBUF];
static int16_t wdata[WBUF][WLEN * 2];
static int wfill, wcur;

static void wave_open(void)
{
    WAVEFORMATEX f = { WAVE_FORMAT_PCM, 2, AUDIO_RATE, AUDIO_RATE * 4, 4, 16, 0 };
    if (waveOutOpen(&wout, WAVE_MAPPER, &f, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) { wout = NULL; return; }
    for (int i = 0; i < WBUF; i++) {
        whdr[i].lpData = (LPSTR)wdata[i]; whdr[i].dwBufferLength = WLEN * 4;
        waveOutPrepareHeader(wout, &whdr[i], sizeof whdr[i]);
        whdr[i].dwFlags |= WHDR_DONE;
    }
}

static void wave_push(const int16_t *s, int frames)
{
    while (frames > 0) {
        WAVEHDR *h = &whdr[wcur];
        if (!(h->dwFlags & WHDR_DONE)) return;       /* all queued: drop rather than block */
        int n = WLEN - wfill; if (n > frames) n = frames;
        memcpy(&wdata[wcur][wfill * 2], s, n * 4);
        wfill += n; s += n * 2; frames -= n;
        if (wfill == WLEN) {
            h->dwFlags &= ~WHDR_DONE;
            waveOutWrite(wout, h, sizeof *h);
            wfill = 0; wcur = (wcur + 1) % WBUF;
        }
    }
}

void host_audio(const int16_t *s, int frames)
{
    if (wav_out) { fwrite(s, 4, frames, wav_out); wav_samples += frames; }
    static const int16_t quiet[2048 * 2];                 /* audio.c renders at most 2048 at a time */
    if (wout) wave_push(g_opt.mute ? quiet : s, frames);  /* a --wav still gets the sound */
}

/* ---- once per poll ----------------------------------------------------------- */

/* The CD's own settings say JOYSTICK OFF. On the first run, before the player
 * has settings of their own, start with it on (byte 2 of CONTROL.PRF); the
 * game's Preferences turn it off again. */
static void joystick_pref(void)
{
    char from[512], to[512]; uint8_t b[256];
    snprintf(from, sizeof from, "%s/CONTROL.PRF", g_opt.datadir);
    snprintf(to, sizeof to, "%s/CONTROL.PRF", g_opt.savedir);
    FILE *f = fopen(to, "rb");
    if (f) { fclose(f); return; }
    if (!(f = fopen(from, "rb"))) return;
    size_t n = fread(b, 1, sizeof b, f); fclose(f);
    if (n < 6 || !(f = fopen(to, "wb"))) return;
    b[2] = 1;
    fwrite(b, 1, n, f); fclose(f);
}

void host_init(void)
{
    InitializeCriticalSection(&lock);
    keys_parse();
    /* In a window the joystick is always there, in the middle while no pad is
     * connected (the game then takes the arrow keys): it looks once, at start-up. */
    g_joy.on = !g_opt.headless || (g_opt.keys && (strstr(g_opt.keys, "STICK@") || strstr(g_opt.keys, "RUDDER@") || strstr(g_opt.keys, "JOY")))
        || getenv("RB_PILOT");
    if (g_joy.on) joystick_pref();
    if (g_opt.wav && (wav_out = fopen(g_opt.wav, "wb")) != NULL) wav_header(wav_out, 0);
    if (!g_opt.headless) { g_opt.mute |= g_present.muted; wave_open(); }
}

/* the window's thread, before it opens */
void host_pad(void) { present_pad_joystick = rb_pad; present_pad_keys(pad_defaults); }

void host_frame(void)
{
    static uint64_t last;
    keys_due();
    pilot_idle();
    uint64_t now = pit_now();
    shots_due(now);
    static uint64_t closing;
    if (g_quit == 2 && !closing) closing = now;
    if ((g_quit && !(g_quit == 2 && g_unsaved && !strcmp(g_prog->id, "ps") && now - closing < 60 * PIT_HZ)) || (g_opt.seconds > 0 && now >= (uint64_t)(g_opt.seconds * PIT_HZ))) host_quit();
    if (g_opt.headless || (now - last < (uint64_t)(PIT_HZ / 70) && !hd_new)) return;
    hd_new = 0;
    last = now;
    vga_compose(frame, &fw, &fh);
    EnterCriticalSection(&lock);
    memcpy(ready, frame, (size_t)fw * fh * 4);
    rw = fw; rh = fh;
    rgraph = (g_hd || g_smooth) && vga_mode() == 0x13;
    if (rgraph) hd_capture();
    LeaveCriticalSection(&lock);
}

void host_shutdown(void)
{
    if (wav_out) { wav_header(wav_out, (uint32_t)wav_samples); fclose(wav_out); wav_out = NULL; }
    if (wout) { waveOutReset(wout); waveOutClose(wout); }
}
