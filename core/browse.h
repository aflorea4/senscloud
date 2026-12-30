/* browse.h - all that is seen and touched. Plain C, drawn through draw.h. */
#pragma once
#include "draw.h"
#include "cloud.h"
#ifdef __cplusplus
extern "C" {
#endif
/* ---- the window's thread ---- */
void ui_start(void);                                   /* after settings_load */
void ui_place(int x, int y, int w, int h, int tile);   /* where the app may draw; tile: the small place, with a button for the full screen */
void ui_banner(int h);                                 /* so much above that place is under a banner of the unit, which takes the touches: only the name is drawn there. 0: none */
void ui_shown(int shown);                              /* 0: the app has left the screen, 1: it is back. For the PIN lock that comes by itself */
int ui_locked(void);                                   /* 1: the PIN is asked for: no title, artist or cover may be shown anywhere, and a film has to stop. Any thread; takes LOCK_UI */
void ui_moving_car(int moving);                        /* 1: the car restricts the driver. Told all the time. Then: no keyboard, pictures, films, texts, slideshow, deleting; music and lists stay */
/* kind 0: down, 1: up, 2: moved. Gives what the rest of the app has to do */
enum { UI_NOTHING, UI_TOGGLE, UI_FULL, UI_START, UI_STOP, UI_SEEK, UI_NEXT, UI_PREV };
int ui_touch(int kind, int x, int y, u32 ticks);
/* for UI_START: what to play, one after the other, from ui_at on; or one film (K_VIDEO). For UI_SEEK: ui_from, ms */
#define QUEUE_MOST 300
extern item ui_queue[QUEUE_MOST];
extern int ui_count, ui_at;
extern u32 ui_from;
extern volatile int ui_passenger;                      /* 1: a passenger watches, and the film may go on while the car moves. Asked for anew for each film, never kept */
extern int ui_video;                                   /* the shell's: 1 when the unit has the decoder for films (IHU 3.2) */
int ui_moving(void);                                   /* 1: something has changed or is on its way, draw again */

enum { SHOW_NOTHING, SHOW_PLAY, SHOW_PAUSE, SHOW_BUSY };
/* active: loading, playing or paused, not only a text. title, artist, album: from the file's tags, "" if it has none. text: T(...) or "" */
typedef struct { int show, next, active; u32 at, length; item now; char title[100], artist[100], album[100]; const char *text; int film, rotate; } ui_player;      /* film: with a picture. rotate: 0, 90, 180, 270, for draw_all */
void ui_playing(const ui_player *p);                   /* what the player does, told all the time */

/* ---- the drawing thread, from draw_all ---- */
int ui_frame(u32 ticks, rect *film);                   /* 0: there is no place to draw. film: where its picture goes, w 0 for none */
#ifdef __cplusplus
}
#endif
