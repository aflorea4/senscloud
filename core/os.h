/* os.h - what core/ needs of the system it runs on: src/os.c on the unit, tools/host_os.c on a Mac. */
#pragma once
#include "util.h"
#ifdef __cplusplus
extern "C" {
#endif
u32 os_ticks(void);                                    /* ms */
void os_sleep(u32 ms);
void *os_alloc(size_t n);                              /* zeroed */
void os_free(void *p);
void os_log(const char *f, ...);                       /* any app can read the log: no title, server, user or token */
void os_thread(const char *name, void (*fn)(void *), void *arg);
void os_thread_deep(const char *name, void (*fn)(void *), void *arg);      /* with a stack of 1 MB */
void os_stack(void);                                   /* before a call with large frames, somewhere down a deep stack: 80 kB more of it can be used */
enum { LOCK_UI, LOCK_JOBS, LOCK_ART, LOCK_PLAY, LOCK_LOGIN, LOCK_FETCH, LOCKS };      /* LOCK_LOGIN: g_set's address, token and device */
void os_lock(int which);
void os_unlock(int which);
void os_random(u8 *p, u32 n);
int os_offset(void);                                    /* minutes the car's clock is ahead of UTC */
void os_date(u32 *days, u32 *secs);                    /* since the year 0, as BearSSL counts */
u8 *os_load(const char *name, u32 *n);                 /* "content/x": from the package; else from the app's data. os_free it */
int os_save(const char *name, const void *p, u32 n);

/* a file on the first USB stick, in its Senscloud folder. name: made safe for FAT by os_stick_create, which never overwrites: "a (2).jpg" */
typedef struct os_file os_file;
int os_stick(void);                                    /* 1: there is a stick */
os_file *os_stick_create(const char *name, u32 kb);    /* 0: no stick, or no room for that much. "a/b.jpg": in a folder, which is made, too */
u32 os_stick_room(void);                               /* kB that are free, 0: no stick */
int os_stick_write(os_file *f, const u8 *p, u32 n);    /* 0: failed */
int os_stick_close(os_file *f, int keep);              /* keep 0: deletes it. 1: it is safely there */
/* what lies in that folder: the files whose names do not begin with a dot, by name. Gives how many, -1: no stick. bytes: 0xFFFFFFFF for 4 GB and more. time: UTC, seconds since 1970 */
typedef struct { char name[160]; u32 bytes, time; int folder; } os_entry;
int os_stick_list(const char *folder, os_entry *to, int most);      /* folder: "" the first one, or "a/b". Folders come first */
int os_stick_there(const char *name, os_entry *e);     /* 1: os_stick_create has made it before, or its folder; e: without the name */
os_file *os_stick_open(const char *name);              /* one of those names. 0: it is gone */
int os_stick_read(os_file *f, u32 at, u8 *p, u32 n);   /* from byte `at` on: bytes, 0 at the end, -1 the stick is gone. Close with os_stick_close(f, 1) */

/* TCP. url: "https://host:port/", for the unit's leave to go there */
int os_connect(const char *host, int port, const char *url, const volatile int *stop, char *why, int cap);      /* below 0: why */
int os_send(int s, const u8 *p, u32 n);                /* all of it: 0, else -1 */
int os_recv(int s, u8 *p, u32 n, u32 ms);              /* bytes, 0 closed, -1 broken, -2 nothing within that time */
void os_close(int s);
#ifdef __cplusplus
}
#endif
