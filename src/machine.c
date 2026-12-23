/*
 * machine.c - the PC around the CPU: PIC, PIT, keyboard controller, speaker
 * gate, and getting interrupts into lifted code.
 *
 * Lifted code runs to completion inside C calls, so nothing can interrupt it
 * the way an IRQ interrupts a real CPU. Instead every loop back-edge counts
 * down a budget (RECOMP_TICK in cpu.h) and recomp_tick() runs here: it works
 * out how much emulated time has passed, delivers the timer interrupts that
 * fell due in order -- rendering audio up to each one, so the music the
 * engine's 700 Hz timer plays lands where it was written -- then keyboard and
 * Sound Blaster IRQs, and gives the host a frame. Delivering at back-edges is
 * also where a real 386 would most likely have taken them: the JAM engine
 * spins on TimeCount, which its own timer ISR advances.
 *
 * See docs/architecture.md, "Time".
 */
#include "machine.h"
#include "hd3d.h"
#ifdef RECOMP_TRACE
void recomp_trace_dump(const char *why);
#endif
#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#define _mkdir(d) mkdir(d, 0777)
#endif
#ifdef _WIN32
#include <windows.h>
#ifdef RB_DEBUG
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#endif
#else
#include <time.h>
#endif

CPU g_cpu;
Joystick g_joy;
int g_recomp_tick_budget = 1;

/* ---- host clock ------------------------------------------------------------ */

uint64_t host_us(void)
{
#ifdef _WIN32
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (uint64_t)(c.QuadPart / f.QuadPart * 1000000 + (c.QuadPart % f.QuadPart) * 1000000 / f.QuadPart);
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000;
#endif
}

static uint64_t t_start;
static uint64_t emu_now;              /* PIT ticks, what the guest has been shown */

uint64_t pit_now(void) { return emu_now; }

/* ---- PIC ----------------------------------------------------------------- */

static uint8_t pic_mask[2] = { 0xB8, 0xFF };   /* timer, keyboard, cascade, IRQ 5/7? set by the game */
static int in_irq;                     /* one interrupt at a time; no nesting */

/* ---- PIT ----------------------------------------------------------------- */

static uint32_t pit_div[3] = { 65536, 65536, 65536 };
static uint8_t  pit_mode_access[3] = { 3, 3, 3 };
static int      pit_flip[3];
static uint16_t pit_latch[3];
static int      pit_latched[3];
static uint64_t next_t0;
static int      t0_pending;

/* An ISA port read takes about a microsecond, a little over one PIT tick, on
 * any CPU, and between two interrupt polls nothing else moves the clock. RB.EXE
 * divides by how far the counter got over 1000 reads of the joystick port. */
static uint32_t io_ticks;

static uint16_t pit_count(int ch)
{
    uint64_t period = pit_div[ch];
    return (uint16_t)(period - ((emu_now + io_ticks) % period));
}

/* ---- keyboard controller ---------------------------------------------------- */

static uint8_t kq[64];
static int kq_head, kq_tail;
static uint8_t port60, port61 = 0x00;

void kbd_scancode(uint8_t sc)
{
    int n = (kq_tail + 1) & 63;
    if (n != kq_head) { kq[kq_tail] = sc; kq_tail = n; }
}

/* ---- game port ---------------------------------------------------------- */

/* The programs time each axis by counting reads of 201h until its bit falls,
 * and scale by the count they found at start-up, a byte: so an axis is a
 * number of reads, 110 in the middle and 1..219 end to end. */
static int joy_count[4], joy_reads = 400;

static void joy_strobe(void)
{
    for (int i = 0; i < 4; i++) joy_count[i] = 110 + g_joy.axis[i] * 109 / 1000;
    joy_reads = 0;
}

static uint8_t joy_read(void)
{
    if (!g_joy.on) return 0xFF;                /* no joystick: the axis bits never fall */
    uint8_t v = (uint8_t)(~g_joy.buttons << 4);
    for (int i = 0; i < 4; i++) v |= (joy_reads < joy_count[i]) << i;
    if (joy_reads < 400) joy_reads++;
    return v;
}

/* ---- ports ------------------------------------------------------------- */

int machine_port_in(uint16_t port, uint8_t *v)
{
    switch (port) {
    case 0x20: case 0xA0: *v = 0; return 1;
    case 0x21: *v = pic_mask[0]; return 1;
    case 0xA1: *v = pic_mask[1]; return 1;
    case 0x40: case 0x41: case 0x42: {
        int ch = port - 0x40;
        uint16_t c = pit_latched[ch] ? pit_latch[ch] : pit_count(ch);
        int acc = pit_mode_access[ch];
        if (acc == 1) *v = (uint8_t)c;
        else if (acc == 2) *v = (uint8_t)(c >> 8);
        else { *v = pit_flip[ch] ? (uint8_t)(c >> 8) : (uint8_t)c; pit_flip[ch] ^= 1;
               if (!pit_flip[ch]) pit_latched[ch] = 0; }
        return 1;
    }
    case 0x60: *v = port60; return 1;
    case 0x61: {
        static uint8_t refresh;
        refresh ^= 0x10;
        *v = (uint8_t)((port61 & 0x0F) | refresh);
        return 1;
    }
    case 0x64: *v = (uint8_t)(0x14 | (kq_head != kq_tail ? 1 : 0)); return 1;
    case 0x201: *v = joy_read(); return 1;
    }
    return 0;
}

int machine_port_out(uint16_t port, uint8_t v)
{
    switch (port) {
    case 0x20: case 0xA0: return 1;            /* EOI: nothing is held in service */
    case 0x21: pic_mask[0] = v; return 1;
    case 0xA1: pic_mask[1] = v; return 1;
    case 0x43: {
        int ch = v >> 6;
        if (ch == 3) return 1;                 /* read-back: not used */
        if (((v >> 4) & 3) == 0) { pit_latch[ch] = pit_count(ch); pit_latched[ch] = 1; pit_flip[ch] = 0; return 1; }
        pit_mode_access[ch] = (v >> 4) & 3;
        pit_flip[ch] = 0;
        return 1;
    }
    case 0x40: case 0x41: case 0x42: {
        int ch = port - 0x40;
        static uint16_t acc[3];
        int a = pit_mode_access[ch];
        if (a == 1) acc[ch] = (acc[ch] & 0xFF00) | v;
        else if (a == 2) acc[ch] = (uint16_t)((acc[ch] & 0xFF) | v << 8);
        else if (!pit_flip[ch]) { acc[ch] = (acc[ch] & 0xFF00) | v; pit_flip[ch] = 1; return 1; }
        else { acc[ch] = (uint16_t)((acc[ch] & 0xFF) | v << 8); pit_flip[ch] = 0; }
        pit_div[ch] = acc[ch] ? acc[ch] : 65536;
        if (ch == 0) { next_t0 = emu_now + pit_div[0]; trace("[pit] timer 0 at %.1f Hz\n", PIT_HZ / pit_div[0]); }
        if (ch == 2) audio_speaker((port61 & 3) == 3, (uint16_t)pit_div[2]);
        return 1;
    }
    case 0x60: case 0x64: return 1;            /* LEDs, controller commands */
    case 0x61:
        port61 = v;
        audio_speaker((v & 3) == 3, (uint16_t)pit_div[2]);
        return 1;
    case 0x201: joy_strobe(); return 1;
    }
    return 0;
}

static int warned_ports[0x400];

uint8_t port_in8(CPU *cpu, uint16_t port)
{
    uint8_t v = 0xFF;
    (void)cpu;
    io_ticks++;
    if (vga_port_in(port, &v) || audio_port_in(port, &v) || machine_port_in(port, &v)) return v;
    if (port < 0x400 && !warned_ports[port]++) trace("[port] in %03X\n", port);
    return 0xFF;
}

static void rb_pace(CPU *cpu);
void port_out8(CPU *cpu, uint16_t port, uint8_t v)
{
    if (port == 0x3D5) { uint8_t i; vga_port_in(0x3D4, &i); if (i == 0x0C || i == 0x0D) rb_pace(cpu); }
    if (port == 0x3D5 && vga_port_out(port, v)) { hd_flip(); return; }
    if (vga_port_out(port, v) || audio_port_out(port, v) || machine_port_out(port, v)) return;
    if (port < 0x400 && !warned_ports[port]++) trace("[port] out %03X = %02X\n", port, v);
}

uint16_t port_in16(CPU *cpu, uint16_t port)
{
    return (uint16_t)(port_in8(cpu, port) | port_in8(cpu, (uint16_t)(port + 1)) << 8);
}

void port_out16(CPU *cpu, uint16_t port, uint16_t v)
{
    port_out8(cpu, port, (uint8_t)v);
    port_out8(cpu, (uint16_t)(port + 1), (uint8_t)(v >> 8));
}

/* ---- dispatch ----------------------------------------------------------- */

/* codeblob_lookup (recomp16/codeblob.h), over the running program's tables. */
static int64_t blob_lookup(uint16_t seg, uint16_t off)
{
    const Program *g = g_prog;
    for (unsigned s = 0; s < g->blob_slots; s++)
        if (g->blob_seg[s] == seg) return (int64_t)g->blob_virt[s] + off;
    const uint8_t *p = &g_cpu.mem[(((uint32_t)seg << 4) + off) & 0xFFFFF];
    for (unsigned i = 0; i < g->nblobs; i++)
        if (g->blobs[i].off == off && !memcmp(p, g->blobs[i].sig, CODEBLOB_SIG)) {
            g->blob_seg[g->blobs[i].slot] = seg;
            trace("[blob] driver %u at %04X\n", g->blobs[i].slot, seg);
            return (int64_t)g->blobs[i].virt + off;
        }
    return -1;
}

static void (*lookup(uint16_t seg, uint16_t off))(CPU *)
{
    int32_t lin = ((int32_t)seg - LOAD_SEG) * 16 + off;
    unsigned lo = 0, hi = g_prog->nfuncs;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if ((int32_t)g_prog->funcs[mid].addr < lin) lo = mid + 1; else hi = mid;
    }
    if (lo < g_prog->nfuncs && (int32_t)g_prog->funcs[lo].addr == lin) return g_prog->funcs[lo].fn;
    /* a driver the program loaded from its archive */
    int64_t key = blob_lookup(seg, off);
    if (key < 0) return NULL;
    lo = 0, hi = g_prog->nfuncs;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if ((int64_t)g_prog->funcs[mid].addr < key) lo = mid + 1; else hi = mid;
    }
    return (lo < g_prog->nfuncs && (int64_t)g_prog->funcs[lo].addr == key) ? g_prog->funcs[lo].fn : NULL;
}

/* Code at seg:off the executable does not have: outside the load image, or
 * bytes there that differ from it (unpacked over the heap). */
static int runtime_code(uint16_t seg, uint16_t off)
{
    uint32_t phys = ((uint32_t)seg << 4) + off;
    if (phys >= 0xA0000 || seg < PSP_SEG) return 0;   /* not RAM, or a null far pointer */
    int32_t lin = ((int32_t)seg - LOAD_SEG) * 16 + off;
    if (lin < 0 || lin + 8 > (int32_t)g_prog->image_len) return 1;
    return memcmp(&g_cpu.mem[phys], &g_prog->image[lin], 8) != 0;
}

/* An address the guest jumped to that has no lifted function. Recorded so the
 * next `tools/lift.py` run makes it an entry point (load segment form; the
 * lifter converts it back). */
static void miss(const char *how, uint16_t seg, uint16_t off)
{
    static uint32_t seen[512]; static int nseen;
    uint32_t key = (uint32_t)seg << 16 | off;
    for (int i = 0; i < nseen; i++) if (seen[i] == key) return;
    if (nseen < 512) seen[nseen++] = key;
    int64_t virt = blob_lookup(seg, off);
    if (virt < 0 && runtime_code(seg, off)) {
        char d[256]; snprintf(d, sizeof d, "work/%s/blobs", g_prog->id);
        _mkdir(d);
        codeblob_capture(g_cpu.mem, seg, d);
    }
    fprintf(stderr, "[miss] %s %04X:%04X (image %05X)\n", how, seg, off,
            (unsigned)(((int32_t)seg - LOAD_SEG) * 16 + off));
#ifdef RECOMP_TRACE
    recomp_trace_dump("miss");
#endif
    { void host_backtrace(void); host_backtrace(); }
    char p[256]; snprintf(p, sizeof p, "work/%s/misses.txt", g_prog->id);
    FILE *f = fopen(p, "a");
    /* inside a driver: its virtual paragraph, which the lifter knows it by */
    if (f) { fprintf(f, "%04X:%04X\n", virt < 0 ? seg : (unsigned)((virt - off) >> 4), off); fclose(f); }
}

/* `jmp far [old]` / `pushf; call far [old]` into the BIOS: chain to the
 * built-in handler and return through its IRET. */
static void stub_iret(CPU *cpu, uint16_t off)
{
    bios_builtin(cpu, off);
    cpu->sp += 4;
    cpu->flags = pop16(cpu);
}

void recomp_dispatch(CPU *cpu, uint16_t seg, uint16_t off)
{
    if (seg == bios_stub_seg()) { stub_iret(cpu, off); return; }
    /* A routine that pops its own return address and jumps to it (Borland's
     * _setargv, which builds argv on the stack under itself) jumps to the
     * lifter's 0xFFFF sentinel: that is a return to the C caller, and the
     * guest has already taken the address off the stack. */
    if (off == 0xFFFF) return;
    void (*fn)(CPU *) = lookup(seg, off);
    if (fn) fn(cpu); else miss("jmp", seg, off);
}

void dispatch_near(CPU *cpu, uint16_t cs, uint16_t off)
{
    void (*fn)(CPU *) = lookup(cs, off);
    if (fn) fn(cpu); else { miss("call near", cs, off); cpu->sp += 2; }
}

void dispatch_far(CPU *cpu, uint16_t seg, uint16_t off)
{
    if (seg == bios_stub_seg()) { stub_iret(cpu, off); return; }
    void (*fn)(CPU *) = lookup(seg, off);
    if (fn) { fn(cpu); return; }
    /* Borland's int86() with a variable vector writes `int nn / retf` into
     * data and far-calls it. Run that stub here instead of lifting it. */
    const uint8_t *p = &cpu->mem[((uint32_t)seg * 16 + off) & 0xFFFFF];
    if (p[0] == 0x55) p++;                      /* push bp / int nn / pop bp / retf */
    if (p[0] == 0xCD && (p[2] == 0xCB || (p[2] == 0x5D && p[3] == 0xCB))) {
        call_vector(cpu, p[1]); cpu->sp += 4; return;
    }
    /* Borland's intr() (REGPACK): mov bp,[bp+d8] / int nn / retf n */
    if (p[0] == 0x8B && p[1] == 0x6E && p[3] == 0xCD && p[5] == 0xCA) {
        cpu->bp = mem_read16(cpu, cpu->ss, (uint16_t)(cpu->bp + (int8_t)p[2]));
        call_vector(cpu, p[4]);
        cpu->sp = (uint16_t)(cpu->sp + 4 + (p[6] | p[7] << 8));
        return;
    }
    fprintf(stderr, "[miss] bytes");
    for (int i = 0; i < 16; i++) fprintf(stderr, " %02X", p[i]);
    fprintf(stderr, "\n");
    miss("call far", seg, off); cpu->sp += 4;
}

/* INT n: whatever the IVT holds, with the frame a real INT pushes. */
void call_vector(CPU *cpu, unsigned vec)
{
    uint8_t *v = &cpu->mem[vec * 4];
    uint16_t off = (uint16_t)(v[0] | v[1] << 8), seg = (uint16_t)(v[2] | v[3] << 8);
    if (seg == bios_stub_seg()) {
        if (!bios_builtin(cpu, off)) trace("[int] no handler for INT %02X\n", vec);
        return;
    }
    void (*fn)(CPU *) = lookup(seg, off);
    if (!fn) { fprintf(stderr, "[int] vector %02X unhooked\n", vec); miss("int", seg, off); return; }
    push16(cpu, cpu->flags);
    push16(cpu, seg);
    push16(cpu, 0xFFFF);
    cpu->flags &= ~(FLAG_IF | FLAG_TF);
    fn(cpu);                                   /* its IRET pops the frame */
}

void int_handler(CPU *cpu, unsigned num) { call_vector(cpu, num); }

static void irq(CPU *cpu, int line)
{
    in_irq = 1;
    call_vector(cpu, line < 8 ? 8 + line : 0x70 + line - 8);
    in_irq = 0;
}

static int irq_ok(CPU *cpu, int line)
{
    return !in_irq && (cpu->flags & FLAG_IF) && !(pic_mask[line >> 3] & (1 << (line & 7)));
}

int  sb_irq_pending(void);
int  sb_irq_line(void);
void sb_irq_ack(void);

/* Emulated time. Windowed it is the wall clock -- the game should feel like
 * a game. Headless it is deterministic: every interrupt poll (one per 2000
 * loop back-edges, or a DOS/BIOS call that waits) moves time on by POLL_US,
 * so a run depends on the guest's own progress and never on how busy the
 * host is. Scripted keys, frame grabs and recordings then land on the same
 * screens every time; with wall-clock time the conformance scripts raced
 * Planet Strike's title fade and lost. POLL_US is sized so the guest runs
 * at roughly the speed of a fast 386 (docs/architecture.md, "Time"). */
#define POLL_US 300
static uint64_t virt_us, polls;
static int busy;

uint64_t emu_us(void)
{
    if (g_opt.headless && !g_opt.realtime) return virt_us;
    static uint64_t closed, ahead;             /* the window is closed: see ps_idle */
    uint64_t t = host_us() - t_start;
    if (g_quit == 2) { if (!closed) closed = t; ahead = 7 * (t - closed); }
    return t + ahead;
}

static uint64_t pace_frames, pace_us, pace_ticks;

void machine_report(void)
{
    hd_report();
    if (pace_us) fprintf(stderr, "[pace] %llu frames flown, %.1f a second; the war ran at %.2f of the Time Scale slider's rate\n",
                         (unsigned long long)pace_frames, pace_frames * 1e6 / pace_us, pace_ticks / 236.7 * 1e6 / pace_us);
    trace("[time] %llu polls, %.1f s emulated\n", (unsigned long long)polls, emu_us() / 1e6);
}

void recomp_tick(CPU *cpu)
{
    g_recomp_tick_budget = 2000;
    if (busy) return;
    busy = 1;
    polls++;
    virt_us += POLL_US;

    uint64_t target = (uint64_t)((double)emu_us() * (PIT_HZ / 1e6));
    if (target > next_t0 + (uint64_t)(PIT_HZ / 10)) {
        /* far behind (a long load, a debugger): drop the backlog rather than
         * replay a storm of ticks the game would see as a time warp anyway */
        next_t0 = target - pit_div[0];
    }
    while (next_t0 <= target) {
        audio_advance(next_t0);
        emu_now = next_t0;
        next_t0 += pit_div[0];
        t0_pending = 1;
        if (irq_ok(cpu, 0)) { t0_pending = 0; irq(cpu, 0); }
        else break;                            /* masked or cli: wait, one pending at most */
    }
    if (t0_pending && irq_ok(cpu, 0)) { t0_pending = 0; irq(cpu, 0); }
    if (target > emu_now) {
        audio_advance(target);
        io_ticks -= io_ticks < target - emu_now ? io_ticks : (uint32_t)(target - emu_now);
        emu_now = target;
    }

    while (kq_head != kq_tail && irq_ok(cpu, 1)) {
        port60 = kq[kq_head];
        kq_head = (kq_head + 1) & 63;
        irq(cpu, 1);
    }
    if (sb_irq_pending() && irq_ok(cpu, sb_irq_line())) { sb_irq_ack(); irq(cpu, sb_irq_line()); }
    if (cpu->flags & FLAG_IF) { void mouse_deliver(CPU *); mouse_deliver(cpu); }

    host_frame();
    busy = 0;
}

/* RB.EXE's frame pace. The flying loop (rb_26CA5) times each frame with the
 * 236.7 Hz tick it counts down from 1FFh at DS:3CC3, rounds that down to a
 * multiple of 4 and steps the world by ticks / rate, but never by less than a
 * quarter: DS:4506 is the rate, from the Time Scale slider (80..10, 33 as
 * shipped), and 20 the fixed one. A frame drawn faster than that therefore
 * runs the war too fast. The 1994 build only holds it down with a wait on the
 * DOS clock (18.2 a second), outside the measured part of the frame, so its
 * tempo still followed the CPU. So hold each page flip until the frame has
 * lasted the smallest step the game can take: the tempo is then what the
 * slider says on any machine (12 ticks, 19.7 frames a second, as shipped). */
#define RB_DS 0x4399u
int g_rb_paced;
static void rb_pace(CPU *cpu)
{
    g_rb_paced = 0;
    if (!g_prog || strcmp(g_prog->id, "rb") || in_irq || busy) return;
    unsigned rate = mem_read16(cpu, RB_DS, 0x4506);
    unsigned ticks = rate > 20 && rate <= 80 ? (rate + 3) / 4 : 5;
    ticks = (ticks + 3) & ~3u;
    uint64_t give_up = emu_us() + 200000;
    while ((cpu->flags & FLAG_IF) && emu_us() < give_up) {
        unsigned left = mem_read16(cpu, RB_DS, 0x3CC3);
        if (left > 0x1FF || 0x1FF - left >= ticks) break;
        guest_wait(cpu);
    }
    static uint64_t last;
    static unsigned last_frame;
    unsigned left = mem_read16(cpu, RB_DS, 0x3CC3), frame = mem_read16(cpu, RB_DS, 0x6D51);
    g_rb_paced = left <= 0x1FF && left > 0x1FF - 118;      /* the counter runs out in the tape player */
    if (g_rb_paced) {
        /* what came of it, for machine_report: flying time stepped against time passed */
        uint64_t now = emu_us();
        pilot_frame();
        if (last && now - last < 250000) { pace_frames++; pace_us += now - last; pace_ticks += (0x1FF - left) & ~3u; }
    } else if (frame != last_frame) {
        /* The tape player steps each frame by the ticks it was recorded with
         * (DS:4504) and shows it as soon as the DOS clock has moved, which
         * plays a tape made on a slow PC four times too fast. Show it as long
         * as it lasted; fast forward still skips frames. */
        unsigned was = mem_read16(cpu, RB_DS, 0x4504);
        uint64_t until = last + (was <= 118 ? was * 4225ull : 0);
        while ((cpu->flags & FLAG_IF) && emu_us() < until) guest_wait(cpu);
    }
    last_frame = frame;
    last = emu_us();
}

void machine_init(void)
{
    t_start = host_us();
    next_t0 = pit_div[0];
}

/* GCD.COM starts the next program: nothing of the last one is left running,
 * and its drivers' segments are free memory. */
void machine_new_program(void)
{
    in_irq = busy = 0;
    if (g_prog) memset(g_prog->blob_seg, 0, g_prog->blob_slots * sizeof g_prog->blob_seg[0]);
}

/* A divide that faulted at cs:ip. RB.EXE hooks INT 0: its handler halves the
 * dividend and returns to the divide, over and over until the quotient fits, so
 * the lifted divide runs again for as long as this says so. */
int div_fault(CPU *cpu)
{
    const uint8_t *v = cpu->mem;
    uint16_t seg = (uint16_t)(v[2] | v[3] << 8), ip = cpu->ip, ax = cpu->ax, dx = cpu->dx;
    void (*fn)(CPU *) = seg == bios_stub_seg() ? NULL : lookup(seg, (uint16_t)(v[0] | v[1] << 8));
    if (fn) {
        push16(cpu, cpu->flags); push16(cpu, cpu->cs); push16(cpu, ip);
        cpu->flags &= ~(FLAG_IF | FLAG_TF);
        fn(cpu);
        if (cpu->ret_ip != ip) return 0;                    /* it stepped over the divide */
        if (cpu->ax != ax || cpu->dx != dx) return 1;
    }
    fprintf(stderr, "[cpu] divide by zero at %04X:%04X\n", cpu->cs, ip);   /* the real thing would hang here, or stop */
    return 0;
}

int cpu_lar(CPU *cpu, uint16_t sel, uint16_t *out) { (void)cpu; (void)sel; (void)out; return 0; }
int cpu_lsl(CPU *cpu, uint16_t sel, uint16_t *out) { (void)cpu; (void)sel; (void)out; return 0; }

int cpu_alloc_mem(CPU *cpu)
{
    cpu->mem = (uint8_t *)calloc(1, MEM_SIZE);
    return cpu->mem ? 0 : -1;
}

/* ---- debugging: RB_WATCH=<linear hex> reports every write to that byte
 * with the lifted functions most recently entered (build with
 * -DRB_TRACE=ON so the lifted code records them). */
#ifdef RECOMP_TRACE
static const char *ring[64];
static unsigned ring_n;
/* RB_CALLS=from-to (ms of game time): each lifted function entered in
 * that window, once, in order of first entry -- diff two runs to find the
 * code a key press reaches */
void host_backtrace(void);
void recomp_enter(const char *fn)
{
    ring[ring_n++ & 63] = fn;
    static int init;
    static unsigned from, to;
    static const char *seen[8192];
    static int nseen;
    static int count;                /* RB_COUNT=1: count entries instead, printed at exit */
    if (!init) { init = 1; const char *e = getenv("RB_CALLS"); if (!e || sscanf(e, "%u-%u", &from, &to) != 2) to = 0;
                 count = getenv("RB_COUNT") != NULL; }
    static const char *trap; static int trap_n;         /* RB_TRAP=<fn>: who called it */
    if (!trap) trap = getenv("RB_TRAP") ? getenv("RB_TRAP") : "";
    if (*trap && trap_n < 40 && !strcmp(trap, fn)) { trap_n++; host_backtrace(); }
    if (!to) return;
    uint64_t ms = emu_us() / 1000;
    if (ms < from || ms >= to) return;
    if (count) { void count_call(const char *); count_call(fn); return; }
    for (int i = 0; i < nseen; i++) if (seen[i] == fn) return;
    if (nseen < 8192) seen[nseen++] = fn;
    fprintf(stderr, "[call] %s\n", fn);
}
static const char *cnt_fn[4096];
static unsigned cnt_n[4096];
static void count_report(void)
{
    for (int i = 0; i < 4096; i++) if (cnt_fn[i]) fprintf(stderr, "[count] %u %s\n", cnt_n[i], cnt_fn[i]);
}
void count_call(const char *fn)
{
    static int reg;
    if (!reg) { reg = 1; atexit(count_report); }
    unsigned h = (unsigned)(((uintptr_t)fn >> 3) * 2654435761u) & 4095;
    while (cnt_fn[h] && cnt_fn[h] != fn) h = (h + 1) & 4095;
    cnt_fn[h] = fn; cnt_n[h]++;
}
void recomp_trace_dump(const char *why)
{
    fprintf(stderr, "  [%s] last functions:", why);
    for (unsigned i = ring_n > 40 ? ring_n - 40 : 0; i < ring_n; i++) fprintf(stderr, " %s", ring[i & 63]);
    fprintf(stderr, "\n");
}
#endif

/* The host stack, symbolised (debug builds carry a PDB): lifted functions
 * keep their fn_ names, so this is the guest call chain. */
void host_backtrace(void)
{
#if defined(RB_DEBUG) && defined(_WIN32)
    static int init;
    HANDLE p = GetCurrentProcess();
    if (!init) {
        static char dir[MAX_PATH]; init = 1;
        GetModuleFileNameA(NULL, dir, sizeof dir); *strrchr(dir, '\\') = 0;     /* the PDB sits by the exe */
        SymInitialize(p, dir, TRUE);
    }
    void *fr[40]; USHORT n = CaptureStackBackTrace(1, 40, fr, NULL);
    char buf[sizeof(SYMBOL_INFO) + 128]; SYMBOL_INFO *si = (SYMBOL_INFO *)buf;
    si->SizeOfStruct = sizeof(SYMBOL_INFO); si->MaxNameLen = 127;
    fprintf(stderr, "   ");
    for (USHORT i = 0; i < n; i++)
        if (SymFromAddr(p, (DWORD64)(size_t)fr[i], NULL, si)) fprintf(stderr, " %s", si->Name);
    fprintf(stderr, "\n");
#endif
}

void watch_write(uint32_t a, uint8_t v)
{
    static uint32_t w = 1;
    if (w == 1) { const char *e = getenv("RB_WATCH"); w = e ? (uint32_t)strtoul(e, NULL, 16) : 0; }
    if (!w || (a != w && a != w + 1)) return;
    fprintf(stderr, "[watch] %05X = %02X\n", a, v);
    host_backtrace();
}

/* RB_VGAPROF=1 (debug builds): which lifted functions write video memory,
 * by return address, symbolised at exit. Finds the wall scalers, the plane
 * drawer and the sprite scalers without reading every routine. */
#if defined(RB_DEBUG) && defined(_WIN32)
#include <intrin.h>
static struct { void *ra; unsigned long n; } vp[256];
static int vp_on = -1;
void vgaprof_note(void *ra)
{
    if (vp_on < 0) vp_on = getenv("RB_VGAPROF") != NULL;
    if (!vp_on) return;
    for (int i = 0; i < 256; i++) {
        if (vp[i].ra == ra) { vp[i].n++; return; }
        if (!vp[i].ra) { vp[i].ra = ra; vp[i].n = 1; return; }
    }
}
void vgaprof_report(void)
{
    if (vp_on <= 0) return;
    HANDLE p = GetCurrentProcess();
    SymInitialize(p, NULL, TRUE);
    char buf[sizeof(SYMBOL_INFO) + 128]; SYMBOL_INFO *si = (SYMBOL_INFO *)buf;
    unsigned long tot[256] = {0}; char names[256][64]; int nn = 0;
    for (int i = 0; i < 256 && vp[i].ra; i++) {
        si->SizeOfStruct = sizeof(SYMBOL_INFO); si->MaxNameLen = 127;
        const char *nm = SymFromAddr(p, (DWORD64)(size_t)vp[i].ra, NULL, si) ? si->Name : "?";
        int k = 0;
        for (; k < nn; k++) if (!strcmp(names[k], nm)) break;
        if (k == nn) { strncpy(names[nn], nm, 63); names[nn][63] = 0; nn++; }
        tot[k] += vp[i].n;
    }
    for (int k = 0; k < nn; k++) fprintf(stderr, "[vgaprof] %10lu %s\n", tot[k], names[k]);
}
#else
void vgaprof_report(void) {}
#endif
