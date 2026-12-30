/* json.c - see util.h */
#include "util.h"

static const char *space(const char *p, const char *end) { while (p < end && (u8)*p <= ' ') p++; return p; }
/* the end of the value that begins at p */
static const char *over(const char *p, const char *end)
{
  int depth = 0;
  while (p < end) {
    char c = *p;
    if (c == '"') { for (p++; p < end && *p != '"'; p++) if (*p == '\\') p++; p++; if (p > end) p = end; if (!depth) return p; continue; }
    if (c == '{' || c == '[') depth++;
    else if (c == '}' || c == ']') { if (!depth) return p; if (!--depth) return p + 1; }
    else if (!depth && (c == ',' || (u8)c <= ' ')) return p;
    p++;
  }
  return end;
}
jv json(const char *p, u32 n) { jv v = { space(p, p + n), p + n }; if (v.p >= v.end) v.p = 0; return v; }

jv json_key(jv o, const char *key)
{
  jv none = { 0, 0 };
  if (!o.p || *o.p != '{') return none;
  for (const char *p = o.p + 1; ; ) {
    p = space(p, o.end);
    if (p >= o.end || *p != '"') return none;
    const char *k = p + 1, *e = over(p, o.end);
    if (e - p < 2 || e[-1] != '"') return none;      /* broken off inside it */
    int same = 1;
    u32 n = (u32)(e - k) - 1;
    for (u32 i = 0; i < n && same; i++) same = key[i] && k[i] == key[i];
    same = same && !key[n];
    p = space(e, o.end);
    if (p >= o.end || *p != ':') return none;
    p = space(p + 1, o.end);
    if (p >= o.end) return none;
    e = over(p, o.end);
    if (same) { jv v = { p, e }; return v; }
    p = space(e, o.end);
    if (p >= o.end || *p != ',') return none;
    p++;
  }
}
int json_next(jv a, jv *it)
{
  const char *p;
  if (!a.p || *a.p != '[') return 0;
  p = space(it->p ? it->end : a.p + 1, a.end);
  if (it->p) { if (p >= a.end || *p != ',') return 0; p = space(p + 1, a.end); }
  if (p >= a.end || *p == ']') return 0;
  it->p = p; it->end = over(p, a.end);
  return it->end > p;
}

static int hex4(const char *p, const char *end)
{
  int v = 0;
  if (end - p < 4) return '?';
  for (int i = 0; i < 4; i++) { int c = p[i] | 32; v = v * 16 + (c >= 'a' ? c - 'a' + 10 : c - '0') % 16; }
  return v;
}
const char *json_str(jv v, char *out, int cap)
{
  int o = 0;
  out[0] = 0;
  if (!v.p || *v.p != '"') return out;
  for (const char *p = v.p + 1; p < v.end - 1 && o < cap - 1; p++) {
    u32 c = (u8)*p;
    if (c == '\\') {
      c = (u8)*++p;
      if (c == 'n' || c == 'r' || c == 't') c = ' ';
      else if (c == 'u') {
        c = (u32)hex4(p + 1, v.end); p += 4;
        if (c >> 10 == 0x36 && v.end - p > 6 && p[1] == '\\' && p[2] == 'u') { c = 0x10000 + ((c & 1023) << 10) + ((u32)hex4(p + 3, v.end) & 1023); p += 6; }
        char l[4];
        int n = utf8_put(l, c ? c : ' ');
        if (o + n >= cap) break;
        for (int i = 0; i < n; i++) out[o++] = l[i];
        continue;
      }
    }
    out[o++] = (char)c;
  }
  out[o] = 0;
  int k = o;                                           /* a letter that was cut goes */
  while (k && ((u8)out[k - 1] & 0xC0) == 0x80) k--;
  if (k && (u8)out[k - 1] >= 0xC0 && o - k < ((u8)out[k - 1] >= 0xF0 ? 3 : (u8)out[k - 1] >= 0xE0 ? 2 : 1)) out[k - 1] = 0;
  utf8_fix(out);
  return out;
}
int json_int(jv v, int otherwise) { return v.p && ((*v.p >= '0' && *v.p <= '9') || *v.p == '-') ? str_int(v.p, otherwise) : otherwise; }
int json_true(jv v) { return v.p && *v.p == 't'; }
u32 json_mb(jv v) { u64 n = v.p && *v.p >= '0' && *v.p <= '9' ? str_big(v.p) >> 20 : 0; return n > 0xFFFFFFFFu ? 0xFFFFFFFFu : (u32)n; }
int json_quote(char *out, int cap, const char *s)
{
  int o = 0;
  if (cap < 3) return 0;
  out[o++] = '"';
  for (; *s && o < cap - 8; s++) {
    if (*s == '"' || *s == '\\') { out[o++] = '\\'; out[o++] = *s; }
    else if ((u8)*s < 32) o += fmt(out + o, cap - o, "\\u%04x", (u32)(u8)*s);
    else out[o++] = *s;
  }
  out[o++] = '"'; out[o] = 0;
  return o;
}
