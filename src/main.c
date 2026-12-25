/*
 * main.c - what GCD.COM does, over the lifted programs.
 *
 *   redbaron [options] [-- game arguments]
 *
 * GCD.COM (742 bytes, the CD's launcher; BARONCD.BAT runs it) starts PS.EXE,
 * the title and the menus, and then whatever the exit code of the last program
 * names: 1 PS.EXE, 2 RB.EXE (the flying), 3 RBMB.EXE (the mission builder),
 * 0 back to DOS. They pass each other SIM.IN, SIM.OUT and SCRIPT.DAT.
 *
 *   --data DIR        the game's files (default: game)
 *   --save DIR        what the game writes (default: saves)
 *   --headless        no window, no audio device; time is deterministic
 *   --realtime        headless, but run on the wall clock
 *   --seconds N       quit after N seconds of emulated time
 *   --watchdog N      end the process after N seconds of real time, whatever it does
 *   --keys LIST       scripted input: "ms:KEY[+holdms],..." e.g. "4000:ENTER,6000:ESC"
 *   --start ID        the first program: ps (default), rb or mb
 *   --hd              the 3D world at the window's resolution (the menu's setting, for this run)
 *   --smooth          and drawn between the game's frames (likewise)
 *   --classic         neither, and the plain picture: whatever the settings say
 *   --size WxH        with --headless --hd: the size of the pictures written
 *   --mute            silence (so does PCRECOMP_MUTE=1)
 *   --trace           log DOS calls to stderr
 *   --shot FILE.bmp   write the last frame at exit
 *   --shot-at LIST    frames at emulated times: "ms:file.bmp,..."
 *   --wav OUT.wav     write the audio
 * and the window's own (pcrecomp docs/PRESENT.md): --scale, --look,
 * --fullscreen, --windowed, --vsync, --gdi, --no-pad.
 */
#include "machine.h"
#include "present/present.h"
#include "hd3d.h"
#include <setjmp.h>
#include <stdarg.h>
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#include <process.h>
#endif

Options g_opt;
extern jmp_buf g_exit_jmp;
extern int g_exit_code;
void host_snapshot(const char *path);
extern int g_size_w, g_size_h;

#define P(id) extern const Program id##_program;
P(ps) P(rb) P(mb)
static const Program *const programs[] = { &ps_program, &rb_program, &mb_program };
static const Program *first = &ps_program;
static const char *shot;

void trace(const char *fmt, ...)
{
    if (!g_opt.trace) return;
    va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
}

void fatal(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    fprintf(stderr, "error: "); vfprintf(stderr, fmt, ap); fprintf(stderr, "\n");
    va_end(ap);
    exit(1);
}

static void mkdirs(const char *p, const char *sub)
{
    char b[512]; snprintf(b, sizeof b, "%s/%s", p, sub);
    for (char *s = b + 1; *s; s++)
        if (*s == '/' || *s == '\\') { char c = *s; *s = 0; _mkdir(b); *s = c; }
    _mkdir(b);
}

/* The text screen when a program ends, where its last message is. */
static void text_screen(void)
{
    for (int r = 0; r < 25; r++) {
        char line[81]; int n = 0;
        for (int x = 0; x < 80; x++) { uint8_t ch = g_cpu.mem[0xB8000 + (r * 80 + x) * 2]; line[n++] = ch >= 32 && ch < 127 ? ch : ' '; }
        while (n && line[n - 1] == ' ') n--;
        line[n] = 0; if (n) fprintf(stderr, "[text] %s\n", line);
    }
}

static void run_programs(void)
{
    const Program *p = first;
    while (p) {
        fprintf(stderr, "[gcd] %s at %.1f s\n", p->exe, emu_us() / 1e6);
        dos_boot(&g_cpu, p);
        if (!setjmp(g_exit_jmp)) {
            uint32_t entry = (uint32_t)p->entry_cs * 16 + p->entry_ip;
            for (unsigned i = 0; i < p->nfuncs; i++)
                if (p->funcs[i].addr == entry) { p->funcs[i].fn(&g_cpu); break; }
            fprintf(stderr, "[dos] the program returned without exiting\n");
            g_exit_code = 0;
        }
        p = g_prog;
        if (!strcmp(p->id, "rb") && g_exit_code == 1) g_unsaved = 1;
        fprintf(stderr, "[gcd] %s %s %d at %.1f s\n", p->exe, g_quit ? "stopped, last exit" : "exit", g_exit_code, emu_us() / 1e6);
        if (vga_mode() == 3) text_screen();
        p = !g_quit && g_exit_code >= 1 && g_exit_code <= 3 ? programs[g_exit_code - 1] : NULL;
    }
    machine_report();
    if (shot) host_snapshot(shot);
    if (getenv("RB_MEMDUMP")) {         /* debugging: conventional memory at exit */
        FILE *f = fopen(getenv("RB_MEMDUMP"), "wb");
        if (f) { fwrite(g_cpu.mem, 1, 0x100000, f); fclose(f); }
    }
}

#ifdef _WIN32
static LONG CALLBACK crashed(EXCEPTION_POINTERS *e)
{
    DWORD c = e->ExceptionRecord->ExceptionCode;
    if ((c & 0xF0000000) != 0xC0000000) return EXCEPTION_CONTINUE_SEARCH;
    fprintf(stderr, "[crash] %08lX at %p (image +%lX), guest %s ss:sp %04X:%04X ds %04X es %04X\n", c,
            e->ExceptionRecord->ExceptionAddress,
            (unsigned long)((char *)e->ExceptionRecord->ExceptionAddress - (char *)GetModuleHandleA(NULL)),
            g_prog ? g_prog->id : "-", g_cpu.ss, g_cpu.sp, g_cpu.ds, g_cpu.es);
    fflush(NULL);
    TerminateProcess(GetCurrentProcess(), 4);
    return EXCEPTION_CONTINUE_SEARCH;
}

static unsigned __stdcall game_thread(void *unused)
{
    (void)unused;
    { ULONG keep = 65536; SetThreadStackGuarantee(&keep); }
    run_programs();
    present_close();
    return 0;
}

static unsigned __stdcall watchdog(void *ms)
{
    Sleep((DWORD)(uintptr_t)ms);
    fprintf(stderr, "[watchdog] time is up\n");
#ifdef RECOMP_TRACE
    { void recomp_trace_dump(const char *); recomp_trace_dump("watchdog"); }
#endif
    fflush(NULL);
    TerminateProcess(GetCurrentProcess(), 3);
    return 0;
}
#endif

int main(int argc, char **argv)
{
    static char tail[256] = "-nC:\\SIERRA\\REDBARON";      /* what BARONCD.BAT passes */
    const char *m = getenv("PCRECOMP_MUTE");
    int args = 0, classic = 0;
    g_opt.datadir = "game"; g_opt.savedir = "saves";
    if (m && *m && *m != '0') g_opt.mute = 1;
    present_load_settings();
    g_hd = present_ini_int("display", "hd", 0); g_smooth = present_ini_int("display", "smooth", 0);
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (!strcmp(a, "--data") && v) { g_opt.datadir = v; i++; }
        else if (!strcmp(a, "--save") && v) { g_opt.savedir = v; i++; }
        else if (!strcmp(a, "--headless")) g_opt.headless = 1;
        else if (!strcmp(a, "--hd")) g_hd = 1;
        else if (!strcmp(a, "--smooth")) g_smooth = 1;
        else if (!strcmp(a, "--classic")) classic = 1;
        else if (!strcmp(a, "--size") && v && sscanf(v, "%dx%d", &g_size_w, &g_size_h) == 2) i++;
        else if (!strcmp(a, "--seconds") && v) { g_opt.seconds = atof(v); i++; }
#ifdef _WIN32
        else if (!strcmp(a, "--watchdog") && v) {
            _beginthreadex(NULL, 0, watchdog, (void *)(uintptr_t)(atof(v) * 1000), 0, NULL); i++;
        }
#endif
        else if (!strcmp(a, "--keys") && v) { g_opt.keys = v; i++; }
        else if (!strcmp(a, "--shot-at") && v) { g_opt.shots = v; i++; }
        else if (!strcmp(a, "--wav") && v) { g_opt.wav = v; i++; }
        else if (!strcmp(a, "--mute")) g_opt.mute = 1;
        else if (!strcmp(a, "--trace")) g_opt.trace = 1;
        else if (!strcmp(a, "--realtime")) g_opt.realtime = 1;
        else if (!strcmp(a, "--shot") && v) { shot = v; i++; }
        else if (!strcmp(a, "--start") && v) {
            first = NULL;
            for (int k = 0; k < 3; k++) if (!strcmp(v, programs[k]->id)) first = programs[k];
            if (!first) { fprintf(stderr, "--start: ps, rb or mb\n"); return 2; }
            i++;
        }
        else if (!strcmp(a, "--")) {
            for (i++; i < argc; i++, args++)
                snprintf(args ? tail + strlen(tail) : tail, sizeof tail - (args ? strlen(tail) : 0), "%s%s", args ? " " : "", argv[i]);
        }
        else if (!present_arg(argc, argv, &i)) { fprintf(stderr, "unknown option %s (see the top of src/main.c)\n", a); return 2; }
    }
    if (classic) {
        g_hd = g_smooth = 0; g_present.scale = PRESENT_SHARP; g_present.look = 0;
        present_title.section = "classic";     /* what is changed here is saved there: the player's settings stay */
    }
    if (g_size_w < 320 || g_size_h < 200 || g_size_w > 3840 || g_size_h > 2880) { fprintf(stderr, "--size: 320x200 to 3840x2880\n"); return 2; }
    g_opt.args = tail;
    mkdirs(g_opt.savedir, "TAPES"); mkdirs(g_opt.savedir, "CUSTOM");
#ifdef _WIN32
    { ULONG keep = 65536; SetThreadStackGuarantee(&keep); }
    timeBeginPeriod(1);                  /* the frame pace waits in 1 ms steps */
    AddVectoredExceptionHandler(1, crashed);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
#endif

    if (cpu_alloc_mem(&g_cpu) != 0) return 1;
    vga_init();
    audio_init();
    machine_init();
    host_init();
    vga_start();
#ifdef _WIN32
    if (!g_opt.headless) {              /* the window on this thread, the game on its own */
        HANDLE t = (HANDLE)_beginthreadex(NULL, 64 << 20, game_thread, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
        host_pad();
        present_run();
        g_quit = 2;                     /* recomp_tick sees it */
        if (WaitForSingleObject(t, 8000) != WAIT_OBJECT_0) fprintf(stderr, "[host] the game did not stop\n");
    } else
#endif
        run_programs();
    host_shutdown();
    return 0;
}
