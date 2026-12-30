#ifndef SC_SYS_TIME_H
#define SC_SYS_TIME_H
struct timeval { long tv_sec, tv_usec; };
static inline int gettimeofday(struct timeval *t, void *z) { (void)z; t->tv_sec = t->tv_usec = 0; return 0; }
#endif
