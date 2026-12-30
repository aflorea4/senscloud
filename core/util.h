/* util.h - small helpers that need neither Windows nor a C library */
#pragma once
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
#ifdef __cplusplus
extern "C" {
#endif
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);

/* %d %u %x %s %c %% with an optional zero-padded width (%02x), %S: a 16-bit string. Always terminated. Returns the length. */
int fmt_v(char *out, int cap, const char *f, va_list ap);
int fmt(char *out, int cap, const char *f, ...);
int str_eq(const char *a, const char *b);
int str_int(const char *s, int otherwise);
/* "aa bb cc ..." of at most `most` bytes */
const char *hex_text(char *out, int cap, const u8 *p, u32 n, u32 most);

void str_copy(char *to, int cap, const char *from);
int str_starts(const char *s, const char *with);       /* capitals matter */
u64 str_big(const char *s);                            /* decimal digits, at most what fits */
int utf8_next(const char **s);                         /* the letter at *s, which moves on; -1: not UTF-8 (one byte further). 0 at the end, where it stays */
int utf8_put(char *out, u32 letter);                   /* 1 to 4 bytes */
void utf8_fix(char *s);                                /* what is no UTF-8, and control letters: a ? or a space */
int day_number(int y, int m, int d);                   /* days since 1970 */
void day_date(int day, int *y, int *m, int *d);
int str_find(const char *s, const char *what);         /* where, or -1; capitals do not matter */

/* reading JSON: a value is a stretch of the text, and nothing is built from it */
typedef struct { const char *p, *end; } jv;            /* p 0: there is none */
jv json(const char *p, u32 n);
jv json_key(jv object, const char *key);
int json_next(jv array, jv *it);                       /* it->p 0 at first; 0: that was the last */
const char *json_str(jv v, char *out, int cap);        /* UTF-8; "" if it is no text */
int json_int(jv v, int otherwise);
int json_true(jv v);
u32 json_mb(jv v);                                     /* a number of bytes, in MB; below 0 and none: 0 */
int json_quote(char *out, int cap, const char *s);     /* "s" with its quotes, for sending */
#ifdef __cplusplus
}
#endif
