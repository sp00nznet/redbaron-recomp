/*
 * hd3d.c - the sky, the ground and the aircraft at the window's resolution,
 * and drawn between the game's steps. Both are settings; --classic is neither.
 *
 * RB.EXE turns every model in the integers of its own 3D pipeline and fills the
 * polygons into a 320x200 page. tools/lift.py (HOOKS) calls hd_* around that
 * pipeline, and here each frame is kept as the pipeline had it: every object's
 * matrix and place in front of the camera, its polygons as corners of the
 * model, the horizon as the camera's pitch and roll. Nothing is written to the
 * game's memory and nothing takes the game's time, so the flight is the same.
 *
 * The page also remembers which of its pixels those routines wrote last
 * (vga_tag). When a picture is shown, the scene is drawn again at the window's
 * size and goes only where such a pixel is: the cockpit, the gauges, the smoke
 * bitmaps and the messages are the game's own pixels, scaled over it.
 *
 * Between two steps (19.7 a second) an object is drawn at a place between its
 * last two, so the world is shown one step late. It never moves past what the
 * game computed.
 */
#include "machine.h"
#include "hd3d.h"
#include <math.h>
#include <stddef.h>

#define DS 0x4399u
#define SEG3D (0x3786u + LOAD_SEG)      /* the 3D code, which keeps its vertices in its own segment */
#define W(o) mem_read16(cpu, DS, (uint16_t)(o))
#define SW(o) ((int16_t)W(o))
#define D32(o) ((int32_t)(W(o) | (uint32_t)W((o) + 2) << 16))
#define ARG(i) mem_read16(cpu, cpu->ss, (uint16_t)(cpu->sp + 4 + 2 * (i)))   /* of a far call, on entry */

enum { MAXOBJ = 1024, MAXPRIM = 6000, MAXVERT = 30000, MAXPOLY = 64 };
enum { FILLED = 1, CIRCLE = 2 };
typedef struct { uint16_t ptr, model; int32_t pos[3]; float m[9], t[3], pm[9], pt[3], scale; } Obj;
typedef struct { uint8_t kind, fill, alt, edge; uint16_t obj, n; uint32_t v; float r; } Prim;
typedef struct {
    int nobj, nprim, nvert, sky;
    int x0, x1, y0, y1;                 /* the viewport, inclusive */
    float cx, cy, focal, znear;
    uint8_t csky, cground, nband;       /* a level camera's sky is bands, from the horizon up */
    uint8_t band[32]; float bandh[32];
    uint16_t pitch, roll, ppitch, proll;
    uint16_t view, mode, camera;
    uint64_t at, step;                  /* when it was shown, and how long after the last */
    Obj obj[MAXOBJ]; Prim prim[MAXPRIM]; int16_t vert[MAXVERT][3];
} Scene;

int g_hd, g_smooth, hd_new;
static Scene scenes[2], *build = &scenes[0], *shown = &scenes[1];
static int building, pending, horizon, tagging;
static struct { uint16_t ptr; uint16_t rec; } cur;
static uint64_t drawings, draw_us;
static uint64_t steps, matched, objects, dropped;

static uint64_t now_us(void) { return g_opt.headless ? emu_us() : host_us(); }

/* ---- what the game draws ---------------------------------------------------- */

void hd_scene(CPU *cpu)                 /* rb_3E1DF: the world, its objects sorted */
{
    if (!g_hd && !g_smooth) { building = 0; return; }
    build->nobj = build->nprim = build->nvert = build->sky = 0;
    build->view = W(0x63C4); build->mode = W(0x10C6);
    building = 1; pending = 0;
}

static void lens(CPU *cpu)
{
    build->x0 = SW(0x2E93); build->x1 = SW(0x2E95); build->y0 = SW(0x2E97); build->y1 = SW(0x2E99);
    build->cx = SW(0x87A8); build->cy = SW(0x87AA);
    build->focal = (float)(1 << (W(0x877C) & 15)); build->znear = SW(0x87B8);
    build->camera = W(W(0x87BA) + 2);
}

static uint8_t ink(CPU *cpu, uint8_t c, int alt) { return (uint8_t)W((alt ? 0x32CC : 0x304C) + 2 * c); }

static uint8_t matched_last(const Scene *a, const Scene *b)
{
    return a->nobj && a->view == b->view && a->mode == b->mode && a->camera == b->camera;
}

void hd_scene_end(CPU *cpu)
{
    (void)cpu;
    if (!building) return;
    building = 0; pending = 1;
    /* where each object was in the last picture */
    const Scene *was = shown;
    int same = matched_last(was, build);
    build->ppitch = same ? was->pitch : build->pitch; build->proll = same ? was->roll : build->roll;
    for (int i = 0; i < build->nobj; i++) {
        Obj *o = &build->obj[i]; const Obj *best = NULL; double bd = 0;
        for (int k = 0; same && k < was->nobj; k++) {
            const Obj *p = &was->obj[k];
            if (p->model != o->model || p->scale != o->scale) continue;
            double d = 0;
            for (int j = 0; j < 3; j++) d += fabs((double)p->pos[j] - o->pos[j]);
            if (p->ptr != o->ptr) d += 0.5;
            if (!best || d < bd) { best = p; bd = d; }
        }
        objects++;
        /* one step moves nothing further than this, unless it is another thing */
        if (best && bd < 4096) { memcpy(o->pm, best->m, sizeof o->pm); memcpy(o->pt, best->t, sizeof o->pt); matched++; }
        else { memcpy(o->pm, o->m, sizeof o->pm); memcpy(o->pt, o->t, sizeof o->pt); }
    }
}

/* the page flip that shows it (port_out8) */
void hd_flip(void)
{
    if (!pending) return;
    pending = 0;
    uint64_t t = now_us(), last = shown->at;
    Scene *s = shown; shown = build; build = s;
    shown->at = t; shown->step = t - last;
    steps++; hd_new = 1;
}

void hd_object(CPU *cpu) { cur.ptr = ARG(0); cur.rec = cur.ptr == 0x8684 ? cpu->di : cur.ptr; }   /* rb_3F9D0 */

static int object(CPU *cpu, float scale)
{
    float m[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 }, t[3];
    uint16_t p = W(0x8802);
    int kind = W(p + 0x12) & 255;       /* 0 none, 1 about the vertical, else all nine */
    if (kind) for (int i = 0; i < 9; i++) if (kind > 1 || i == 0 || i == 1 || i == 3 || i == 4) m[i] = SW(p + 2 * i) / 16384.0f;
    for (int i = 0; i < 3; i++) t[i] = (float)D32(0x8804 + 4 * i);
    Obj *o = build->nobj ? &build->obj[build->nobj - 1] : NULL;
    if (o && o->ptr == cur.rec && o->scale == scale && !memcmp(o->m, m, sizeof m) && !memcmp(o->t, t, sizeof t)) return build->nobj - 1;
    if (build->nobj == MAXOBJ) return -1;
    o = &build->obj[build->nobj++];
    o->ptr = cur.rec; o->model = W(cur.ptr + 2); o->scale = scale;
    for (int i = 0; i < 3; i++) o->pos[i] = D32(cur.ptr + 8 + 4 * i);
    memcpy(o->m, m, sizeof m); memcpy(o->t, t, sizeof t);
    return build->nobj - 1;
}

static void corner(CPU *cpu, unsigned index)
{
    uint16_t seg = W(0x88D2), off = (uint16_t)(W(0x88DA) + 6 * index);
    for (int i = 0; i < 3; i++) build->vert[build->nvert][i] = (int16_t)mem_read16(cpu, seg, (uint16_t)(off + 2 * i));
    build->nvert++;
}

static void tag(int on) { tagging = on; vga_tag = (uint8_t)on; }

void hd_poly(CPU *cpu)                  /* rb_2F34B: n corners, clipped, on the page */
{
    if (!building || horizon || ARG(-1) != SEG3D) return;      /* ARG(-1): the caller's segment */
    uint16_t seg = W(0x88D2), rec = ARG(3), list = mem_read16(cpu, seg, (uint16_t)(rec + 6));
    int wide = (W(0x88EA) & 255) != 0;                         /* 32-bit corners: scaled models */
    int ob = object(cpu, wide ? (float)(1 << (W(0x88E0) & 15)) : 1);
    if (ob < 0 || build->nprim == MAXPRIM || build->nvert + MAXPOLY > MAXVERT) { dropped++; return; }
    Prim *q = &build->prim[build->nprim];
    q->v = build->nvert; q->n = 0;
    for (uint8_t i; q->n < MAXPOLY && (i = mem_read8(cpu, seg, list++)) != 0xFF; q->n++) corner(cpu, i);
    uint8_t c = (uint8_t)W(0x2E9D), e = (uint8_t)(W(0x2E9D) >> 8);
    q->kind = (W(0x2E9C) & 255) ? FILLED : 0; q->obj = (uint16_t)ob;
    q->fill = ink(cpu, c, 0); q->alt = ink(cpu, c, 1); q->edge = ink(cpu, e, 0);
    lens(cpu);
    build->nprim++;
    tag(1);
}

void hd_circle(CPU *cpu)                /* rb_30DE5(r, x, y), from rb_3EF06(far record) */
{
    if (!building || horizon || ARG(-1) != 0x3EF0 + LOAD_SEG) return;
    uint16_t off = mem_read16(cpu, cpu->ss, (uint16_t)(cpu->bp + 6)), seg = mem_read16(cpu, cpu->ss, (uint16_t)(cpu->bp + 8));
    uint32_t model = mem_read16(cpu, DS, 0x88DC) | (uint32_t)mem_read16(cpu, DS, 0x88DE) << 16;
    int sh = mem_read8(cpu, (uint16_t)(model >> 16), (uint16_t)model) & 31;
    int ob = object(cpu, 1);
    if (ob < 0 || build->nprim == MAXPRIM || build->nvert == MAXVERT) { dropped++; return; }
    Prim *q = &build->prim[build->nprim++];
    q->kind = CIRCLE; q->v = build->nvert; q->n = 1; q->obj = (uint16_t)ob;
    corner(cpu, mem_read8(cpu, seg, (uint16_t)(off + 2)));
    q->r = (float)((int16_t)mem_read16(cpu, seg, off) * (double)(1u << sh));
    q->fill = ink(cpu, (uint8_t)W(0x2E9D), 0); q->alt = ink(cpu, (uint8_t)W(0x2E9D), 1); q->edge = q->fill;
    lens(cpu);
    tag(1);
}

void hd_draw_end(void) { if (tagging && !horizon) tag(0); }

void hd_horizon(CPU *cpu)               /* rb_39456(color, color, pitch, roll, far) */
{
    if (!building) return;
    uint8_t up = (uint8_t)ARG(0), down = (uint8_t)ARG(1);
    lens(cpu);
    build->csky = ink(cpu, up, 0); build->cground = ink(cpu, down, 0);
    build->pitch = ARG(2); build->roll = ARG(3); build->sky = 1; build->nband = 0;
    horizon = 1; tag(1);
}
void hd_level_horizon(CPU *cpu)         /* rb_399BF, the same arguments: the roll is not looked at */
{
    hd_horizon(cpu);
    if (!horizon) return;
    int last = SW(0x3EEE), c = W(0x3EF0) & 255;             /* rb_3EDCE */
    build->roll = 0;
    for (; c >= last && build->nband < 32; c--, build->nband++) {
        build->band[build->nband] = ink(cpu, (uint8_t)c, 0);
        build->bandh[build->nband] = (int16_t)W(W(0x3F12) + 2 * (c - last));
    }
}
void hd_horizon_end(void) { if (horizon) { horizon = 0; tag(0); } }

void hd_report(void)
{
    if (steps) fprintf(stderr, "[hd] %llu pictures, %llu objects, %.1f%% found in the picture before, %llu left out\n",
                       (unsigned long long)steps, (unsigned long long)objects, objects ? 100.0 * matched / objects : 0, (unsigned long long)dropped);
    if (drawings) fprintf(stderr, "[hd] drawn %llu times, %.1f ms each\n", (unsigned long long)drawings, draw_us / 1000.0 / drawings);
}

/* ---- the picture ------------------------------------------------------------- */

typedef struct {
    uint8_t px[480][320], tag[480][320];
    uint32_t ink[256];
    int rows, have_scene;
    Scene scene;
} Picture;
static Picture taken, pic;              /* the game's thread fills one, the window's draws the other */
#define pal pic.ink
#define draw pic.scene

static void copy_scene(Scene *to, const Scene *s)
{
    if (to->at == s->at && to->nprim == s->nprim) return;
    memcpy(to, s, offsetof(Scene, obj));
    memcpy(to->obj, s->obj, s->nobj * sizeof(Obj));
    memcpy(to->prim, s->prim, s->nprim * sizeof(Prim));
    memcpy(to->vert, s->vert, s->nvert * sizeof s->vert[0]);
}

void hd_capture(void)                   /* on the game's thread, the lock held (host.c) */
{
    taken.rows = vga_page(taken.px, taken.tag);
    for (int i = 0; i < 256; i++) taken.ink[i] = vga_color(i);
    taken.have_scene = shown->nobj || shown->sky;
    if (taken.have_scene) copy_scene(&taken.scene, shown);
}

int hd_take(void)                       /* on the window's, the lock held: 1 if there is anything new */
{
    size_t flat = offsetof(Picture, scene);
    int same = !memcmp(&pic, &taken, flat) && draw.at == taken.scene.at;
    if (!same) { memcpy(&pic, &taken, flat); copy_scene(&draw, &taken.scene); }
    return !same;
}

typedef struct { float x, y; } Pt;
static uint32_t *out;                   /* the world, w x h */
static int ow, oh, cx0, cx1, cy0, cy1;  /* and its clip, exclusive at the end */
static float sx, sy;

static void span(int y, float a, float b, uint32_t c, uint32_t c2)
{
    int l = (int)ceilf(a - 0.5f), r = (int)ceilf(b - 0.5f);
    if (l < cx0) l = cx0;
    if (r > cx1) r = cx1;
    uint32_t *o = out + (size_t)y * ow;
    if (c == c2) { for (int x = l; x < r; x++) o[x] = c; return; }
    int gy = (int)(y / sy);
    for (int x = l; x < r; x++) o[x] = (((int)(x / sx) + gy) & 1) ? c2 : c;
}

static void fill(const Pt *p, int n, uint32_t c, uint32_t c2)   /* even-odd, like the game for a convex one */
{
    float lo = p[0].y, hi = p[0].y;
    for (int i = 1; i < n; i++) { if (p[i].y < lo) lo = p[i].y; if (p[i].y > hi) hi = p[i].y; }
    if (hi < cy0 || lo > cy1) return;
    int y0 = lo < cy0 ? cy0 : (int)ceilf(lo - 0.5f), y1 = hi > cy1 ? cy1 : (int)ceilf(hi - 0.5f);
    for (int y = y0; y < y1; y++) {
        float yc = y + 0.5f, xs[2 * MAXPOLY]; int k = 0;
        for (int i = 0, j = n - 1; i < n; j = i++)
            if ((p[i].y <= yc) != (p[j].y <= yc)) xs[k++] = p[j].x + (yc - p[j].y) * (p[i].x - p[j].x) / (p[i].y - p[j].y);
        for (int i = 1; i < k; i++) for (int j = i; j && xs[j] < xs[j - 1]; j--) { float t = xs[j]; xs[j] = xs[j - 1]; xs[j - 1] = t; }
        for (int i = 0; i + 1 < k; i += 2) span(y, xs[i], xs[i + 1], c, c2);
    }
}

static void line(Pt a, Pt b, uint32_t c)        /* as thick as the game's: one of its pixels */
{
    float dx = b.x - a.x, dy = b.y - a.y, l = sqrtf(dx * dx + dy * dy), h = sy / 2;
    if (l < 0.01f) { dx = 1; dy = 0; l = 1; }
    dx *= h / l; dy *= h / l;
    Pt q[4] = { { a.x - dx - dy, a.y - dy + dx }, { b.x + dx - dy, b.y + dy + dx }, { b.x + dx + dy, b.y + dy - dx }, { a.x - dx + dy, a.y - dy - dx } };
    fill(q, 4, c, c);
}

static void place(const Obj *o, const int16_t *v, float t, float *r)
{
    float x = v[0] * o->scale, y = v[1] * o->scale, z = v[2] * o->scale;
    for (int i = 0; i < 3; i++) {
#define LERP(a, b) ((a) + ((b) - (a)) * t)
        r[i] = LERP(o->pm[i], o->m[i]) * x + LERP(o->pm[3 + i], o->m[3 + i]) * y + LERP(o->pm[6 + i], o->m[6 + i]) * z + LERP(o->pt[i], o->t[i]);
    }
}

static Pt project(const Scene *s, const float *r)
{
    float k = s->focal / r[1];          /* the middle of a game pixel is at +0.5 */
    return (Pt){ (s->cx + r[0] * k + 0.5f) * sx, (s->cy - r[2] * k + 0.5f) * sy };
}

static void background(const Scene *s, float t)
{
    uint16_t p = (uint16_t)(s->ppitch + (int)((int16_t)(s->pitch - s->ppitch) * t)), r = (uint16_t)(s->proll + (int)((int16_t)(s->roll - s->proll) * t));
    uint32_t up = pal[s->csky], down = pal[s->cground];
#define SWAP() { uint32_t c = up; up = down; down = c; }
    if (p > 0x4000 && p <= 0xC000) { p += 0x8000; SWAP() }
    if (r > 0x4000 && r <= 0xC000) { r += 0x8000; p += 0x8000; SWAP() }
#undef SWAP
    double a = p * 3.14159265358979 / 32768, b = r * 3.14159265358979 / 32768, c = fabs(cos(a));
    double dist = sin(a) / (c < 1e-4 ? 1e-4 : c) * s->focal, nx = sin(b), ny = cos(b);
    int flipped = up == pal[s->cground] && up != down;
    double px0 = s->cx + dist * nx + 0.5, py0 = s->cy + dist * ny + 0.5;
    for (int y = cy0; y < cy1; y++) {
        double e = ((y + 0.5) / sy - py0) * ny;         /* below the line where ((x - px0) nx + e) > 0 */
        uint32_t *o = out + (size_t)y * ow;
        if (s->nband) {
            double d = flipped ? e : -e;                /* into the sky */
            int k = 0;
            for (double top = s->bandh[0]; k < s->nband - 1 && d >= top; top += s->bandh[k]) k++;
            uint32_t c = d > 0 ? pal[s->band[k]] : pal[s->cground];
            for (int x = cx0; x < cx1; x++) o[x] = c;
            continue;
        }
        double at = fabs(nx) < 1e-9 ? (e > 0 ? -1e9 : 1e9) : (px0 - e / nx) * sx - 0.5;
        int split = at < cx0 ? cx0 : at > cx1 ? cx1 : (int)ceil(at);
        uint32_t left = nx >= 0 ? up : down, right = nx >= 0 ? down : up;
        if (fabs(nx) < 1e-9) { left = up; right = down; }
        for (int x = cx0; x < split; x++) o[x] = left;
        for (int x = split; x < cx1; x++) o[x] = right;
    }
}

static void world(const Scene *s, float t)
{
    cx0 = (int)(s->x0 * sx); cx1 = (int)ceilf((s->x1 + 1) * sx); cy0 = (int)(s->y0 * sy); cy1 = (int)ceilf((s->y1 + 1) * sy);
    if (cx0 < 0) cx0 = 0;
    if (cy0 < 0) cy0 = 0;
    if (cx1 > ow) cx1 = ow;
    if (cy1 > oh) cy1 = oh;
    if (s->sky) background(s, t);
    for (int i = 0; i < s->nprim; i++) {
        const Prim *q = &s->prim[i]; const Obj *o = &s->obj[q->obj];
        float v[MAXPOLY][3]; Pt p[2 * MAXPOLY]; int n = 0;
        for (int k = 0; k < q->n; k++) place(o, s->vert[q->v + k], t, v[k]);
        if (q->kind == CIRCLE) {
            if (v[0][1] < s->znear) continue;
            Pt m = project(s, v[0]);
            float r = q->r * s->focal / v[0][1], ry = (r > 102 ? 102 : r) + 0.5f, rx = ry * 1.25f * sx; ry *= sy;   /* rb_30DE5 stops at 102 */
            int y0 = (int)ceilf(m.y - ry - 0.5f), y1 = (int)ceilf(m.y + ry - 0.5f);
            for (int y = y0 < cy0 ? cy0 : y0; y < y1 && y < cy1; y++) {
                float d = (y + 0.5f - m.y) / ry, h = d * d < 1 ? rx * sqrtf(1 - d * d) : 0;
                span(y, m.x - h, m.x + h, pal[q->fill], pal[q->alt]);
            }
            continue;
        }
        for (int k = 0, j = q->n - 1; k < q->n; j = k++) {      /* clipped at the lens */
            if (q->n == 2 && !k) j = 0;
            int in = v[k][1] >= s->znear, was = v[j][1] >= s->znear;
            if (in != was) {
                float f = (s->znear - v[j][1]) / (v[k][1] - v[j][1]), c[3];
                for (int e = 0; e < 3; e++) c[e] = v[j][e] + (v[k][e] - v[j][e]) * f;
                p[n++] = project(s, c);
            }
            if (in) p[n++] = project(s, v[k]);
        }
        if (n < 2) continue;
        float x0 = p[0].x, x1 = x0, y0 = p[0].y, y1 = y0;
        for (int k = 1; k < n; k++) {
            if (p[k].x < x0) x0 = p[k].x;
            if (p[k].x > x1) x1 = p[k].x;
            if (p[k].y < y0) y0 = p[k].y;
            if (p[k].y > y1) y1 = p[k].y;
        }
        int solid = (q->kind & FILLED) && n > 2;
        if (solid) fill(p, n, pal[q->fill], pal[q->alt]);
        /* the game never draws a thing thinner than a pixel */
        int thin = solid && (x1 - x0 < sx || y1 - y0 < sy);
        if (!solid || thin || q->edge != q->fill)
            for (int k = 0; k < (n == 2 ? 1 : n); k++) line(p[k], p[(k + 1) % n], pal[thin && q->edge == q->fill ? q->fill : q->edge]);
    }
}

typedef struct { int a, b, f; } Tap;    /* two of the game's pixels and how much of the second, of 256 */
static Tap tap(int i, float scale, int n)
{
    float u = (i + 0.5f) / scale - 0.5f, k = floorf(u), g = (u - k - 0.5f) * scale + 0.5f;
    int a = (int)k, f = (int)((g < 0 ? 0 : g > 1 ? 1 : g) * 256);
    if (f >= 256) { a++; f = 0; }
    int b = a + 1;
    if (a < 0) a = 0;
    if (b >= n) b = n - 1;
    if (a >= n) a = n - 1;
    return (Tap){ a, b, a == b ? 0 : f };
}

/* The last captured picture at w x h into dst; `at` is the time it is shown
 * at (now_us's clock), 0 for now. Returns 1 while it is still moving. */
int hd_compose(uint32_t *dst, int w, int h, uint64_t at)
{
    static uint32_t *layer; static int cap;
    if (cap < w * h) { free(layer); layer = malloc((size_t)w * h * 4); cap = layer ? w * h : 0; if (!layer) return 0; }
    uint64_t began = host_us();
    int any = 0, moving = 0, rows = pic.rows;
    uint8_t (*px)[320] = pic.px, (*tg)[320] = pic.tag;
    if (rows < 1) return 0;
    for (int y = 0; y < rows && !any; y++) any = memchr(tg[y], 1, 320) != NULL;
    sx = w / 320.0f; sy = (float)h / rows; ow = w; oh = h; out = layer;
    int hd = any && pic.have_scene;
    if (hd) {
        float t = 1;
        if (!at) at = now_us();
        if (g_smooth && draw.step >= 20000 && draw.step < 150000 && at < draw.at + draw.step) {
            t = at > draw.at ? (float)(at - draw.at) / draw.step : 0; moving = 1;
        }
        world(&draw, t);
    }
    /* the game's pixels: sharp, their edges blended over one of ours */
    static Tap col[8192];
    for (int x = 0; x < w && x < 8192; x++) col[x] = tap(x, sx, 320);
    for (int y = 0; y < h; y++) {
        Tap r = tap(y, sy, rows); int a = r.a, b = r.b, f = r.f;
        const uint32_t *L = layer + (size_t)y * w; uint32_t *o = dst + (size_t)y * w;
        for (int x = 0; x < w && x < 8192; x++) {
            int p = col[x].a, q = col[x].b, g = col[x].f;
#define TAP(r, c) (hd && tg[r][c] ? L[x] : pal[px[r][c]])
            uint32_t c00 = TAP(a, p);
            if (g || f) {
                uint32_t c01 = g ? TAP(a, q) : c00, c10 = f ? TAP(b, p) : c00, c11 = g ? f ? TAP(b, q) : c01 : c10, c = 0xFF000000u;
                if (c00 != c01 || c00 != c10 || c00 != c11) {
                    for (int s = 0; s < 24; s += 8) {
                        unsigned u = ((c00 >> s) & 255) * (256 - g) + ((c01 >> s) & 255) * g, l = ((c10 >> s) & 255) * (256 - g) + ((c11 >> s) & 255) * g;
                        c |= ((u * (256 - f) + l * f) >> 16) << s;
                    }
                    c00 = c;
                }
            }
            o[x] = c00;
        }
    }
    drawings++; draw_us += host_us() - began;
    return moving;
}
