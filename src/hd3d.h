/* hd3d.h - the world at the window's resolution and between the game's steps. */
#pragma once
#include <stdint.h>
extern int g_hd;                        /* 1: the world at the window's resolution */
extern int g_smooth;                    /* 1: and between two steps of the game */
void hd_flip(void);
extern int hd_new;                      /* a new step is on the page: take it now */
void hd_capture(void);
int  hd_take(void);
int  hd_compose(uint32_t *dst, int w, int h, uint64_t at);
void hd_report(void);
