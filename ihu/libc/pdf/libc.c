/* libc.c - the part of a C library that MuPDF needs, for the unit. tests/libc_test.py holds it against the Mac's. */
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <math.h>
#include <ctype.h>
#include <errno.h>
int sc_errno;

/* ---- memory ---- */
typedef uint32_t __attribute__((may_alias)) word;
void *sc_memset(void *d, int c, size_t n)
{
  unsigned char *p = d;
  word w = (unsigned char)c * 0x01010101u;
  for (; n && ((uintptr_t)p & 3); n--) *p++ = (unsigned char)c;
  for (; n >= 16; n -= 16, p += 16) { word *q = (word *)p; q[0] = w; q[1] = w; q[2] = w; q[3] = w; }
  while (n--) *p++ = (unsigned char)c;
  return d;
}
void *sc_memcpy(void *d, const void *s, size_t n)
{
  unsigned char *p = d;
  const unsigned char *q = s;
  if (n >= 16 && !(((uintptr_t)p ^ (uintptr_t)q) & 3)) {
    for (; (uintptr_t)p & 3; n--) *p++ = *q++;
    for (; n >= 16; n -= 16, p += 16, q += 16) { word *a = (word *)p; const word *b = (const word *)q; word w = b[0], x = b[1], y = b[2], z = b[3]; a[0] = w; a[1] = x; a[2] = y; a[3] = z; }
  }
  while (n--) *p++ = *q++;
  return d;
}

/* ---- letters ---- */
void *memchr(const void *s, int c, size_t n) { const unsigned char *p = s; for (; n; n--, p++) if (*p == (unsigned char)c) return (void *)p; return 0; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (unsigned char)*a - (unsigned char)*b; }
int strncmp(const char *a, const char *b, size_t n) { for (; n; n--, a++, b++) { if (*a != *b) return (unsigned char)*a - (unsigned char)*b; if (!*a) break; } return 0; }
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) { } return r; }
char *strncpy(char *d, const char *s, size_t n) { size_t i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; return d; }
char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }
char *strchr(const char *s, int c) { for (; ; s++) { if (*s == (char)c) return (char *)s; if (!*s) return 0; } }
char *strrchr(const char *s, int c) { const char *r = 0; for (; ; s++) { if (*s == (char)c) r = s; if (!*s) return (char *)r; } }
char *strstr(const char *s, const char *w) { size_t n = strlen(w); for (; ; s++) { if (!strncmp(s, w, n)) return (char *)s; if (!*s) return 0; } }
size_t strspn(const char *s, const char *set) { size_t n = 0; while (s[n] && strchr(set, s[n])) n++; return n; }
size_t strcspn(const char *s, const char *set) { size_t n = 0; while (s[n] && !strchr(set, s[n])) n++; return n; }
size_t strnlen(const char *s, size_t most) { size_t n = 0; while (n < most && s[n]) n++; return n; }
char *strncat(char *d, const char *s, size_t n) { char *e = d + strlen(d); while (n-- && *s) *e++ = *s++; *e = 0; return d; }
char *strpbrk(const char *s, const char *set) { s += strcspn(s, set); return *s ? (char *)s : 0; }
char *strerror(int e) { (void)e; return "no files here"; }

/* ---- numbers ---- */
unsigned long strtoul(const char *s, char **end, int base)
{
  const char *p = s, *from;
  unsigned long r = 0;
  int minus = 0, over = 0;
  while (isspace((unsigned char)*p)) p++;
  if (*p == '+' || *p == '-') minus = *p++ == '-';
  if ((base == 0 || base == 16) && *p == '0' && (p[1] | 32) == 'x' && isxdigit((unsigned char)p[2])) { p += 2; base = 16; }
  if (!base) base = *p == '0' ? 8 : 10;
  for (from = p; ; p++) {
    int c = (unsigned char)*p, d = isdigit(c) ? c - '0' : isalpha(c) ? (c | 32) - 'a' + 10 : 99;
    if (d >= base) break;
    if (r > (~0ul - (unsigned long)d) / (unsigned long)base) over = 1; else r = r * (unsigned long)base + (unsigned long)d;
  }
  if (end) *end = (char *)(p == from ? s : p);
  if (over) { errno = ERANGE; return ~0ul; }
  return minus ? 0 - r : r;
}
long strtol(const char *s, char **end, int base)
{
  const char *p = s;
  while (isspace((unsigned char)*p)) p++;
  int minus = *p == '-';
  unsigned long most = ~0ul >> 1, r;
  if (*p == '+' || *p == '-') p++;
  if (*p == '+' || *p == '-' || isspace((unsigned char)*p)) { if (end) *end = (char *)s; return 0; }
  char *e;
  r = strtoul(p, &e, base);
  if (end) *end = e == p ? (char *)s : e;
  if (r > most + (unsigned long)minus) { errno = ERANGE; r = most + (unsigned long)minus; }
  return minus ? (long)(0 - r) : (long)r;
}
int atoi(const char *s) { return (int)strtol(s, 0, 10); }
long long atoll(const char *s)
{
  unsigned long long r = 0;
  int minus = 0;
  while (isspace((unsigned char)*s)) s++;
  if (*s == '+' || *s == '-') minus = *s++ == '-';
  for (; isdigit((unsigned char)*s); s++) r = r * 10 + (unsigned long long)(*s - '0');
  return (long long)(minus ? 0 - r : r);
}
double strtod(const char *s, char **end)
{
  const char *p = s;
  double r = 0;
  int minus = 0, digits = 0, e = 0;
  while (isspace((unsigned char)*p)) p++;
  if (*p == '+' || *p == '-') minus = *p++ == '-';
  for (; isdigit((unsigned char)*p); p++, digits++) r = r * 10 + (*p - '0');
  if (*p == '.') for (p++; isdigit((unsigned char)*p); p++, digits++) { r = r * 10 + (*p - '0'); e--; }
  if (!digits) { if (end) *end = (char *)s; return 0; }
  if ((*p | 32) == 'e' && (isdigit((unsigned char)p[1]) || ((p[1] == '+' || p[1] == '-') && isdigit((unsigned char)p[2])))) {
    int m = p[1] == '-', x = 0;
    for (p += isdigit((unsigned char)p[1]) ? 1 : 2; isdigit((unsigned char)*p); p++) if (x < 10000) x = x * 10 + (*p - '0');
    e += m ? -x : x;
  }
  if (end) *end = (char *)p;
  if (r != 0 && e) { if (e < -300) { r *= 1e-300; e += 300; } r = e < -300 ? 0 : e < 0 ? r / pow(10, -e) : r * pow(10, e); }
  return minus ? -r : r;
}
double atof(const char *s) { return strtod(s, 0); }

/* ---- order ---- */
static void swap(unsigned char *a, unsigned char *b, size_t n) { while (n--) { unsigned char t = *a; *a++ = *b; *b++ = t; } }
void qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))      /* a heap: never slow, and no stack */
{
  unsigned char *b = base;
  if (n < 2 || !size) return;
  for (size_t from = n / 2, left = n; ; ) {
    if (from) from--; else { if (--left == 0) return; swap(b, b + left * size, size); }
    for (size_t i = from, k; (k = 2 * i + 1) < left; i = k) {
      if (k + 1 < left && cmp(b + k * size, b + (k + 1) * size) < 0) k++;
      if (cmp(b + i * size, b + k * size) >= 0) break;
      swap(b + i * size, b + k * size, size);
    }
  }
}
void *bsearch(const void *key, const void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
  const unsigned char *b = base;
  while (n) {
    const unsigned char *m = b + n / 2 * size;
    int c = cmp(key, m);
    if (!c) return (void *)m;
    if (c > 0) { b = m + size; n -= n / 2 + 1; } else n /= 2;
  }
  return 0;
}

/* ---- mathematics: good to some 12 digits, and a page needs 7 ---- */
typedef union { double d; uint64_t u; } bits;
double sqrt(double a) { double r; __asm__("vsqrt.f64 %P0, %P1" : "=w"(r) : "w"(a)); return r; }
float sqrtf(float a) { return (float)sqrt(a); }
double floor(double a)
{
  bits b = { a };
  int e = (int)(b.u >> 52 & 0x7FF) - 1023;
  if (e >= 52 || a == 0) return a;
  if (e < 0) return a < 0 ? -1 : 0;
  uint64_t part = ((uint64_t)1 << (52 - e)) - 1;
  if (!(b.u & part)) return a;
  b.u &= ~part;
  return a < 0 ? b.d - 1 : b.d;
}
double ceil(double a) { return -floor(-a); }
double modf(double a, double *whole) { *whole = trunc(a); return a - *whole; }
double ldexp(double a, int e)
{
  for (; e > 1000; e -= 1000) { a *= 0x1p1000; if (e > 5000) e = 5000; }
  for (; e < -1000; e += 1000) { a *= 0x1p-1000; if (e < -5000) e = -5000; }
  bits b;
  b.u = (uint64_t)(e + 1023) << 52;
  return a * b.d;
}
double frexp(double a, int *e)
{
  bits b = { a };
  int x = (int)(b.u >> 52 & 0x7FF);
  *e = 0;
  if (a == 0 || x == 0x7FF) return a;
  if (!x) { double r = frexp(a * 0x1p64, e); *e -= 64; return r; }
  *e = x - 1022;
  b.u = (b.u & ~((uint64_t)0x7FF << 52)) | (uint64_t)1022 << 52;
  return b.d;
}
double fmod(double a, double b)
{
  double x = fabs(a), y = fabs(b);
  if (isnan(a) || isnan(b) || isinf(a) || y == 0) return NAN;
  if (isinf(b)) return a;
  int ex, ey;
  frexp(y, &ey);
  while (x >= y) { frexp(x, &ex); double t = ldexp(y, ex - ey); if (t > x) t *= 0.5; x -= t; }
  return a < 0 ? -x : x;
}
static double wave(double a, int turn)
{
  if (isnan(a) || isinf(a)) return NAN;
  double k = floor(a * (2 / M_PI) + 0.5);
  if (k > 1e9 || k < -1e9) { a = fmod(a, 2 * M_PI); k = floor(a * (2 / M_PI) + 0.5); }
  double x = (a - k * 1.57079632673412561417e+00) - k * 6.07710050650619224932e-11, z = x * x;      /* pi / 2 in two parts */
  int q = ((int)((long)k & 3) + turn) & 3;
  double r = q & 1 ? 1 + z * (-1. / 2 + z * (1. / 24 + z * (-1. / 720 + z * (1. / 40320 + z * (-1. / 3628800 + z * (1. / 479001600 - z / 87178291200.))))))
                   : x * (1 + z * (-1. / 6 + z * (1. / 120 + z * (-1. / 5040 + z * (1. / 362880 + z * (-1. / 39916800 + z / 6227020800.))))));
  return q & 2 ? -r : r;
}
double sin(double a) { return wave(a, 0); }
double cos(double a) { return wave(a, 1); }
double tan(double a) { return sin(a) / cos(a); }
double atan(double a)
{
  double x = fabs(a), add = 0, r = 0, z, p;
  if (isnan(a)) return a;
  int turn = x > 1;
  if (turn) x = 1 / x;
  if (x > 0.26794919243112270647) { add = M_PI / 6; x = (x * 1.73205080756887729353 - 1) / (x + 1.73205080756887729353); }
  z = x * x; p = x;
  for (int i = 1; i < 25; i += 2) { r += (i & 2 ? -p : p) / i; p *= z; }
  r += add;
  if (turn) r = M_PI / 2 - r;
  return a < 0 ? -r : r;
}
double atan2(double y, double x)
{
  if (isnan(x) || isnan(y)) return NAN;
  if (x == 0 && y == 0) return signbit(x) ? (signbit(y) ? -M_PI : M_PI) : y;
  if (isinf(x) && isinf(y)) { x = x < 0 ? -1 : 1; y = y < 0 ? -1 : 1; }
  if (fabs(y) > fabs(x)) return (y < 0 ? -M_PI / 2 : M_PI / 2) - atan(x / y);
  double r = atan(y / x);
  return x > 0 ? r : signbit(y) ? r - M_PI : r + M_PI;
}
double asin(double a) { return atan2(a, sqrt((1 - a) * (1 + a))); }
double acos(double a) { return atan2(sqrt((1 - a) * (1 + a)), a); }
double exp(double a)
{
  if (isnan(a)) return a;
  if (a > 709.79) return HUGE_VAL;
  if (a < -745.2) return 0;
  double k = floor(a / M_LN2 + 0.5), x = (a - k * 6.93147180369123816490e-01) - k * 1.90821492927058770002e-10, r = 1;      /* ln 2 in two parts */
  for (int i = 14; i > 0; i--) r = 1 + x * r / i;
  return ldexp(r, (int)k);
}
double log(double a)
{
  int e;
  if (isnan(a) || a < 0) return NAN;
  if (a == 0) return -HUGE_VAL;
  if (isinf(a)) return a;
  double m = frexp(a, &e);
  if (m < 0.70710678118654752440) { m *= 2; e--; }
  double x = (m - 1) / (m + 1), z = x * x, r = 0;
  for (int i = 21; i > 0; i -= 2) r = r * z + 1. / i;
  return 2 * x * r + e * 1.90821492927058770002e-10 + e * 6.93147180369123816490e-01;
}
double log2(double a) { return log(a) / M_LN2; }
double log10(double a) { return log(a) / 2.30258509299404568402; }
double pow(double a, double b)
{
  if (b == 0 || a == 1) return 1;
  if (isnan(a) || isnan(b)) return NAN;
  double k = fabs(b);
  if (k < 2000000000 && k == floor(k)) {               /* a whole one: exact as long as it can be */
    double r = 1, x = a;
    if (k > 64) { r = exp(k * log(fabs(a))); if (a < 0 && ((unsigned)k & 1)) r = -r; }
    else for (unsigned n = (unsigned)k; n; n >>= 1, x *= x) if (n & 1) r *= x;
    return b < 0 ? 1 / r : r;
  }
  if (a == 0) return b < 0 ? HUGE_VAL : 0;
  return a < 0 ? NAN : exp(b * log(a));
}

/* ---- the rest ---- */
size_t fz_vsnprintf(char *d, size_t n, const char *f, va_list a);      /* MuPDF has its own */
int vsnprintf(char *d, size_t n, const char *f, va_list a) { return (int)fz_vsnprintf(d, n, f, a); }
int snprintf(char *d, size_t n, const char *f, ...) { va_list a; va_start(a, f); int r = vsnprintf(d, n, f, a); va_end(a); return r; }
char *getenv(const char *name) { (void)name; return 0; }
int sprintf(char *d, const char *f, ...) { va_list a; va_start(a, f); int r = vsnprintf(d, 256, f, a); va_end(a); return r; }      /* only short ones, for names of glyphs and in messages */
int sscanf(const char *s, const char *f, ...) { (void)s; (void)f; return 0; }
void *malloc(size_t n) { (void)n; return 0; }
void *calloc(size_t n, size_t size) { (void)n; (void)size; return 0; }
void *realloc(void *p, size_t n) { (void)p; (void)n; return 0; }
void free(void *p) { (void)p; }
#ifndef SC_TEST
/* what the compiler calls to turn 64-bit whole numbers into others and back */
double __i64tod(long long a) { return (double)(int)(a >> 32) * 4294967296.0 + (double)(unsigned)a; }
float __i64tos(long long a) { return (float)__i64tod(a); }
static long long whole(double a)
{
  int minus = a < 0;
  if (minus) a = -a;
  if (!(a < 9223372036854775808.0)) return minus ? (long long)(1ull << 63) : (long long)~(1ull << 63);
  unsigned high = (unsigned)(a / 4294967296.0);
  unsigned long long r = (unsigned long long)high << 32 | (unsigned)(a - (double)high * 4294967296.0);
  return minus ? -(long long)r : (long long)r;
}
long long __stoi64(float a) { return whole((double)a); }
long long __dtoi64(double a) { return whole(a); }
#endif
