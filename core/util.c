#include "util.h"

int fmt_v(char *out, int cap, const char *f, va_list ap)
{
  int o = 0;
#define PUT(c) do { if (o < cap - 1) out[o] = (char)(c); o++; } while (0)
  for (; *f; f++) {
    if (*f != '%') { PUT(*f); continue; }
    int zero = 0, width = 0;
    f++;
    if (*f == '0') zero = 1;
    while (*f >= '0' && *f <= '9') width = width * 10 + *f++ - '0';
    if (!*f) break;
    if (*f == 's') { const char *s = va_arg(ap, const char *); if (!s) s = "(null)"; while (*s) { PUT(*s); s++; } }
    else if (*f == 'S') { const u16 *s = va_arg(ap, const u16 *); if (s) while (*s) { PUT(*s < 127 && *s > 31 ? *s : '?'); s++; } }
    else if (*f == 'c') { int c = va_arg(ap, int); PUT(c); }
    else if (*f == 'd' || *f == 'u' || *f == 'x') {
      u32 v = va_arg(ap, u32), base = *f == 'x' ? 16 : 10;
      char t[12]; int n = 0, neg = *f == 'd' && (int)v < 0;
      if (neg) v = 0u - v;
      do { u32 d = v % base; t[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v /= base; } while (v);
      if (neg) PUT('-');
      for (int k = n + neg; k < width; k++) PUT(zero ? '0' : ' ');
      while (n) { n--; PUT(t[n]); }                    /* not t[--n]: PUT leaves its argument out when there is no room */
    } else PUT(*f);
  }
#undef PUT
  if (o > cap - 1) o = cap - 1;
  if (cap > 0) out[o] = 0;
  return o;
}

int fmt(char *out, int cap, const char *f, ...)
{
  va_list ap;
  va_start(ap, f);
  int n = fmt_v(out, cap, f, ap);
  va_end(ap);
  return n;
}

int str_eq(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }

int str_int(const char *s, int otherwise)
{
  int neg = 0, v = 0, any = 0;
  while (*s == ' ') s++;
  if (*s == '-') { neg = 1; s++; }
  for (; *s >= '0' && *s <= '9'; s++) { if (v < 214748364) v = v * 10 + *s - '0'; else v = 2147483647; any = 1; }      /* too long: the most there is */
  return any ? neg ? -v : v : otherwise;
}

const char *hex_text(char *out, int cap, const u8 *p, u32 n, u32 most)
{
  int o = 0;
  u32 i;
  out[0] = 0;
  for (i = 0; i < n && i < most && o < cap - 8; i++) o += fmt(out + o, cap - o, i ? " %02x" : "%02x", p[i]);
  if (i < n) fmt(out + o, cap - o, " ...");
  return out;
}

void str_copy(char *to, int cap, const char *from)
{
  int i = 0;
  while (from[i] && i < cap - 1) { to[i] = from[i]; i++; }
  while (i && from[i] && ((u8)from[i] & 0xC0) == 0x80) i--;      /* not in the middle of a letter */
  to[i] = 0;
}
int str_find(const char *s, const char *what)
{
  for (int i = 0; s[i]; i++) {
    int k = 0;
    while (what[k] && s[i + k] && (s[i + k] | 32) == (what[k] | 32)) k++;
    if (!what[k]) return i;
  }
  return -1;
}
int str_starts(const char *s, const char *with) { while (*with) if (*s++ != *with++) return 0; return 1; }
u64 str_big(const char *s)
{
  u64 v = 0;
  for (; *s >= '0' && *s <= '9'; s++) { if (v > 1844674407370955160ull) return ~0ull; v = v * 10 + (u32)(*s - '0'); }
  return v;
}

int utf8_next(const char **s)
{
  const u8 *p = (const u8 *)*s;
  u32 c = *p;
  if (!c) return 0;
  int n = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : -1;
  ++*s;
  if (n <= 0) return n ? -1 : (int)c;
  c &= 0x3Fu >> n;
  for (int i = 1; i <= n; i++) { if ((p[i] & 0xC0) != 0x80) return -1; c = c << 6 | (p[i] & 63u); }
  if ((n == 2 && c < 0x800) || (n == 3 && (c < 0x10000 || c > 0x10FFFF)) || (c >= 0xD800 && c < 0xE000)) return -1;
  *s += n;
  return (int)c;
}
int utf8_put(char *o, u32 c)
{
  if (c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) c = 0xFFFD;
  if (c < 0x80) { o[0] = (char)c; return 1; }
  if (c < 0x800) { o[0] = (char)(0xC0 | c >> 6); o[1] = (char)(0x80 | (c & 63)); return 2; }
  if (c < 0x10000) { o[0] = (char)(0xE0 | c >> 12); o[1] = (char)(0x80 | (c >> 6 & 63)); o[2] = (char)(0x80 | (c & 63)); return 3; }
  o[0] = (char)(0xF0 | c >> 18); o[1] = (char)(0x80 | (c >> 12 & 63)); o[2] = (char)(0x80 | (c >> 6 & 63)); o[3] = (char)(0x80 | (c & 63));
  return 4;
}
void utf8_fix(char *s)
{
  for (const char *p = s; *p; ) {
    char *was = s + (p - s);
    int c = utf8_next(&p);
    if (c < 0) *was = '?'; else if (c < 32 || c == 127) *was = ' ';
  }
}

int day_number(int y, int m, int d)
{
  if (m <= 2) { y--; m += 12; }
  int era = (y >= 0 ? y : y - 399) / 400, of = y - era * 400;
  return era * 146097 + of * 365 + of / 4 - of / 100 + (153 * (m - 3) + 2) / 5 + d - 1 - 719468;
}
void day_date(int day, int *y, int *m, int *d)
{
  day += 719468;
  int era = (day >= 0 ? day : day - 146096) / 146097, n = day - era * 146097;
  int of = (n - n / 1460 + n / 36524 - n / 146096) / 365, left = n - (365 * of + of / 4 - of / 100), k = (5 * left + 2) / 153;
  *d = left - (153 * k + 2) / 5 + 1; *m = k < 10 ? k + 3 : k - 9; *y = of + era * 400 + (*m <= 2);
}
