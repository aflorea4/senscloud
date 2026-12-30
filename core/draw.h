/* draw.h - draws with OpenGL ES 2: the film's picture, and over it the boxes, letters, icons and pictures that browse.c puts down.
 * Plain C with nothing of the unit in it, so tools/preview.py draws the same on a Mac.
 * All places are in units of a window of 768 x 1024, whatever its pixels are. */
#pragma once
#include "util.h"
#ifdef __cplusplus
extern "C" {
#endif
int draw_load(void *(*find)(const char *name));        /* OpenGL's functions; 0: one is missing */
int draw_font(const u8 *file, u32 n);                  /* content/font.bin, which has to stay in memory; 0: it is not one */
/* the drawing thread, with OpenGL's context current. y: 0 for no film, else a plane of w x h and pairs of w/2 x h/2. rotate: 0, 90, 180 or 270, clockwise */
void draw_all(const u8 *y, const u8 *uv, int w, int h, int fresh, u32 ticks, int rotate);
extern volatile int draw_broken;

/* ---- for browse.c, while a frame is put together ---- */
#define I(id, name, full) id,
enum {
#include "icons.def"
  I_COUNT };
#undef I
typedef struct { float x, y, w, h; } rect;
rect d_clip(rect r);                                   /* nothing is drawn outside; gives the one before */
void d_shade(float x, float y, float w, float h, u32 rgb, float over, float under);      /* one colour, from one strength at its top to another at its bottom */
void d_box(float x, float y, float w, float h, float round, u32 rgb, float alpha);
void d_icon(int icon, float cx, float cy, float size, u32 rgb, float alpha);      /* I_, its middle at cx, cy */
void d_art(int slot, float aspect, float x, float y, float w, float h, float round, float alpha);      /* fills the place; what is too much of it is cut off */
enum { SMALL, NORMAL, BIG };                           /* letters of 20, 26 and 40 */
int d_has(int size, u32 code);                         /* 0: a box is drawn for this letter */
float d_width(int size, const char *s);
/* y: the line that the letters stand on. Cut with "..." at `most` wide. Gives its width */
float d_text(int size, float x, float y, const char *s, float most, u32 rgb, float alpha);
/* how many bytes of s go on one line, cut between words if it can be; *next: where the next line begins, s[*next] is 0 at the end */
int d_fit(int size, const char *s, float most, int *next);
void d_slice(int size, float x, float y, const char *s, int n, u32 rgb, float alpha);      /* those n bytes */
/* over several lines, `step` apart; gives how many there are. lines: at most that many, the last one cut with "..."; draw 0: only counts */
int d_lines(int size, float x, float y, const char *s, float most, float step, int lines, u32 rgb, float alpha, int draw);
#ifdef __cplusplus
}
#endif
