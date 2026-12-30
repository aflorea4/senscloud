/* art.h - previews, covers and whole pictures: fetched and decoded on a thread of its own, kept as long as there is room */
#pragma once
#include "cloud.h"
#ifdef __cplusplus
extern "C" {
#endif
#define ART_SLOTS 64
enum { ART_SMALL, ART_COVER, ART_FULL };               /* 160x160 cut to fit, 512x512, and whole within 1024x1024 (at most three of these are kept) */
void art_start(void);
/* the slot of this item's picture, or -1: it is on its way, or there is none (failed 1). Without g_set.thumbs only ART_FULL is fetched. aspect: its width by its height. since: when it came */
int art_get(const item *i, int size, u32 ticks, u32 *since, float *aspect, int *failed);
u32 art_tint(const item *i);                           /* a dark colour out of its cover, 0 as long as there is none. Text on it keeps 4.5 to 1 */
/* a page of the PDF that pdf_open gave this number, or a part of it. w 0: all of it. Else x, y, w, h say which part, 0 to 1, and wide how many points wide it is to be */
typedef struct { int doc, page, wide; float x, y, w, h; } art_piece;
int art_page(const art_piece *z, int ahead, u32 ticks, u32 *since, float *aspect, int *failed);      /* as art_get. ahead: only in case it is wanted next */
int art_page_wanted(int doc, art_piece *z);            /* for pdf.c: a slot to draw this for, or -1; then art_page_come, 0: it cannot be drawn */
void art_page_come(int slot, u8 *rgb, int w, int h);
void art_page_end(int doc);                            /* no more will come of this one */
int art_waits(void);                                   /* how many pictures are on their way: for the preview and the tests */
void art_forget(void);                                 /* another server or user */
extern volatile int art_news;                          /* one has come: draw again */
u8 *art_ready(int *slot, int *w, int *h);              /* for the drawing thread: a picture for OpenGL, then art_taken */
void art_taken(int slot);
/* a JPEG or PNG in memory as RGB, 3 bytes a point, at most 1024x1024 (larger ones are made smaller); os_free it. 0: it cannot be read. Any thread */
u8 *art_decode(const u8 *p, u32 n, int *w, int *h);
#ifdef __cplusplus
}
#endif
