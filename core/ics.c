/* ics.c - see ics.h. Nothing is built from the file: it is read again for every question, with a limit to how much reading one file may cause. */
#include "ics.h"

typedef int64_t i64;
enum { AT_NONE, AT_DATE, AT_CAR, AT_UTC, AT_ZONE };    /* what a time refers to */
typedef struct { int day, sec, at; const char *zone; } when;      /* zone: its VTIMEZONE */
typedef struct { const char *t; int left, offset; i64 from, to; void (*got)(void *, const ics_event *); void *ctx; } job;

static int up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
/* the property's line: after its name, at ";" or ":". 0: another one */
static const char *is(const char *line, const char *name)
{
  while (*name) if (up(*line++) != *name++) return 0;
  return *line == ':' || *line == ';' ? line : 0;
}
static const char *next(job *j, const char *p) { const char *q = p; while (*q && *q != '\n') q++; j->left -= (int)(q - p) + 1; return *q && j->left > 0 ? q + 1 : 0; }
static const char *value(const char *p)
{
  int quoted = 0;
  for (; *p && *p != '\n'; p++) { if (*p == '"') quoted = !quoted; else if (*p == ':' && !quoted) return p + 1; }
  return p;
}
static int param(const char *p, const char *name, char *out, int cap)
{
  int quoted = 0;
  out[0] = 0;
  for (; *p && *p != '\n' && (quoted || *p != ':'); p++) {
    if (*p == '"') quoted = !quoted;
    if (*p != ';' || quoted) continue;
    const char *q = p + 1, *n = name;
    while (*n && up(*q) == *n) q++, n++;
    if (*n || *q != '=') continue;
    int k = 0;
    for (q++; *q && *q != '\n' && *q != ':' && *q != ';' && *q != ','; q++) if (*q == '"') { for (q++; *q && *q != '"' && *q != '\n'; q++) if (k < cap - 1) out[k++] = *q; if (*q != '"') break; } else if (k < cap - 1) out[k++] = *q;
    out[k] = 0;
    return 1;
  }
  return 0;
}
static int begins(const char *line, const char *what) { const char *v = is(line, "BEGIN"); if (!v) return 0; for (v++; *what; ) if (up(*v++) != *what++) return 0; return *v == '\n' || !*v || *v == ' '; }

/* the property `name` of the component whose first line is `in`, not of one inside it. after: one that was found, for the next. 0: none */
static const char *prop(job *j, const char *in, const char *name, const char *after)
{
  int depth = 0;
  for (const char *p = after ? after : in; (p = next(j, p)); ) {
    if (is(p, "BEGIN")) depth++;
    else if (is(p, "END")) { if (!depth--) return 0; }
    else if (!depth) { const char *v = is(p, name); if (v) return v; }
  }
  return 0;
}

/* ---- times ---- */
static int digits(const char *p, int n) { int v = 0; for (; n--; p++) { if (*p < '0' || *p > '9') return -1; v = v * 10 + *p - '0'; } return v; }
static int month_length(int y, int m) { return m == 2 ? 28 + ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0) : 30 + ((m + (m > 7)) & 1); }
static int read_time(const char *p, when *w)           /* 20260131 or 20260131T120000, with a Z for UTC */
{
  int y = digits(p, 4), m = y < 0 ? -1 : digits(p + 4, 2), d = m < 0 ? -1 : digits(p + 6, 2);
  w->at = AT_NONE; w->sec = 0; w->zone = 0;
  if (y < 1583 || y > 2200 || m < 1 || m > 12 || d < 1 || d > month_length(y, m)) return 0;
  w->day = day_number(y, m, d); w->at = AT_DATE;
  if (p[8] != 'T') return 1;
  int h = digits(p + 9, 2), i = h < 0 ? -1 : digits(p + 11, 2), s = i < 0 ? -1 : digits(p + 13, 2);
  if (s < 0 || h > 24 || i > 59 || s > 60) return w->at = AT_NONE;
  w->sec = h * 3600 + i * 60 + s;
  w->at = p[15] == 'Z' ? AT_UTC : AT_CAR;
  return 1;
}

typedef struct {
  int freq, every, count, until_at, days, monthdays, months, places, week, strange;
  i64 until;                                           /* as it stands there: UTC with until_at AT_UTC, else the event's own clock; a day: its end */
  signed char ord[24], day[24], monthday[31], place[12];
} rule;
enum { DAILY = 1, WEEKLY, MONTHLY, YEARLY };
static int day_name(const char *p) { static const char N[] = "SUMOTUWETHFRSA"; for (int i = 0; i < 7; i++) if (up(p[0]) == N[2 * i] && up(p[1]) == N[2 * i + 1]) return i; return -1; }
static int small(const char **p) { int neg = **p == '-', v = 0; if (**p == '-' || **p == '+') ++*p; while (**p >= '0' && **p <= '9') { if (v < 100000) v = v * 10 + **p - '0'; ++*p; } return neg ? -v : v; }
static void read_rule(const char *p, rule *r)
{
  memset(r, 0, sizeof *r);
  r->every = 1; r->week = 1;
  while (*p && *p != '\n') {
    char k[12];
    int n = 0;
    while (*p && *p != '=' && *p != '\n' && *p != ';') { if (n < 11) k[n++] = (char)up(*p); p++; }
    k[n] = 0;
    if (*p != '=') { if (*p == ';') p++; continue; }
    p++;
    if (str_eq(k, "FREQ")) r->freq = up(*p) == 'D' ? DAILY : up(*p) == 'W' ? WEEKLY : up(*p) == 'M' && up(p[1]) == 'O' ? MONTHLY : up(*p) == 'Y' ? YEARLY : 0;
    else if (str_eq(k, "INTERVAL")) { r->every = small(&p); if (r->every < 1) r->every = 1; if (r->every > 10000) r->every = 10000; }
    else if (str_eq(k, "COUNT")) { r->count = small(&p); if (r->count < 1) r->count = 1; }
    else if (str_eq(k, "UNTIL")) { when w; if (read_time(p, &w)) { r->until_at = w.at; r->until = (i64)w.day * 86400 + (w.at == AT_DATE ? 86399 : w.sec); } }
    else if (str_eq(k, "WKST")) { r->week = day_name(p); if (r->week < 0) r->week = 1; }
    else if (str_eq(k, "BYDAY")) { for (;;) { int o = small(&p), d = *p && p[1] ? day_name(p) : -1; if (d < 0) break; if (r->days < 24 && o > -54 && o < 54) { r->ord[r->days] = (signed char)o; r->day[r->days++] = (signed char)d; } p += 2; if (*p != ',') break; p++; } }
    else if (str_eq(k, "BYMONTH")) { for (;;) { int m = small(&p); if (m > 0 && m < 13) r->months |= 1 << m; if (*p != ',') break; p++; } }
    else if (str_eq(k, "BYMONTHDAY")) { for (;;) { int d = small(&p); if (d && d > -32 && d < 32 && r->monthdays < 31) r->monthday[r->monthdays++] = (signed char)d; if (*p != ',') break; p++; } }
    else if (str_eq(k, "BYSETPOS")) { for (;;) { int d = small(&p); if (d && d > -127 && d < 127 && r->places < 12) r->place[r->places++] = (signed char)d; if (*p != ',') break; p++; } }
    else if (str_eq(k, "BYYEARDAY") || str_eq(k, "BYWEEKNO")) r->strange = 1;
    while (*p && *p != ';' && *p != '\n') p++;
    if (*p == ';') p++;
  }
}
static int weekday(int day) { int w = (day + 4) % 7; return w < 0 ? w + 7 : w; }      /* 0: Sunday */

typedef struct { int first, len; u8 on[48]; } span;    /* the days that a rule gives in one of its days, weeks, months or years */
static int on(const span *s, int i) { return s->on[i >> 3] >> (i & 7) & 1; }
static void month_days(const rule *r, int y, int m, int own, span *s)
{
  int len = month_length(y, m), base = day_number(y, m, 1);
  for (int d = 1; d <= len; d++) {
    int ok = 1;
    if (!r->monthdays && !r->days) ok = d == own;
    if (r->monthdays) { ok = 0; for (int i = 0; i < r->monthdays; i++) ok |= r->monthday[i] == d || r->monthday[i] == d - len - 1; }
    if (r->days && ok) { int w = weekday(base + d - 1); ok = 0; for (int i = 0; i < r->days; i++) ok |= r->day[i] == w && (!r->ord[i] || r->ord[i] == (d - 1) / 7 + 1 || r->ord[i] == -((len - d) / 7 + 1)); }
    int at = base + d - 1 - s->first;
    if (ok && at >= 0 && at < 376) s->on[at >> 3] |= (u8)(1 << (at & 7));
  }
}
static void lay_out(const rule *r, int start, int k, span *s)      /* the k-th of its periods */
{
  int y, m, d, step = k * r->every;
  memset(s, 0, sizeof *s);
  day_date(start, &y, &m, &d);
  if (r->freq == DAILY) {
    int day = start + step, ok = 1;
    s->first = day; s->len = 1;
    day_date(day, &y, &m, &d);
    if (r->months && !(r->months >> m & 1)) ok = 0;
    if (r->days) { int in = 0; for (int i = 0; i < r->days; i++) in |= r->day[i] == weekday(day); ok &= in; }
    if (r->monthdays) { int in = 0, len = month_length(y, m); for (int i = 0; i < r->monthdays; i++) in |= r->monthday[i] == d || r->monthday[i] == d - len - 1; ok &= in; }
    s->on[0] = (u8)ok;
    return;
  }
  if (r->freq == WEEKLY) {
    s->first = start - (weekday(start) - r->week + 7) % 7 + step * 7; s->len = 7;
    for (int i = 0; i < 7; i++) {
      int w = weekday(s->first + i), ok = !r->days && w == weekday(start);
      for (int b = 0; b < r->days; b++) ok |= r->day[b] == w;
      if (r->months) { day_date(s->first + i, &y, &m, &d); if (!(r->months >> m & 1)) ok = 0; }
      if (ok) s->on[0] |= (u8)(1 << i);
    }
  } else if (r->freq == MONTHLY) {
    int n = m - 1 + step;
    y += n / 12; m = n % 12 + 1;
    s->first = day_number(y, m, 1); s->len = month_length(y, m);
    if (!r->months || r->months >> m & 1) month_days(r, y, m, d, s);
  } else {
    y += step;
    s->first = day_number(y, 1, 1); s->len = 337 + month_length(y, 2);
    if (r->days && !r->months) {                       /* the 20th Monday of the year */
      for (int i = 0; i < s->len; i++) for (int b = 0; b < r->days; b++)
        if (r->day[b] == weekday(s->first + i) && (!r->ord[b] || r->ord[b] == i / 7 + 1 || r->ord[b] == -((s->len - 1 - i) / 7 + 1))) s->on[i >> 3] |= (u8)(1 << (i & 7));
      if (r->monthdays) for (int i = 0; i < s->len; i++) if (on(s, i)) {
        int my, mm, md, in = 0;
        day_date(s->first + i, &my, &mm, &md);
        for (int b = 0; b < r->monthdays; b++) in |= r->monthday[b] == md || r->monthday[b] == md - month_length(my, mm) - 1;
        if (!in) s->on[i >> 3] &= (u8)~(1 << (i & 7));
      }
    } else for (int i = 1; i < 13; i++) if (r->months ? r->months >> i & 1 : r->monthdays || i == m) month_days(r, y, i, d, s);
  }
  if (r->places) {
    span all = *s;
    int count = 0, n = 0;
    for (int i = 0; i < s->len; i++) count += on(&all, i);
    memset(s->on, 0, sizeof s->on);
    for (int i = 0; i < s->len; i++) if (on(&all, i)) { n++; for (int b = 0; b < r->places; b++) if (r->place[b] == n || r->place[b] == n - count - 1) s->on[i >> 3] |= (u8)(1 << (i & 7)); }
  }
}

/* ---- zones ---- */
static const char *find_zone(job *j, const char *name)
{
  char id[80];
  for (const char *p = j->t; p; p = next(j, p)) if (begins(p, "VTIMEZONE")) {
    const char *v = prop(j, p, "TZID", 0);
    if (!v) continue;
    v = value(v);
    int n = 0;
    while (v[n] && v[n] != '\n' && n < 79) { id[n] = v[n]; n++; }
    id[n] = 0;
    if (str_eq(id, name)) return p;
  }
  return 0;
}
static int read_offset(const char *v) { int neg = *v == '-', h, m; if (*v == '-' || *v == '+') v++; h = digits(v, 2); m = h < 0 ? -1 : digits(v + 2, 2); if (h < 0 || h > 26 || m < 0 || m > 59) return 0; return neg ? -(h * 60 + m) * 60 : (h * 60 + m) * 60; }
static int zone_offset(job *j, const char *zone, int day, int sec)      /* seconds ahead of UTC, for a time on its own clock */
{
  i64 t = (i64)day * 86400 + sec, best = 0, earliest = 0;
  int have = 0, first = 0, r = 0, before = 0, depth = 0, y, m, d;
  day_date(day, &y, &m, &d);
  for (const char *p = zone; (p = next(j, p)); ) {
    if (is(p, "END")) { if (!depth--) break; continue; }
    if (!is(p, "BEGIN")) continue;
    if (!depth++ && (begins(p, "STANDARD") || begins(p, "DAYLIGHT"))) {
      const char *v = prop(j, p, "DTSTART", 0), *o = prop(j, p, "TZOFFSETTO", 0), *f = prop(j, p, "TZOFFSETFROM", 0);
      when w;
      if (!v || !o || !read_time(value(v), &w)) continue;
      int to = read_offset(value(o)), from = f ? read_offset(value(f)) : to;
      i64 start = (i64)w.day * 86400 + w.sec, last = start;
      if (!first || start < earliest) { first = 1; earliest = start; before = from; }
      if (start > t) continue;
      if ((v = prop(j, p, "RRULE", 0))) {
        rule u;
        span s;
        int sy, sm, sd;
        read_rule(value(v), &u);
        day_date(w.day, &sy, &sm, &sd);
        if (u.freq == YEARLY && !u.strange) for (int k = (y - sy) / u.every, n = 0; k >= 0 && n < 3; k--, n++) {
          int found = 0;
          lay_out(&u, w.day, k, &s);
          for (int i = s.len - 1; i >= 0 && !found; i--) if (on(&s, i)) {
            i64 at = (i64)(s.first + i) * 86400 + w.sec;
            if (at <= t && at >= start && (!u.until_at || (u.until_at == AT_UTC ? at - from : at) <= u.until)) { last = at; found = 1; }
          }
          if (found) break;
        }
      }
      for (v = 0; (v = prop(j, p, "RDATE", v)); ) for (const char *e = value(v); ; e++) {
        when x;
        if (read_time(e, &x)) { i64 at = (i64)x.day * 86400 + x.sec; if (at <= t && at > last) last = at; }
        while (*e && *e != ',' && *e != '\n') e++;
        if (*e != ',') break;
      }
      if (!have || last > best) { have = 1; best = last; r = to; }
    }
  }
  return have ? r : first ? before : j->offset * 60;
}
static i64 utc(job *j, const when *w)
{
  i64 t = (i64)w->day * 86400 + w->sec;
  return w->at == AT_UTC ? t : t - (w->at == AT_ZONE ? zone_offset(j, w->zone, w->day, w->sec) : j->offset * 60);
}
static int prop_time(job *j, const char *p, const char *v, when *w)      /* p: the property, for its zone. v: the value, or one of its values */
{
  char zone[80];
  if (!read_time(v, w)) return 0;
  if (w->at == AT_CAR && param(p, "TZID", zone, sizeof zone)) {
    if ((w->zone = find_zone(j, zone))) w->at = AT_ZONE;
    else if (str_eq(zone, "UTC") || str_eq(zone, "GMT") || str_eq(zone, "Etc/UTC")) w->at = AT_UTC;
  }
  return 1;
}
static int duration(const char *p)                     /* P1DT2H30M, in seconds */
{
  int neg = *p == '-', total = 0;
  if (*p == '-' || *p == '+') p++;
  if (up(*p) != 'P') return 0;
  for (p++; (*p >= '0' && *p <= '9') || up(*p) == 'T'; ) {
    if (up(*p) == 'T') { p++; continue; }
    int v = small(&p), u = up(*p);
    if (v > 1000) v = 1000;
    total += v * (u == 'W' ? 604800 : u == 'D' ? 86400 : u == 'H' ? 3600 : u == 'M' ? 60 : 1);
    if (total > 100000000) return 100000000;
    if (*p && *p != '\n') p++;
  }
  return neg ? 0 : total;
}

/* ---- events ---- */
static void words(const char *v, char *out, int cap)   /* a text, without its backslashes */
{
  int n = 0;
  for (; *v && *v != '\n' && n < cap - 1; v++) {
    if (*v == '\\' && v[1] && v[1] != '\n') { v++; out[n++] = up(*v) == 'N' ? ' ' : *v; }
    else out[n++] = *v;
  }
  if (*v && *v != '\n') while (n && ((u8)*v & 0xC0) == 0x80) v--, n--;      /* not in the middle of a letter */
  while (n && out[n - 1] == ' ') n--;
  out[n] = 0;
  utf8_fix(out);
}
static int same_uid(const char *a, const char *b) { while (*a == *b && *a && *a != '\n') a++, b++; return (!*a || *a == '\n') && (!*b || *b == '\n'); }

typedef struct { const char *in, *uid, *start_line; when start; int length, cancelled; } event;
/* 1: this one of a series is taken out, or stands somewhere else in the file with changes */
static int left_out(job *j, const event *e, const when *w, i64 at)
{
  when x;
  for (const char *p = 0; (p = prop(j, e->in, "EXDATE", p)); ) for (const char *v = value(p); ; v++) {
    if (prop_time(j, p, v, &x) && (x.at == AT_DATE ? x.day == w->day : utc(j, &x) == at)) return 1;
    while (*v && *v != ',' && *v != '\n') v++;
    if (*v != ',') break;
  }
  for (const char *p = j->t; p; p = next(j, p)) if (p != e->in && begins(p, "VEVENT")) {
    const char *u = prop(j, p, "UID", 0), *r = prop(j, p, "RECURRENCE-ID", 0);
    if (r && u && e->uid && same_uid(value(u), e->uid) && prop_time(j, r, value(r), &x) && (x.at == AT_DATE ? x.day == w->day : utc(j, &x) == at)) return 1;
  }
  return 0;
}
/* one of its times. 0: it begins after what is asked for */
static int one(job *j, const event *e, const when *w, int series)
{
  static const i64 MOST = 0xFFFFFFFFll;
  if ((i64)(w->day - 2) * 86400 > j->to) return 0;
  if ((i64)(w->day + 3) * 86400 + e->length < j->from) return 1;
  i64 at = utc(j, w), end = at + e->length;
  if (at >= j->to) return 0;
  if ((end > at ? end <= j->from : at < j->from) || at < 0 || end > MOST || e->cancelled || (series && left_out(j, e, w, at)) || j->left <= 0) return 1;
  ics_event g;
  const char *p = prop(j, e->in, "SUMMARY", 0);
  memset(&g, 0, sizeof g);
  if (p) words(value(p), g.name, sizeof g.name);
  if ((p = prop(j, e->in, "LOCATION", 0))) words(value(p), g.place, sizeof g.place);
  g.begin = (u32)at; g.end = (u32)end; g.all_day = w->at == AT_DATE;
  j->got(j->ctx, &g);
  return 1;
}
static void repeat(job *j, const event *e, const char *v)
{
  rule r;
  span s;
  when w = e->start;
  int from_day = (int)((u32)j->from / 86400u) - e->length / 86400 - 2, away = from_day - w.day, k = 0, n = 1;
  read_rule(v, &r);
  one(j, e, &w, 1);                                    /* the first is always one, whatever the rule says */
  if (!r.freq || r.strange) return;
  if (!r.count && away > 0) {                          /* it may have begun years ago */
    k = r.freq == DAILY ? away / r.every : r.freq == WEEKLY ? away / 7 / r.every : r.freq == MONTHLY ? away / 31 / r.every : away / 366 / r.every;
    if (k) k--;
  }
  for (int turns = 0; turns < 40000 && j->left > 0; turns++, k++) {
    lay_out(&r, e->start.day, k, &s);
    j->left -= r.freq == YEARLY ? 400 : 60;
    if (s.first > 84000) return;                       /* the year 2199 */
    for (int i = 0; i < s.len; i++) if (on(&s, i) && s.first + i > e->start.day) {
      if (r.count && ++n > r.count) return;
      w.day = s.first + i;
      if (r.until_at) {
        i64 t = (i64)w.day * 86400 + w.sec;
        if (t > r.until + 2 * 86400) return;
        if (t > r.until - 2 * 86400 && (r.until_at == AT_UTC ? utc(j, &w) : t) > r.until) return;
      }
      if (!one(j, e, &w, 1)) return;
    }
    if ((i64)(s.first - 2) * 86400 > j->to) return;
  }
}

void ics_read(char *t, u32 n, u32 from, u32 to, int offset, void (*got)(void *, const ics_event *), void *ctx)
{
  u32 o = 0;
  for (u32 i = 0; i < n; i++) {                        /* a line that goes on after a line break and a space is one line */
    char c = t[i];
    if (c == '\r') continue;
    if (c == '\n' && i + 1 < n && (t[i + 1] == ' ' || t[i + 1] == '\t')) { i++; continue; }
    t[o++] = c ? c : ' ';
  }
  if (!n) return;
  if (o >= n) o = n - 1;
  t[o] = 0;
  job j = { t, 24000000, offset, from, to, got, ctx };
  for (const char *p = t; p; p = next(&j, p)) {
    if (!begins(p, "VEVENT")) continue;
    event e = { p, 0, 0, { 0, 0, 0, 0 }, 0, 0 };
    const char *v = prop(&j, p, "DTSTART", 0), *x;
    when end;
    if (!v || !prop_time(&j, v, value(v), &e.start)) continue;
    if ((x = prop(&j, p, "UID", 0))) e.uid = value(x);
    if ((x = prop(&j, p, "STATUS", 0))) { x = value(x); e.cancelled = up(x[0]) == 'C' && up(x[1]) == 'A'; }
    if ((x = prop(&j, p, "DTEND", 0)) && prop_time(&j, x, value(x), &end)) {
      i64 l = e.start.at == AT_DATE ? (i64)(end.day - e.start.day) * 86400 : utc(&j, &end) - utc(&j, &e.start);
      e.length = l < 0 ? 0 : l > 100000000 ? 100000000 : (int)l;
    } else if ((x = prop(&j, p, "DURATION", 0))) e.length = duration(value(x));
    if (e.start.at == AT_DATE && e.length < 86400) e.length = 86400;
    if ((x = prop(&j, p, "RRULE", 0)) && !prop(&j, p, "RECURRENCE-ID", 0)) repeat(&j, &e, value(x));
    else one(&j, &e, &e.start, 0);
    for (x = 0; (x = prop(&j, p, "RDATE", x)); ) for (const char *q = value(x); ; q++) {
      when w;
      if (prop_time(&j, x, q, &w) && w.at != AT_NONE) one(&j, &e, &w, 1);
      while (*q && *q != ',' && *q != '\n') q++;
      if (*q != ',') break;
    }
  }
}
