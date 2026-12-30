#ifndef SC_TIME_H
#define SC_TIME_H
#include <stddef.h>
typedef long long time_t;
struct tm { int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst; };
static inline time_t time(time_t *t) { if (t) *t = 0; return 0; }      /* nothing in a page depends on it */
static inline struct tm *gmtime(const time_t *t) { (void)t; return 0; }
#define localtime gmtime
#define timegm(t) ((time_t)0)
#define strftime(d, n, f, t) ((size_t)0)
#endif
