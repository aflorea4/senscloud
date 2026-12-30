/* ihu/libc/pdf/libc.c (each name with u_ before it) against this computer's C library. Run by libc_test.py. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define F1(X) X(floor) X(ceil) X(sin) X(cos) X(tan) X(atan) X(asin) X(acos) X(exp) X(log) X(log2) X(log10) X(sqrt)
#define X(n) double u_##n(double);
F1(X)
#undef X
double u_fmod(double, double), u_atan2(double, double), u_pow(double, double), u_ldexp(double, int), u_frexp(double, int *), u_modf(double, double *), u_strtod(const char *, char **);
long u_strtol(const char *, char **, int);
unsigned long u_strtoul(const char *, char **, int);
void u_qsort(void *, size_t, size_t, int (*)(const void *, const void *));
void *u_bsearch(const void *, const void *, size_t, size_t, int (*)(const void *, const void *));
char *u_strstr(const char *, const char *), *u_strrchr(const char *, int), *u_strncpy(char *, const char *, size_t), *u_strpbrk(const char *, const char *);
size_t u_strspn(const char *, const char *), u_strcspn(const char *, const char *);
int u_strcmp(const char *, const char *), u_strncmp(const char *, const char *, size_t);
void *sc_memcpy(void *, const void *, size_t), *sc_memset(void *, int, size_t);
size_t fz_vsnprintf(char *d, size_t n, const char *f, va_list a) { return (size_t)vsnprintf(d, n, f, a); }

static int fails;
static void check(const char *what, int ok) { printf("%s %s\n", ok ? "ok   " : "FAIL ", what); fails += !ok; }
static double some(double most) { return ((double)rand() / RAND_MAX * 2 - 1) * most; }
static double off(double a, double b) { if (isnan(a) && isnan(b)) return 0; if (a == b) return 0; double d = fabs(a - b), m = fabs(b); return d / (m > 1 ? m : 1); }
static int less(const void *a, const void *b) { int x = *(const int *)a, y = *(const int *)b; return (x > y) - (x < y); }
static int sign(int a) { return (a > 0) - (a < 0); }

int main(void)
{
  static const double ODD[] = { 0, -0.0, 1, -1, 0.5, -0.5, 1.5, 2, 1e-300, 1e300, 4503599627370496.0, 4503599627370495.5, INFINITY, -INFINITY, NAN, 0.99999999999, M_PI, M_PI_2 };
  char t[200], what[80];
  srand(5);
#define X(n) { double w = 0; int kinds = 1; \
    for (int i = 0; i < 200000; i++) { double a = some(i % 3 ? i % 3 == 1 ? 1 : 30 : 700); if (a < 0 && (#n[0] == 'l' || #n[0] == 's' && #n[1] == 'q')) a = -a; if (#n[0] == 'a' && #n[1] != 't') a = some(1); if (#n[0] == 't' && fabs(cos(a)) < 1e-3) continue; \
      double x = u_##n(a), y = n(a), d = #n[0] == 'e' ? fabs(x / y - 1) : off(x, y); if (d > w) w = d; } \
    if (#n[0] != 't') for (int i = 0; i < (int)(sizeof ODD / sizeof *ODD); i++) { double x = u_##n(ODD[i]), y = n(ODD[i]); if (isnan(x) != isnan(y) || isinf(x) != isinf(y) || (!isnan(y) && !isinf(y) && fabs(ODD[i]) < 1e15 && off(x, y) > 1e-11)) { kinds = 0; printf("       " #n "(%g) = %g, not %g\n", ODD[i], x, y); } } \
    snprintf(what, sizeof what, "%s: %.1e off at most", #n, w); check(what, w < 1e-11 && kinds); }
  F1(X)
  { double w = 0, v = 0, p = 0, l = 0; int ok = 1;
    for (int i = 0; i < 200000; i++) {
      double a = some(1000), b = some(i % 2 ? 7 : 1000), d; int e, f;
      d = off(u_atan2(a, b), atan2(a, b)); if (d > w) w = d;
      d = off(u_fmod(a, b), fmod(a, b)); if (d > v) v = d;
      d = fabs(u_pow(fabs(a), b / 10) / pow(fabs(a), b / 10) - 1); if (d > p && isfinite(d)) p = d;
      d = off(u_ldexp(a, rand() % 80 - 40), 0); (void)d; int k = rand() % 80 - 40; d = off(u_ldexp(a, k), ldexp(a, k)); if (d > l) l = d;
      if (u_frexp(a, &e) != frexp(a, &f) || e != f) ok = 0;
      double q, r; if (u_modf(a, &q) != modf(a, &r) || q != r) ok = 0;
    }
    snprintf(what, sizeof what, "atan2 %.1e, fmod %.1e, pow %.1e, ldexp %.1e off", w, v, p, l); check(what, w < 1e-11 && v < 1e-9 && p < 1e-10 && l == 0); check("frexp and modf", ok);
    check("whole powers are exact", u_pow(2, 10) == 1024 && u_pow(-3, 3) == -27 && u_pow(10, 15) == 1e15 && u_pow(2, -2) == .25 && u_pow(0, 0) == 1 && isnan(u_pow(-2, .5)));
    check("atan2 on the axes", u_atan2(0, -1) == M_PI && u_atan2(-0.0, -1) == -M_PI && u_atan2(1, 0) == M_PI_2 && u_atan2(-1, 0) == -M_PI_2 && u_atan2(0, 1) == 0); }
  { double w = 0; int ends = 1;
    for (int i = 0; i < 100000; i++) { char *e, *f; snprintf(t, sizeof t, i % 2 ? "%.*g xyz" : "%.*fe", rand() % 15 + 1, some(i % 5 ? 1000 : 1e9)); double d = off(u_strtod(t, &e), strtod(t, &f)); if (d > w) w = d; if (e != f) ends = 0; }
    snprintf(what, sizeof what, "strtod: %.1e off at most", w); check(what, w < 1e-13 && ends); }
  { static const char *const N[] = { "0", "12", "-12", "+7", " 42z", "0x1F", "0x", "077", "99999999999999999999999", "-99999999999999999999999", "", "-", "zz", "- 5", "--5" }; int ok = 1;
    for (int b = 0; b <= 36; b += b == 0 ? 8 : b == 8 ? 2 : b == 10 ? 6 : 20) for (int i = 0; i < 15; i++) { char *e, *f; if (u_strtol(N[i], &e, b) != strtol(N[i], &f, b) || e != f) { ok = 0; printf("       strtol(\"%s\", %d)\n", N[i], b); } }
    check("strtol, with what is no number", ok); }
  { int ok = 1; static int a[3000], b[3000];
    for (int n = 0; n < 3000; n += n < 40 ? 1 : 370) { for (int i = 0; i < n; i++) a[i] = b[i] = rand() % (n + 1); u_qsort(a, (size_t)n, sizeof *a, less); qsort(b, (size_t)n, sizeof *b, less); if (memcmp(a, b, (size_t)n * sizeof *a)) ok = 0;
      for (int i = 0; i < 50 && n; i++) { int k = rand() % (n + 2), *x = u_bsearch(&k, a, (size_t)n, sizeof *a, less), *y = bsearch(&k, a, (size_t)n, sizeof *a, less); if (!x != !y || (x && *x != k)) ok = 0; } }
    check("qsort and bsearch", ok); }
  { int ok = 1; char a[40], b[40], c[40], d[40];
    for (int i = 0; i < 200000; i++) {
      for (char *p = a; p < a + 12; p++) *p = "abc"[rand() % 3]; for (char *p = b; p < b + 4; p++) *p = "abcd"[rand() % 4]; a[rand() % 12] = 0; a[12] = 0; b[rand() % 4] = 0;
      if (u_strstr(a, b) != strstr(a, b) || u_strrchr(a, 'b') != strrchr(a, 'b') || u_strspn(a, b) != strspn(a, b) || u_strcspn(a, b) != strcspn(a, b) || u_strpbrk(a, b) != strpbrk(a, b) || sign(u_strcmp(a, b)) != sign(strcmp(a, b)) || sign(u_strncmp(a, b, 2)) != sign(strncmp(a, b, 2))) ok = 0;
      memset(c, 1, sizeof c); memset(d, 1, sizeof d); u_strncpy(c, a, 9); strncpy(d, a, 9); if (memcmp(c, d, sizeof c)) ok = 0;
    }
    check("the letters", ok); }
  { int ok = 1; static unsigned char a[200], b[200], c[200];
    for (int i = 0; i < 100000; i++) { int x = rand() % 60, y = rand() % 60, n = rand() % 130; for (int k = 0; k < 200; k++) a[k] = (unsigned char)rand(), b[k] = c[k] = (unsigned char)k; sc_memcpy(b + x, a + y, (size_t)n); memcpy(c + x, a + y, (size_t)n); if (memcmp(b, c, 200)) ok = 0; sc_memset(b + y, x, (size_t)n); memset(c + y, x, (size_t)n); if (memcmp(b, c, 200)) ok = 0; i += 9; }
    check("copying and filling, from and to any place", ok); }
  return fails != 0;
}
