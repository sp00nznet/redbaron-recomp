/*
 * lifted.h - what the generated C (work/<game>/gen/) compiles against.
 *
 * The CPU model is pcrecomp's runtime/recomp16/cpu.h, used as-is. Everything
 * the lifted code calls out to -- interrupts, ports, indirect dispatch, the
 * x87 -- is declared here and implemented by the DOS machine in src/.
 * See docs/architecture.md.
 */
#pragma once

#define RECOMP_MEM_HOOK          /* planar VGA: A000 is not plain memory */
#define RECOMP_IRQ               /* loops poll the timer/keyboard/SB */
#include "recomp16/cpu.h"
#include "recomp16/codeblob.h"
#include <math.h>

/* ---- x87 (Borland's emulator INTs, decoded as the ops they stand for) ---- */
typedef struct { double st[8]; int top; uint16_t sw, cw; } X87;
extern X87 g_x87;
#define X87_ST(i) g_x87.st[(g_x87.top + (i)) & 7]
static inline void x87_push(double v) { g_x87.top = (g_x87.top - 1) & 7; X87_ST(0) = v; }
static inline void x87_pop(void) { g_x87.top = (g_x87.top + 1) & 7; }
double   x87_rd(CPU *cpu, uint16_t seg, uint16_t off, int kind);
void     x87_wr(CPU *cpu, uint16_t seg, uint16_t off, int kind, double v);
void     x87_cmp(double a, double b);
uint16_t x87_sw(void);
void     x87_arith(int op, double *dst, double src);
void     x87_unhandled(const char *what);
void     x87_emu3e(CPU *cpu, uint8_t fn);

/* ---- services ---- */
void dos_int21(CPU *cpu);
void bios_int10(CPU *cpu);
void bios_int16(CPU *cpu);
void mouse_int33(CPU *cpu);
void int_handler(CPU *cpu, unsigned num);

uint8_t  port_in8(CPU *cpu, uint16_t port);
uint16_t port_in16(CPU *cpu, uint16_t port);
void     port_out8(CPU *cpu, uint16_t port, uint8_t v);
void     port_out16(CPU *cpu, uint16_t port, uint16_t v);

/* ---- hooks tools/lift.py wraps around game routines (HOOKS there) ---- */
void ps_idle(CPU *cpu);
void ps_mission_done(void);
void hd_scene(CPU *cpu);
void hd_scene_end(CPU *cpu);
void hd_object(CPU *cpu);
void hd_poly(CPU *cpu);
void hd_circle(CPU *cpu);
void hd_draw_end(void);
void hd_horizon(CPU *cpu);
void hd_level_horizon(CPU *cpu);
void hd_horizon_end(void);

/* ---- indirect control flow ---- */
void recomp_dispatch(CPU *cpu, uint16_t seg, uint16_t off);   /* jmp: no frame */
void dispatch_near(CPU *cpu, uint16_t cs, uint16_t off);      /* call: 2-byte frame pushed */
void dispatch_far(CPU *cpu, uint16_t seg, uint16_t off);      /* call: 4-byte frame pushed */
int  div_fault(CPU *cpu);                                      /* 1: run the divide again */
int  cpu_lar(CPU *cpu, uint16_t sel, uint16_t *out);
int  cpu_lsl(CPU *cpu, uint16_t sel, uint16_t *out);

typedef struct { uint32_t addr; void (*fn)(CPU *); } RecompFunc;

/* One lifted program, emitted by tools/lift.py into work/<id>/gen/recomp_dispatch.c.
 * All load at the same paragraph (LOAD_SEG in tools/lift.py, baked into the
 * lifted C), one after the other, as GCD.COM runs them. */
#define PSP_SEG  0x0100
#define LOAD_SEG 0x0110
typedef struct {
    const char *id, *exe;
    uint16_t entry_cs, entry_ip, entry_ss, entry_sp, dgroup;
    const RecompFunc *funcs; unsigned nfuncs;
    const uint8_t *image; unsigned image_len;
    const uint16_t (*relocs)[2]; unsigned nrelocs;
    const CodeBlobEntry *blobs; unsigned nblobs;      /* the drivers it loads (codeblob.h) */
    uint16_t *blob_seg; const uint32_t *blob_virt; unsigned blob_slots;
} Program;
