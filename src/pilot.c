/*
 * pilot.c - RB_PILOT=1: a test pilot. It flies at the nearest enemy plane with
 * the emulated joystick and fires when the nose is on it, so a scripted run
 * can win a fight. It reads the planes out of RB.EXE's data and touches
 * nothing but the stick and its trigger. RB_PILOT=2 also logs what it does.
 */
#include "machine.h"
#include <math.h>

#define DS 0x4399u                      /* RB.EXE's DGROUP at run time */
static uint16_t u(unsigned a) { return mem_read16(&g_cpu, DS, (uint16_t)a); }
static double d(unsigned a) { return (int32_t)(u(a) | (uint32_t)u(a + 2) << 16); }
static double wrap(double a) { return a - 65536 * floor(a / 65536 + 0.5); }
static int clip(double v) { return v < -1000 ? -1000 : v > 1000 ? 1000 : (int)v; }
#define ANG (65536 / 6.283185307)

static uint64_t last_us;
void pilot_idle(void)                   /* no flying frame lately: a dialog, a menu */
{
    if (last_us && emu_us() - last_us > 300000) { last_us = 0; memset(g_joy.axis, 0, sizeof g_joy.axis); g_joy.buttons = 0; }
}

/* once a flying frame */
void pilot_frame(void)
{
    static int on = -1, n;
    static double lead = 0.1, px, py, pz;
    if (on < 0) { const char *e = getenv("RB_PILOT"); on = e ? atoi(e) : 0; if (getenv("RB_LEAD")) lead = atof(getenv("RB_LEAD")); }
    if (!on) return;
    last_us = emu_us();
    g_joy.axis[3] = -1000;                                  /* full throttle */
    unsigned me = u(0x431E), best = 0;  /* the player's plane; DS:52C6 lists every object */
    double bd = 1e18, x = d(me + 8), y = d(me + 12), z = d(me + 16);
    static unsigned was;                /* stay with one until another is much nearer */
    for (int k = 0; k < 40; k++) {
        unsigned e = u(0x52C6 + 2 * k);
        if (!e || e == me || (u(e + 0x20) & 0x48) || u(e + 0x5C) == u(me + 0x5C) || d(e + 16) < 1000) continue;
        double dx = d(e + 8) - x, dy = d(e + 12) - y, dz = d(e + 16) - z, r = dx * dx + dy * dy + dz * dz;
        if (e == was) r /= 9;
        if (r < bd) { bd = r; best = e; }
    }
    if (!best) { g_joy.axis[0] = clip(-(int16_t)u(me + 0x16) / 8.0); g_joy.axis[1] = 0; g_joy.buttons = 0; px = 0; return; }
    if (best == was) bd *= 9; else px = 0;
    was = best;
    /* angles: pitch up, roll right, heading (0 is +y, growing to the left) */
    double pitch = (int16_t)u(me + 0x14), roll = (int16_t)u(me + 0x16), head = (int16_t)u(me + 0x18);
    double ex = d(best + 8), ey = d(best + 12), ez = d(best + 16), dist = sqrt(bd);
    double f = px ? lead * dist / 360 : 0;                      /* frames ahead */
    double dx = ex + (ex - px) * f - x, dy = ey + (ey - py) * f - y, dz = ez + (ez - pz) * f - z;
    px = ex; py = ey; pz = ez;
    double eh = wrap(atan2(-dx, dy) * ANG - head), ep = atan2(dz, hypot(dx, dy)) * ANG - pitch;
    /* circling with it, never catching up: fly straight for five seconds, then come round again */
    static int circling;
    if (fabs(eh) > 6000 && dist < 9000) { if (circling >= 0) circling++; } else if (circling > 0) circling--;
    if (circling > 200) circling = -100;
    if (circling < 0) { circling++; eh = 0; ep = 1500 - pitch; }
    double r = roll / ANG, up = ep * cos(r) - eh * sin(r), err = hypot(eh, ep);
    static double was_roll;
    static int side = 1;
    if (fabs(eh) < 20000) side = eh > 0 ? -1 : 1;           /* behind us: keep turning the way we were */
    double want = 0;                    /* level when near; else bank into the turn, more while the nose is high */
    if (fabs(eh) > 1500) { want = 11000 - 2 * ep; want = (want < 4000 ? 4000 : want > 16000 ? 16000 : want) * side; }
    else if (err > 1500 && ep < -3000) want = eh > 0 ? -6000 : 6000;
    g_joy.axis[0] = clip((wrap(want - roll) - 5 * wrap(roll - was_roll)) / 6 + (fabs(eh) <= 1500 ? -eh : 0));
    was_roll = roll;
    g_joy.axis[1] = clip(up);
    g_joy.buttons = circling >= 0 && err < 2000 && dist < 10000;
    if (on > 1 && n++ % 10 == 0)
        fprintf(stderr, "[pilot] %.1f me %.0f %.0f %.0f p %.0f r %.0f h %.0f | %04X d %.0f eh %.0f ep %.0f | stick %d %d %d | fl %04X\n",
                emu_us() / 1e6, x, y, z, pitch, roll, head, best, dist, eh, ep, g_joy.axis[0], g_joy.axis[1], g_joy.buttons, u(best + 0x20));
}
