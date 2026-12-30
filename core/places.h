/* places.h - where one stopped: in a film, a long recording or a PDF, and what played last. Kept in the app's data; the places have no names there, only numbers made from them.
 * All of it is called with LOCK_UI held. */
#pragma once
#include "cloud.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LONG_SONG 600000                               /* ms: from this length on the place in a recording is kept, as of a book that is read aloud */
void places_load(void);
u32 place_of(const item *i);                           /* ms, or the page of a PDF. 0: from the beginning */
void place_keep(const item *i, u32 at, u32 of);        /* right at the beginning and the end it is forgotten instead */
/* what played last, to go on with it after the car was off */
void last_keep(const item *queue, int count, int at);  /* when something begins */
void last_at(const item *now, u32 ms);                 /* where in it, told all the time */
int last_there(item *i);                               /* 1: there is one, and this login or the stick has it */
int last_queue(item *queue, int most, int *at, u32 *ms);      /* how many */
void places_save(int now);                             /* writes what is new: at once, or 0: not more than every 20 s */
void places_forget(void);                              /* somebody signs out */
#ifdef __cplusplus
}
#endif
