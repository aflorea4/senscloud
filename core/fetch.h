/* fetch.h - the bytes of what plays, fetched ahead on a thread of its own: a file from the server or the USB stick, or a film as the server's
 * transcoder gives it. A car needs a lot of it ahead: there are tunnels. Kept in blocks, so that a place already fetched is there at once. */
#pragma once
#include "cloud.h"
#ifdef __cplusplus
extern "C" {
#endif
void fetch_start(void);
#define STICK_PATH "usb:"                               /* an item whose path begins with this lies on the USB stick, under the name behind it */
int item_on_stick(const item *i);
int item_same(const item *a, const item *b);
/* what plays now. What is there of it already stays. 0: no memory */
int fetch_open(const item *i);
/* the same through the server's transcoder, from about ms on: one stream that begins at byte 0. most: lines of the picture wanted */
int fetch_open_server(const item *i, u32 ms, int most);
/* once the server's list is there: 1, when the stream begins and how long the film is */
int fetch_server_at(u32 *ms, u32 *length);
void fetch_close(void);
int fetch_get(u32 at, u8 *p, u32 n);                   /* bytes, 0 at the end, -1 given up: fetch_error, -2 nothing there yet */
void fetch_from(u32 at);                               /* what lies before is not needed any more; it is fetched from here on */
u32 fetch_reach(void);                                 /* how far behind fetch_from's place a byte may lie to be fetched before that moves on */
u32 fetch_ahead(void);                                 /* bytes that lie ready from there on */
int fetch_rest(void);                                  /* 1: all the rest of it lies ready, or as much as there is room for */
u32 fetch_size(void);                                  /* 0xFFFFFFFF: not known */
void fetch_next(const item *i);                        /* what comes after it, fetched when that is all there. 0: nothing */
const char *fetch_error(void);                         /* why it does not go on, once it has been tried more than once. "": it does */
u32 fetch_count(void);                                 /* bytes since the start of the app, for the log */
#ifdef __cplusplus
}
#endif
