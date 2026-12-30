/* pin.h - the PIN that keeps others out of the app: six digits, of which only a slow hash is kept, in g_set.pin. The screens are browse.c's.
 * It does not encrypt anything. The functions are for LOCK_UI's holder and come back at once: the hash is worked out on a thread of its own. */
#pragma once
#include "cloud.h"
#ifdef __cplusplus
extern "C" {
#endif
#define PIN_DIGITS 6
enum { PIN_NONE, PIN_GOOD, PIN_DAMAGED };              /* DAMAGED: there is something that cannot be read. It is a lock that no PIN opens */
int pin_there(void);
void pin_start(void);                                  /* after settings_load: a wait that was running begins again */
enum { PIN_IDLE, PIN_WORKING, PIN_RIGHT, PIN_WRONG, PIN_MADE };
extern volatile int pin_state;                         /* RIGHT, WRONG and MADE stay until pin_seen */
void pin_seen(void);
int pin_check(const char *digits, u32 ticks);          /* 0: not now. It is counted as wrong and saved before anything is said */
int pin_make(const char *digits);                      /* a new one, saved */
void pin_off(void);
u32 pin_wait(u32 ticks);                               /* ms until the next try, after too many wrong ones */
void pin_wipe(void *p, u32 n);                         /* zeros that the compiler does not leave out */
#ifdef __cplusplus
}
#endif
