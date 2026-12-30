/* cloud.c - see cloud.h. Tried against Nextcloud 35.0.4 (tests/server.py); what it asks for has been there since 20.
 * One worker thread does it all, but for two that may take long: a file saved to the USB stick, and the app passwords given back by cloud_forget_all. */
#include "cloud.h"
#include "ics.h"
#include "xml.h"

#define COUNT(a) (int)(sizeof(a) / sizeof *(a))
#ifndef APP_VERSION
#define APP_VERSION "0"
#endif

/* ---- settings ---- */
settings g_set = { .check = 1, .thumbs = 1, .slide_secs = 5, .cal_days = 7, .display = 1, .update_check = 1 };
login g_others[OTHERS];
int g_other_count;
static char drive_text[64];                            /* what cloud_driving has put into the user status, "" nothing. Kept, for a car that is switched off on the way */
static char token_for[160];                            /* the address that g_set.token was made for: it goes nowhere else, whatever is typed into g_set.address */
/* the PIN comes first: a file that lost its end has lost the logins, not the lock */
static const struct { const char *name; char *to; int cap; } texts[] = { { "pin", g_set.pin, sizeof g_set.pin }, { "address", g_set.address, sizeof g_set.address }, { "token", g_set.token, sizeof g_set.token },
  { "user", g_set.user, sizeof g_set.user }, { "login", g_set.login, sizeof g_set.login }, { "name", g_set.name, sizeof g_set.name }, { "music", g_set.music, sizeof g_set.music }, { "photos", g_set.photos, sizeof g_set.photos },
  { "skip_update", g_set.skip_update, sizeof g_set.skip_update }, { "driving", drive_text, sizeof drive_text } };
static const struct { const char *name; int *to, from, most; } numbers[] = { { "pin_tries", &g_set.pin_tries, 0, 1000000 }, { "pin_auto", &g_set.pin_auto, 0, 4 }, { "check_certificate", &g_set.check, 0, 1 },
  { "language", &g_set.lang, 0, LANG_COUNT - 1 }, { "sort", &g_set.sort, 0, SORTS - 1 }, { "photo_sort", &g_set.photo_sort, 0, 1 }, { "grid", &g_set.grid, 0, 1 }, { "hidden", &g_set.hidden, 0, 1 }, { "previews", &g_set.thumbs, 0, 1 }, { "slideshow", &g_set.slide_secs, 1, 60 },
  { "shuffle", &g_set.shuffle, 0, 1 }, { "repeat", &g_set.repeat, 0, REPEATS - 1 }, { "calendar_days", &g_set.cal_days, 1, 31 }, { "drive_status", &g_set.drive_status, 0, 1 }, { "display", &g_set.display, 0, 1 },
  { "update_check", &g_set.update_check, 0, 1 }, { "delay", &g_set.delay, -300, 500 }, { "reverse_pause", &g_set.reverse_pause, 0, REVERSES - 1 }, { "quality", &g_set.quality, 0, QUALITIES - 1 } };
static const char THE_END[] = "end=1";

static int cloud_server(server *s, const char *address, int check)      /* the address as typed, or copied from a browser */
{
  static const char *const PAGES[] = { "/index.php", "/remote.php", "/status.php", "/ocs/", "/apps/", "/login" };
  int ok = server_parse(s, address);
  s->check = check;
  for (int i = 0; i < COUNT(PAGES); i++) {
    int at = str_find(s->base, PAGES[i]), n = (int)strlen(PAGES[i]);
    if (at >= 0 && (PAGES[i][n - 1] == '/' || !s->base[at + n] || s->base[at + n] == '/')) s->base[at] = 0;
  }
  return ok;
}
void settings_tell(void)
{
  server s;
  int ok = g_set.address[0] && cloud_server(&s, g_set.address, g_set.check);
  os_log("[settings] server: %s, port %d, signed in %d, others %d, certificate check %d", !ok ? "none" : s.tls ? "https" : "http", ok ? s.port : 0, g_set.token[0] != 0, g_other_count, g_set.check);
  os_log("[settings] language %d, sort %d, grid %d, previews %d, shuffle %d, repeat %d, calendar %d days, status while driving %d", g_set.lang, g_set.sort, g_set.grid, g_set.thumbs, g_set.shuffle, g_set.repeat, g_set.cal_days, g_set.drive_status);
  os_log("[settings] film: delay %d ms, quality %d, pause when reversing %d; PIN %s, locks %d", g_set.delay, g_set.quality, g_set.reverse_pause, g_set.pin[0] ? "set" : "none", g_set.pin_auto);
}
void settings_save(void)
{
  enum { CAP = 6000 };
  int n = 0, ok = 0;
  char *t = os_alloc(CAP);
  os_lock(LOCK_LOGIN);                                 /* the user's thread and the worker both save */
  if (t) {
    for (int i = 0; i < COUNT(texts); i++) n += fmt(t + n, CAP - n, "%s=%s\r\n", texts[i].name, texts[i].to == g_set.address && g_set.token[0] ? token_for : texts[i].to);      /* an address that is only being typed does not take the login with it */
    for (int i = 0; i < COUNT(numbers); i++) n += fmt(t + n, CAP - n, "%s=%d\r\n", numbers[i].name, *numbers[i].to);
    for (int i = 0; i < g_other_count; i++) { login *o = &g_others[i]; n += fmt(t + n, CAP - n, "other=%s\t%s\t%s\t%s\t%s\t%d\r\n", o->address, o->token, o->user, o->login, o->name, o->check); }
    n += fmt(t + n, CAP - n, "%s\r\n", THE_END);
    ok = os_save("settings.txt", t, (u32)n);
    memset(t, 0, CAP);
  }
  os_unlock(LOCK_LOGIN);
  os_free(t);
  if (!ok) os_log("[settings] cannot be saved");
}
static void read_other(login *o, char *v)              /* address, token, user, login, name and check, a tab between them */
{
  char *part[6] = { 0 };
  int n = 0;
  for (part[n++] = v; *v && n < 6; v++) if (*v == '\t') { *v = 0; part[n++] = v + 1; }
  memset(o, 0, sizeof *o);
  if (n < 6) return;
  str_copy(o->address, sizeof o->address, part[0]); str_copy(o->token, sizeof o->token, part[1]); str_copy(o->user, sizeof o->user, part[2]);
  str_copy(o->login, sizeof o->login, part[3]); str_copy(o->name, sizeof o->name, part[4]); o->check = str_int(part[5], 1) != 0;
}
static int whole(const char *t) { int at = 0, n; while ((n = str_find(t + at, THE_END)) >= 0) { at += n; if (!at || t[at - 1] == '\n') return 1; at++; } return 0; }
void settings_load(void)
{
  u32 n = 0;
  char *t = (char *)os_load("settings.txt", &n), *p;
  if (!t || !whole(t)) {                               /* the car was switched off while it was written: the new one lies beside it */
    char *fresh = (char *)os_load("settings.txt.new", &n);
    if (fresh && whole(fresh)) { os_free(t); t = fresh; os_log("[settings] taken from the new file"); } else os_free(fresh);
  }
  p = t;
  while (p && *p) {
    char *v = p, *e;
    while (*v && *v != '=' && *v != '\n') v++;
    for (e = v; *e && *e != '\r' && *e != '\n'; ) e++;
    char end = *e;
    *e = 0;
    if (*v == '=') {
      *v++ = 0;
      for (int i = 0; i < COUNT(texts); i++) if (str_eq(p, texts[i].name)) str_copy(texts[i].to, texts[i].cap, v);
      for (int i = 0; i < COUNT(numbers); i++) if (str_eq(p, numbers[i].name)) { int k = str_int(v, *numbers[i].to); if (k >= numbers[i].from && k <= numbers[i].most) *numbers[i].to = k; }
      if (str_eq(p, "other") && g_other_count < OTHERS) { read_other(&g_others[g_other_count], v); if (g_others[g_other_count].address[0]) g_other_count++; }
    }
    if (!end) break;
    for (p = e + 1; *p == '\n' || *p == '\r'; ) p++;
  }
  os_free(t);
  str_copy(token_for, sizeof token_for, g_set.address);
}

/* ---- asking ---- */
volatile int login_state, login_switching;
char login_url[400], login_text[200], login_server[64];
static volatile int login_gen = 1;                     /* goes up with each change of who uses it, with LOCK_LOGIN */
static volatile int turn;                              /* goes up with every new try to sign in and every cancel: an older one ends */
static volatile int login_stop;                        /* ends what a try to sign in waits for */
static int expired;                                    /* the login_gen whose token the server did not want any more */

typedef struct {                                       /* somebody who asks: the worker, the one who saves, the one who gives passwords back */
  http *h;
  int gen;                                             /* the login it asks for: not sent when that has changed */
  const login *as;                                     /* one that is not (or no more) in g_set, 0: g_set's */
  const char *secret;                                  /* with as: the password, 0: as->token */
  int status;                                          /* of the last answer, -1 none */
  char why[200], said[200];                            /* why: for the user. said: the server's own words */
  char head[3000];                                     /* who we are, and what the question needs besides */
  int saver;                                           /* 1: the save thread's, which has buffers of its own. 0: the worker's */
} net;

static int login_head(char *out, int cap, const char *name, const char *secret)
{
  static const char L[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  int n = fmt(out, cap, "OCS-APIRequest: true\r\n"), a = (int)strlen(name), all = a + 1 + (int)strlen(secret);
  if (!secret[0]) return 1;
  if (n + 21 + (all + 2) / 3 * 4 + 3 > cap) { out[0] = 0; return 0; }
  n += fmt(out + n, cap - n, "Authorization: Basic ");
  for (int i = 0; i < all; i += 3) {
    u32 v = 0;
    for (int k = 0; k < 3; k++) { int at = i + k; v = v << 8 | (at >= all ? 0u : (u8)(at < a ? name[at] : at == a ? ':' : secret[at - a - 1])); }
    out[n++] = L[v >> 18]; out[n++] = L[v >> 12 & 63]; out[n++] = i + 1 < all ? L[v >> 6 & 63] : '='; out[n++] = i + 2 < all ? L[v & 63] : '=';
  }
  fmt(out + n, cap - n, "\r\n");
  return 1;
}
/* with LOCK_LOGIN */
static int own_login(server *s, char *auth, int cap)
{
  int ok = g_set.address[0] && cloud_server(s, g_set.address, g_set.check);
  return login_head(auth, cap, g_set.login, str_eq(g_set.address, token_for) ? g_set.token : "") && ok;
}
int cloud_login(server *s, char *auth, int cap)
{
  os_lock(LOCK_LOGIN);
  int ok = own_login(s, auth, cap);
  os_unlock(LOCK_LOGIN);
  return ok;
}
int cloud_who(void) { return login_gen; }

static int words_for(int status)
{
  return status == 401 ? S_C_SESSION : status == 403 ? S_C_FORBIDDEN : status == 404 || status == 410 ? S_C_GONE : status == 405 || status == 412 ? S_C_EXISTS : status == 400 ? S_C_BAD_NAME : status == 423 ? S_C_LOCKED :
         status == 429 ? S_C_TOO_MANY : status == 503 ? S_C_MAINTENANCE : status == 507 || status == 413 ? S_C_FULL : S_N_STATUS;
}
/* a server behind a proxy may not know that it is reached over https, and gives links with http. One to itself gets the scheme and port that were typed:
 * whoever opens it on a phone would send its secret in the clear */
static void raise_link(char *url, int cap, const server *s)
{
  char rest[400];
  int n = (int)strlen(s->host), k;
  if (!s->tls || str_find(url, "http://") || str_find(url + 7, s->host)) return;
  const char *p = url + 7 + n;
  if (*p == ':') for (p++; *p >= '0' && *p <= '9'; ) p++;
  if ((*p && *p != '/' && *p != '?') || strlen(p) >= sizeof rest) return;
  str_copy(rest, sizeof rest, p);
  k = fmt(url, cap, "https://%s", s->host);
  if (s->port != 443) k += fmt(url + k, cap - k, ":%d", s->port);
  if (k + (int)strlen(rest) >= cap) url[0] = 0; else str_copy(url + k, cap - k, rest);
}
/* the head of an answer: 1 if it is 200 to 299 */
static int ask(net *n, const char *method, const char *path, const char *headers, const char *body)
{
  char *head = n->head;
  server s;
  int ok, k;
  n->status = -1; n->why[0] = n->said[0] = 0;
  os_lock(LOCK_LOGIN);
  int state = login_state;
  if (n->as) { ok = cloud_server(&s, n->as->address, n->as->check); ok = login_head(head, 640, n->as->login, n->secret ? n->secret : n->as->token) && ok; }
  else ok = n->gen == login_gen && own_login(&s, head, 640);
  os_unlock(LOCK_LOGIN);
  if (!ok) { str_copy(n->why, sizeof n->why, T(S_C_SESSION)); return 0; }
  k = (int)strlen(head);
  if (k + (int)strlen(headers) >= (int)sizeof n->head) return 0;
  str_copy(head + k, (int)sizeof n->head - k, headers);
  n->status = http_ask(n->h, &s, method, path, head, body);
  memset(head, 0, sizeof n->head);
  if (n->status >= 200 && n->status < 300) return 1;
  if (n->status < 0) str_copy(n->why, sizeof n->why, http_error(n->h));
  else fmt(n->why, sizeof n->why, T(words_for(n->status)), n->status);
  if (n->status == 401 && !n->as && state == LOGIN_IN && (str_starts(path, "/ocs/") || str_starts(path, "/remote.php/"))) {
    os_lock(LOCK_LOGIN);
    if (n->gen == login_gen && login_state == LOGIN_IN) { expired = login_gen; str_copy(login_text, sizeof login_text, T(S_C_SESSION)); login_state = LOGIN_FAILED; os_log("[login] the server does not know the app password any more"); }
    os_unlock(LOCK_LOGIN);
  }
  return 0;
}
/* the whole answer, ended with a 0; os_free it. 0: n->why. most: more is an error */
static u8 *ask_all(net *n, const char *method, const char *path, const char *headers, const char *body, u32 most)
{
  u32 size;
  int ok = ask(n, method, path, headers, body);
  if (n->status < 0) return 0;
  u8 *t = http_rest(n->h, ok ? most : 65536, &size);
  if (!t && ok) str_copy(n->why, sizeof n->why, http_error(n->h));
  if (ok) return t;
  if (t) {                                             /* why, in the server's own words, if it is OCS */
    json_str(json_key(json_key(json_key(json((char *)t, size), "ocs"), "meta"), "message"), n->said, sizeof n->said);
    os_free(t);
  }
  return 0;
}
static int ask_only(net *n, const char *method, const char *path, const char *headers, const char *body)      /* where only the status matters */
{
  u8 *t = ask_all(n, method, path, headers, body, 1u << 20);
  int ok = n->status >= 200 && n->status < 300;
  os_free(t);
  return ok;
}
static jv ocs(const u8 *t) { return json_key(json_key(json((const char *)t, (u32)strlen((const char *)t)), "ocs"), "data"); }

/* ---- paths ---- */
/* s goes on at out[n], all but a few signs as %xx. The new n, -1: no room (and it stays -1) */
static int put_path(char *out, int cap, int n, const char *s, int slash)
{
  for (; *s && n >= 0; s++) {
    u8 c = (u8)*s;
    if (n + 4 > cap) return -1;
    if ((c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') || c == '-' || c == '_' || c == '.' || c == '~' || (c == '/' && slash)) out[n++] = (char)c;
    else n += fmt(out + n, cap - n, "%%%02x", (u32)c);
  }
  if (n >= 0) out[n] = 0;
  return n;
}
static int put_text(char *out, int cap, int n, const char *s)      /* a text into XML */
{
  for (; *s && n >= 0; s++) {
    if (n + 6 > cap) return -1;
    if (*s == '&' || *s == '<' || *s == '>') n += fmt(out + n, cap - n, "&%s;", *s == '&' ? "amp" : *s == '<' ? "lt" : "gt"); else out[n++] = *s;
  }
  if (n >= 0) out[n] = 0;
  return n;
}
static int put(char *out, int cap, int n, const char *s) { int k = (int)strlen(s); if (n < 0 || n + k >= cap) return -1; memcpy(out + n, s, (u32)k + 1); return n + k; }
/* only a path below the user's own files: from the root, no "." or "..", no empty part, no control letters. "/" is one */
static int path_ok(const char *p)
{
  if (p[0] != '/' || strlen(p) >= sizeof ((item *)0)->path) return 0;
  if (!p[1]) return 1;
  for (const char *q = p; *q; q++) {
    if ((u8)*q < 32 || *q == 127) return 0;
    if (*q != '/') continue;
    if (!q[1] || q[1] == '/') return 0;
    if (q[1] == '.' && (!q[2] || q[2] == '/' || (q[2] == '.' && (!q[3] || q[3] == '/')))) return 0;
  }
  for (const char *q = p; ; ) { int c = utf8_next(&q); if (c < 0) return 0; if (!c) return 1; }
}
static int dav_path(char *out, int cap, const char *user, const char *path)
{
  if (!path_ok(path) || !user[0]) return 0;
  return put_path(out, cap, put_path(out, cap, put(out, cap, 0, "/remote.php/dav/files/"), user, 0), path, 1) > 0;
}
static int mine(const item *i) { return !i->who || i->who == login_gen; }
int cloud_file_path(char *out, int cap, const item *i)
{
  char user[80];
  out[0] = 0;
  os_lock(LOCK_LOGIN); str_copy(user, sizeof user, g_set.user); int ok = mine(i); os_unlock(LOCK_LOGIN);
  if (!ok || i->kind == K_EVENT || i->kind == K_NOTICE || !dav_path(out, cap, user, i->path)) { out[0] = 0; return 0; }
  return 1;
}
int cloud_preview_path(char *out, int cap, const item *i, int w, int h, int crop)
{
  char tag[3 * 48];
  if (cap > 0) out[0] = 0;
  if (!i->id || !i->preview || !mine(i) || put_path(tag, sizeof tag, 0, i->etag, 0) < 0) return 0;      /* a: the whole picture. The etag makes it another address when the file changes */
  if (fmt(out, cap, "/index.php/core/preview?fileId=%u&x=%d&y=%d&a=%d&forceIcon=0&c=%s", i->id, w, h, !crop, tag) < cap - 1) return 1;
  out[0] = 0;
  return 0;
}
static volatile int vod, vod_gen;                      /* what is known about the transcoder, of which login */
int cloud_transcoder(void) { return vod && vod_gen == login_gen; }
int cloud_transcode_path(char *out, int cap, const item *i, const char *client, const char *profile)
{
  int n = 0;
  if (cap > 0) out[0] = 0;
  while ((client[n] >= '0' && client[n] <= '9') || ((client[n] | 32) >= 'a' && (client[n] | 32) <= 'f')) n++;
  if (client[n] || n < 8 || n > 128 || i->kind != K_VIDEO || !i->id || !mine(i)) return 0;
  for (const char *p = profile; *p; p++) if (!((*p >= '0' && *p <= '9') || ((*p | 32) >= 'a' && (*p | 32) <= 'z') || str_find("-_.?=&,%", (char[2]) { *p, 0 }) >= 0)) return 0;      /* it comes from a list that the server made */
  if (fmt(out, cap, "/index.php/apps/memories/api/video/transcode/%s/%u/%s", client, i->id, profile[0] ? profile : "index.m3u8") < cap - 1) return 1;
  out[0] = 0;
  return 0;
}

/* ---- texts to show ---- */
static const char *word_at(int id, int which, char *out, int cap)      /* one of the words in a text */
{
  const char *p = T(id);
  int n = 0;
  while (which-- > 0) { while (*p && *p != ' ') p++; while (*p == ' ') p++; }
  while (p[n] && p[n] != ' ' && n < cap - 1) { out[n] = p[n]; n++; }
  out[n] = 0;
  return out;
}
static u32 now_utc(void) { u32 days, secs; os_date(&days, &secs); return days < 719528 ? 0 : (days - 719528) * 86400u + secs; }
static u32 local(u32 t) { int o = os_offset() * 60; return o < 0 && t < (u32)-o ? 0 : t + (u32)o; }
static int day_text(char *out, int cap, u32 at, int week)      /* "Today", "Tue 3 Mar", "3 Mar 2024". at: on the car's clock. week: with the day of the week */
{
  int day = (int)(at / 86400), today = (int)(local(now_utc()) / 86400), y, m, d, this_year, n = 0;
  char w[16];
  if (day == today) return fmt(out, cap, "%s", T(S_C_TODAY));
  if (day == today + 1) return fmt(out, cap, "%s", T(S_C_TOMORROW));
  if (day == today - 1) return fmt(out, cap, "%s", T(S_C_YESTERDAY));
  day_date(today, &this_year, &m, &d);
  day_date(day, &y, &m, &d);
  if (week) n = fmt(out, cap, "%s ", word_at(S_C_DAYS, (day + 4) % 7, w, sizeof w));
  n += fmt(out + n, cap - n, T(S_C_DATE), d, word_at(S_C_MONTHS, m - 1, w, sizeof w));
  if (y != this_year) n += fmt(out + n, cap - n, " %d", y);
  return n;
}
static int clock_text(char *out, int cap, u32 at) { return fmt(out, cap, "%02d:%02d", at / 3600 % 24, at / 60 % 60); }
static int size_text(char *out, int cap, u32 low, u32 high)
{
  char unit[8];
  u32 kb = high << 22 | low >> 10;
  int u = 0;
  if (high >> 10) kb = 0xFFFFFFFFu;
  if (!high && low && !kb) kb = 1;
  while (kb >= 1024 * 1024 && u < 1) { kb >>= 10; u++; }
  if (kb < 1024) return fmt(out, cap, "%u %s", kb, word_at(S_C_UNITS, u, unit, sizeof unit));
  word_at(S_C_UNITS, u + 1, unit, sizeof unit);
  if (kb >= 100 * 1024) return fmt(out, cap, "%u %s", kb >> 10, unit);
  return fmt(out, cap, "%u%s%u %s", kb >> 10, T(S_C_COMMA), (kb & 1023) * 10 >> 10, unit);
}
static void file_sub(item *i)
{
  int n = size_text(i->sub, sizeof i->sub, i->size, i->size_high);
  if (!i->time) return;
  u32 at = local(i->time);
  n += fmt(i->sub + n, (int)sizeof i->sub - n, ", ");
  n += day_text(i->sub + n, (int)sizeof i->sub - n, at, 0);
  if (at / 86400 == local(now_utc()) / 86400) { n += fmt(i->sub + n, (int)sizeof i->sub - n, " "); clock_text(i->sub + n, (int)sizeof i->sub - n, at); }
}
static void event_sub(item *i, const char *place)
{
  char *s = i->sub;
  int cap = sizeof i->sub, n;
  u32 a = local(i->time), b = local(i->end);
  if (i->all_day && b > a) b -= 86400;                 /* it ends when the next day begins */
  n = day_text(s, cap, a, 1);
  if (i->all_day && a / 86400 != b / 86400) { n += fmt(s + n, cap - n, " - "); n += day_text(s + n, cap - n, b, 1); }
  else if (i->all_day) n += fmt(s + n, cap - n, ", %s", T(S_C_ALL_DAY));
  else {
    n += fmt(s + n, cap - n, " "); n += clock_text(s + n, cap - n, a);
    if (b > a) {
      n += fmt(s + n, cap - n, "-");
      if (a / 86400 != b / 86400 && b - a > 12 * 3600) { n += day_text(s + n, cap - n, b, 1); n += fmt(s + n, cap - n, " "); }
      n += clock_text(s + n, cap - n, b);
    }
  }
  if (place[0] && n < cap - 6) { n += fmt(s + n, cap - n, ", "); str_copy(s + n, cap - n, place); }
}

/* ---- the order of things ---- */
static int plain_letter(const char **s)                /* small, and without what is above or below it: names sort as people look for them */
{
  static const char RUNS[] = "a7c1e4i4d1n1o5*1o1u4y1t1s1" "a7c1e4i4d1n1o5*1o1u4y1t1y1" "a6c8d4e9e1g8h4i9i3j2k3l9l1n9o8r6s8t6u9u3w2y3z6s1";      /* from U+00C0 to U+017F */
  int c = utf8_next(s);
  if (c >= 'A' && c <= 'Z') return c + 32;
  if (c == 0x218 || c == 0x219) return 's';
  if (c == 0x21A || c == 0x21B) return 't';
  if (c < 0xC0 || c > 0x17F) return c;
  for (int i = 0, at = 0xC0; RUNS[i]; i += 2) if (c < (at += RUNS[i + 1] - '0')) return RUNS[i];
  return c;
}
static int by_name(const char *a, const char *b)       /* "file 9" before "file 10", a folder before what begins with its name */
{
  for (;;) {
    if (*a >= '0' && *a <= '9' && *b >= '0' && *b <= '9') {
      int n = 0, m = 0;
      while (*a == '0') a++;
      while (*b == '0') b++;
      while (a[n] >= '0' && a[n] <= '9') n++;
      while (b[m] >= '0' && b[m] <= '9') m++;
      if (n != m) return n - m;
      for (; n; n--, a++, b++) if (*a != *b) return *a - *b;
      continue;
    }
    int x = plain_letter(&a), y = plain_letter(&b);
    if (x == '/') x = 1;
    if (y == '/') y = 1;
    if (x != y || !x) return x - y;
  }
}
enum { BY_FOLDER = SORTS, BY_TIME };                   /* besides SORT_: the whole path, for music; the earliest first, for events */
static int order(int how, const item *a, const item *b)
{
  int r = 0;
  if (how < SORTS && (a->kind == K_FOLDER) != (b->kind == K_FOLDER)) return a->kind == K_FOLDER ? -1 : 1;
  if (how == SORT_NEWEST && a->time != b->time) return a->time > b->time ? -1 : 1;
  if (how == BY_TIME && a->time != b->time) return a->time < b->time ? -1 : 1;
  if (how == SORT_SIZE && (a->size_high != b->size_high || a->size != b->size)) return a->size_high != b->size_high ? a->size_high > b->size_high ? -1 : 1 : a->size > b->size ? -1 : 1;
  r = how == BY_FOLDER ? by_name(a->path, b->path) : by_name(a->name, b->name);
  for (const char *p = a->path, *q = b->path; !r && (*p || *q); p++, q++) r = (u8)*p - (u8)*q;      /* two are never equal, or a part would lose one */
  return r ? r : a->id < b->id ? -1 : a->id > b->id;
}

/* what an answer brings. Of any number of things it holds only the first `keep` in their order that come after `after`: a folder of 50000 files costs time, not memory */
typedef struct { item *a; int n, cap, keep, how, seen, full, failed; const item *after; } bag;
static int bag_sort(bag *b)
{
  if (b->n < 2) return 1;
  int n = b->n, *at = os_alloc((size_t)n * sizeof *at);
  static item one;                                     /* the worker's */
  if (!at) return 0;
  for (int i = 0; i < n; i++) at[i] = i;
#define MORE(x, y) (order(b->how, &b->a[at[x]], &b->a[at[y]]) > 0)
#define SWAP(x, y) do { int t = at[x]; at[x] = at[y]; at[y] = t; } while (0)
  for (int top = n / 2 - 1, end = n; end > 1; ) {      /* heap sort: no worst case, no recursion */
    int i;
    if (top >= 0) i = top--; else { end--; SWAP(0, end); i = 0; }
    for (int c; (c = 2 * i + 1) < end; i = c) { if (c + 1 < end && MORE(c + 1, c)) c++; if (!MORE(c, i)) break; SWAP(c, i); }
  }
#undef MORE
#undef SWAP
  for (int i = 0; i < n; i++) {                        /* each to its place, along the circles they make */
    if (at[i] == i) continue;
    int k = i;
    one = b->a[i];
    while (at[k] != i) { b->a[k] = b->a[at[k]]; int next = at[k]; at[k] = k; k = next; }
    b->a[k] = one; at[k] = k;
  }
  os_free(at);
  return 1;
}
static int bag_put(bag *b, const item *i)              /* 0: no memory */
{
  b->seen++;
  if (b->after && order(b->how, i, b->after) <= 0) return 1;
  if (b->full && order(b->how, i, &b->a[b->keep - 1]) >= 0) return 1;
  if (b->n == b->cap) {
    if (b->cap < 2 * b->keep) {
      int cap = b->cap ? b->cap * 2 : 64;
      if (cap > 2 * b->keep) cap = 2 * b->keep;
      item *a = os_alloc((size_t)cap * sizeof *a);
      if (!a) { b->failed = 1; return 0; }
      if (b->n) memcpy(a, b->a, (size_t)b->n * sizeof *a);
      os_free(b->a); b->a = a; b->cap = cap;
    } else { if (!bag_sort(b)) { b->failed = 1; return 0; } b->n = b->keep; b->full = 1; }
  }
  b->a[b->n++] = *i;
  return 1;
}
static int bag_done(bag *b) { if (b->failed || !bag_sort(b)) return 0; if (b->n > b->keep) b->n = b->keep; return 1; }

/* ---- rows ---- */
static row *new_row(page *p, int title, int shape)     /* 0: the page is full */
{
  if (p->rows >= ROWS) return 0;
  row *r = &p->r[p->rows];
  memset(r, 0, sizeof *r);
  r->title = title; r->shape = shape;
  return r;
}
static int add_items(row *r, const item *a, int n, int total)      /* they go to the end of it; the UI may be drawing those before */
{
  if (r->count + n > r->cap) {
    int cap = r->count + n + (total > r->count + n ? n : 0);
    item *grown = os_alloc((size_t)cap * sizeof *grown), *old = r->items;
    if (!grown) return 0;
    if (r->count) memcpy(grown, old, (size_t)r->count * sizeof *grown);
    os_lock(LOCK_UI); r->items = grown; r->cap = cap; os_unlock(LOCK_UI);
    os_free(old);
  }
  if (n) memcpy(r->items + r->count, a, (size_t)n * sizeof *a);
  os_lock(LOCK_UI); r->count += n; r->total = total > r->count ? total : r->count; os_unlock(LOCK_UI);
  return 1;
}
/* all of a bag as a row of the page, if there is something in it */
static int bag_row(net *n, page *p, bag *b, int title, int shape)
{
  row *r = new_row(p, title, shape);
  int ok = r && bag_done(b);
  if (ok && b->n) { ok = add_items(r, b->a, b->n, b->seen > b->keep ? b->seen : b->n); if (ok) p->rows++; }
  if (!ok) str_copy(n->why, sizeof n->why, T(S_C_MEMORY));
  os_free(b->a); b->a = 0;
  return ok;
}
void page_free(page *p) { if (!p) return; for (int i = 0; i < ROWS; i++) os_free(p->r[i].items); os_free(p->text); os_free(p); }

/* ---- WebDAV ---- */
#define PROPS "<d:resourcetype/><d:getlastmodified/><d:getetag/><d:getcontenttype/><d:getcontentlength/><oc:fileid/><oc:size/><oc:favorite/><oc:permissions/><oc:share-types/><nc:has-preview/>"
#define SPACES " xmlns:d=\"DAV:\" xmlns:oc=\"http://owncloud.org/ns\" xmlns:nc=\"http://nextcloud.org/ns\""
#define IS_XML "Content-Type: application/xml; charset=utf-8\r\n"

static int from_http(void *ctx, char *p, int cap)
{
  net *n = ctx;
  return http_read(n->h, (u8 *)p, (u32)cap, 30000);
}
/* the path of a file in the server's answer: below this user's files and nowhere else. 0: not one */
static int read_href(const char *href, const char *user, char *path, int cap)
{
  static const char ROOT[] = "/remote.php/dav/files/";
  int at = str_find(href, ROOT), n = 0, u = 0;
  if (at < 0 || !user[0]) return 0;
  for (const char *p = href + at + sizeof ROOT - 1; *p; p++) {
    int c = (u8)*p;
    if (c == '%') {
      int v = 0;
      for (int i = 0; i < 2; i++) { int d = *++p | 32; d = d >= '0' && d <= '9' ? d - '0' : d >= 'a' && d <= 'f' ? d - 'a' + 10 : -1; if (d < 0) return 0; v = v * 16 + d; }
      if (!(c = v)) return 0;
    }
    if (user[u]) { if (user[u++] != (char)c) return 0; continue; }      /* the user's name comes first, then all is path */
    if (!n && c != '/') return 0;
    if (n >= cap - 1) return 0;
    path[n++] = (char)c;
  }
  if (user[u]) return 0;
  if (!n) path[n++] = '/';
  if (n > 1 && path[n - 1] == '/') n--;                /* a folder */
  path[n] = 0;
  return path_ok(path);
}
static u32 read_date(const char *t)                    /* Wed, 30 Dec 2026 10:00:00 GMT */
{
  static const char M[] = "janfebmaraprmayjunjulaugsepoctnovdec";
  char m[4];
  int d, y, at = str_find(t, ", ");
  if (at < 0 || strlen(t + at) < 22) return 0;
  t += at + 2;
  d = str_int(t, 0); str_copy(m, sizeof m, t + 3); y = str_int(t + 7, 0); at = str_find(M, m);
  if (d < 1 || d > 31 || y < 1970 || y > 2105 || at < 0 || at % 3 || strlen(m) < 3) return 0;
  return (u32)day_number(y, at / 3 + 1, d) * 86400u + (u32)(str_int(t + 12, 0) % 24) * 3600u + (u32)(str_int(t + 15, 0) % 60) * 60u + (u32)(str_int(t + 18, 0) % 60);
}
static int ends(const char *s, const char *with) { int a = (int)strlen(s), b = (int)strlen(with); return a > b && str_find(s + a - b, with) == 0; }
static void read_kind(item *i, const char *type)
{
  static const char *const TEXTS[] = { ".txt", ".md", ".csv", ".log", ".json", ".xml", ".yml", ".yaml", ".ini", ".conf", ".gpx", ".srt" };
  const char *s = i->name;
  if (!str_find(type, "image/")) i->kind = K_IMAGE;
  else if (!str_find(type, "video/")) { i->kind = K_VIDEO; i->playable = ends(s, ".mp4") || ends(s, ".m4v") || ends(s, ".mov") ? 1 : 2; }
  else if (!str_find(type, "audio/") && str_find(type, "mpegurl") < 0 && str_find(type, "scpls") < 0) { i->kind = K_SONG; i->playable = ends(s, ".mp3") || ends(s, ".flac") || ends(s, ".wav") || ends(s, ".m4a"); }
  else if (!str_find(type, "text/")) i->kind = K_TEXT;
  else if (str_find(type, "pdf") >= 0 || str_find(type, "officedocument") >= 0 || str_find(type, "opendocument") >= 0 || str_find(type, "msword") >= 0 || str_find(type, "ms-excel") >= 0 || str_find(type, "ms-powerpoint") >= 0) i->kind = K_DOC;
  else { i->kind = K_OTHER; for (int k = 0; k < COUNT(TEXTS); k++) if (ends(s, TEXTS[k])) i->kind = K_TEXT; }
}
static int is_hidden(const char *path) { for (; *path; path++) if (path[0] == '/' && path[1] == '.') return 1; return 0; }

typedef struct { char href[1300], text[1300], type[100], rights[20]; item now; xml x; } reader;
/* the files in a multistatus, as they come. 0: n->why */
static int read_files(net *n, const char *user, int (*got)(void *, item *), void *ctx)
{
  static reader *readers[2];                           /* the worker's, and the save thread's */
  reader *r = readers[n->saver];
  int e, len = 0, folder = 0, ok = 1, inside = 0, leaf = 0, lost = 0;
  u64 length = 0, size = 0;
  if (!r && !(r = readers[n->saver] = os_alloc(sizeof *r))) { str_copy(n->why, sizeof n->why, T(S_C_MEMORY)); return 0; }
  item *i = &r->now;
  xml_start(&r->x, from_http, n);
  while (ok && (e = xml_next(&r->x)) > XML_END) {
    const char *name = r->x.name;
    if (e == XML_TEXT) { for (int k = 0; k < r->x.n; k++) { if (len < (int)sizeof r->text - 1) r->text[len++] = r->x.text[k]; else lost |= r->x.depth == 3; } continue; }
    if (e == XML_OPEN) {
      len = 0; leaf = 1;
      if (r->x.ns == NS_DAV && str_eq(name, "response")) { memset(i, 0, sizeof *i); r->href[0] = r->type[0] = r->rights[0] = 0; folder = lost = 0; length = size = 0; inside = 1; }
      if (inside && r->x.ns == NS_DAV && str_eq(name, "collection")) folder = 1;
      if (inside && r->x.ns == NS_OC && str_eq(name, "share-type")) i->shared = 1;
      continue;
    }
    r->text[len] = 0; len = 0;
    if (!inside) continue;
    if (leaf && r->text[0]) {                          /* what the server does not know stands there empty, in a propstat of its own */
      char *t = r->text;
      if (r->x.ns == NS_DAV) {
        if (str_eq(name, "href") && !r->href[0]) str_copy(r->href, sizeof r->href, t);
        else if (str_eq(name, "getlastmodified")) i->time = read_date(t);
        else if (str_eq(name, "getcontenttype")) str_copy(r->type, sizeof r->type, t);
        else if (str_eq(name, "getcontentlength")) length = str_big(t);
        else if (str_eq(name, "getetag")) { int k = 0; for (; *t; t++) if (*t != '"' && k < (int)sizeof i->etag - 1) i->etag[k++] = *t; i->etag[k] = 0; utf8_fix(i->etag); }
      } else if (r->x.ns == NS_OC) {
        if (str_eq(name, "fileid")) i->id = (u32)str_big(t);
        else if (str_eq(name, "size")) size = str_big(t);
        else if (str_eq(name, "favorite")) i->fav = t[0] == '1';
        else if (str_eq(name, "permissions")) str_copy(r->rights, sizeof r->rights, t);
      } else if (r->x.ns == NS_NC && str_eq(name, "has-preview")) i->preview = str_eq(t, "true") || str_eq(t, "1");
    }
    leaf = 0;
    if (r->x.ns != NS_DAV || !str_eq(name, "response")) continue;
    inside = 0;
    if (lost || !read_href(r->href, user, i->path, sizeof i->path)) { os_log("[cloud] an entry with a path that cannot be used is left out"); continue; }
    const char *s = i->path;
    for (const char *p = s; *p; p++) if (*p == '/' && p[1]) s = p + 1;
    str_copy(i->name, sizeof i->name, i->path[1] ? s : "/");
    if (folder) i->kind = K_FOLDER; else { read_kind(i, r->type); size = length; }
    i->size = (u32)size; i->size_high = (u32)(size >> 32);
    for (const char *p = r->rights; *p; p++) {
      if (*p == 'D') i->can_delete = 1;
      if (*p == 'R') i->can_share = 1;
      if (*p == 'S') i->shared = 1;
      if (*p == 'N' || *p == 'V') i->can_rename = 1;
      if (folder ? *p == 'C' || *p == 'K' : *p == 'W') i->can_write = 1;
    }
    i->who = n->gen;
    file_sub(i);
    ok = got(ctx, i);
  }
  if (ok && e == XML_END) { http_done(n->h); return 1; }
  http_close(n->h);
  str_copy(n->why, sizeof n->why, !ok ? T(S_C_MEMORY) : r->x.at == r->x.have ? T(S_N_LOST) : T(S_C_BAD_ANSWER));
  return 0;
}
static int is_multi(net *n) { if (n->status == 207) return 1; http_close(n->h); str_copy(n->why, sizeof n->why, T(S_C_BAD_ANSWER)); return 0; }
static void own_user(net *n, char *user, int cap) { os_lock(LOCK_LOGIN); str_copy(user, cap, n->gen == login_gen ? g_set.user : ""); os_unlock(LOCK_LOGIN); }

typedef struct { bag *b; page *about; const char *skip; int types, limit, got; const char *find; } take;      /* skip: the folder that was asked for, which is in its own list. got: before anything is left out */
static int take_file(void *ctx, item *i)
{
  take *t = ctx;
  t->got++;
  if (t->skip && str_eq(i->path, t->skip)) {
    if (t->about) { item *a = &t->about->about; os_lock(LOCK_UI); char name[160]; str_copy(name, sizeof name, a->name); *a = *i; if (name[0]) str_copy(a->name, sizeof a->name, name); os_unlock(LOCK_UI); }
    return 1;
  }
  if (!g_set.hidden && is_hidden(i->path)) return 1;
  if (t->types && i->kind != t->types) return 1;
  if (t->find && str_find(i->name, t->find) < 0) return 1;
  return bag_put(t->b, i);
}
static int list_with(net *n, const char *path, int (*got)(void *, item *), void *ctx)
{
  static char ats[2][1500];                            /* as the readers */
  char *at = ats[n->saver];
  char user[80];
  own_user(n, user, sizeof user);
  n->why[0] = 0;
  if (!dav_path(at, sizeof ats[0], user, path)) { str_copy(n->why, sizeof n->why, T(S_C_GONE)); return 0; }
  return ask(n, "PROPFIND", at, "Depth: 1\r\n" IS_XML, "<?xml version=\"1.0\"?><d:propfind" SPACES "><d:prop>" PROPS "</d:prop></d:propfind>") ? is_multi(n) && read_files(n, user, got, ctx) : (http_close(n->h), 0);
}
static int list_folder(net *n, const char *path, take *t) { t->skip = path; return list_with(n, path, take_file, t); }
static int list_faves(net *n, take *t)
{
  char at[300], user[80];
  own_user(n, user, sizeof user);
  if (!dav_path(at, sizeof at, user, "/")) return 0;
  return ask(n, "REPORT", at, IS_XML, "<?xml version=\"1.0\"?><oc:filter-files" SPACES "><d:prop>" PROPS "</d:prop><oc:filter-rules><oc:favorite>1</oc:favorite></oc:filter-rules></oc:filter-files>") ? is_multi(n) && read_files(n, user, take_file, t) : (http_close(n->h), 0);
}
static int put_time(char *q, int cap, int k, const char *how, u32 t)      /* <d:gte> or <d:lt>, and the time as ISO 8601 */
{
  int y, m, d;
  char v[40];
  day_date((int)(t / 86400), &y, &m, &d);
  fmt(v, sizeof v, "%04d-%02d-%02dT%02d:%02d:%02d+00:00", y, m, d, t / 3600 % 24, t / 60 % 60, t % 60);
  k = put(q, cap, k, "<d:"); k = put(q, cap, k, how); k = put(q, cap, k, "><d:prop><d:getlastmodified/></d:prop><d:literal>"); k = put(q, cap, k, v); k = put(q, cap, k, "</d:literal></d:"); k = put(q, cap, k, how);
  return put(q, cap, k, ">");
}
static u32 since_, until_;                             /* for the next search, the worker's: files changed from the one on and before the other. 0, 0: any time */
/* like: a property and what it has to be like, 0 for any file. order: a property, newest: the greatest first */
static int search(net *n, const char *below, const char *prop, const char *like, const char *before, const char *after, const char *by, int newest, int from, int most, take *t)
{
  static char q[4000];                                 /* the worker's */
  char user[80];
  int k, cap = sizeof q;
  own_user(n, user, sizeof user);
  if (!user[0] || !path_ok(below[0] ? below : "/")) { str_copy(n->why, sizeof n->why, T(S_C_GONE)); return 0; }
  k = put(q, cap, 0, "<?xml version=\"1.0\"?><d:searchrequest" SPACES "><d:basicsearch><d:select><d:prop>" PROPS "</d:prop></d:select><d:from><d:scope><d:href>/files/");
  k = put_text(q, cap, k, user);                       /* as it is: the server does not decode a path without a host */
  k = put_text(q, cap, k, below[0] && below[1] ? below : "");
  k = put(q, cap, k, "</d:href><d:depth>infinity</d:depth></d:scope></d:from><d:where>");
  u32 since = since_, until = until_;
  since_ = until_ = 0;
  if (until) k = put(q, cap, k, "<d:and>");
  if (prop) { k = put(q, cap, k, "<d:like><d:prop><"); k = put(q, cap, k, prop); k = put(q, cap, k, "/></d:prop><d:literal>"); k = put(q, cap, k, before); k = put_text(q, cap, k, like); k = put(q, cap, k, after); k = put(q, cap, k, "</d:literal></d:like>"); }
  else k = put(q, cap, k, "<d:not><d:is-collection/></d:not>");
  if (until) { k = put_time(q, cap, k, "gte", since); k = put_time(q, cap, k, "lt", until); k = put(q, cap, k, "</d:and>"); }
  k = put(q, cap, k, "</d:where><d:orderby><d:order><d:prop><"); k = put(q, cap, k, by); k = put(q, cap, k, newest ? "/></d:prop><d:descending/></d:order>" : "/></d:prop><d:ascending/></d:order>");
  k = put(q, cap, k, !str_eq(by, "d:displayname") ? "<d:order><d:prop><d:displayname/></d:prop><d:ascending/></d:order></d:orderby>" : "<d:order><d:prop><oc:size/></d:prop><d:ascending/></d:order></d:orderby>");      /* what is equal must not change places between two parts */
  if (k < 0 || k > cap - 200) { str_copy(n->why, sizeof n->why, T(S_C_BAD_NAME)); return 0; }
  fmt(q + k, cap - k, "<d:limit><d:nresults>%d</d:nresults><s:firstresult xmlns:s=\"https://github.com/icewind1991/SearchDAV/ns\">%d</s:firstresult></d:limit></d:basicsearch></d:searchrequest>", most, from);
  t->got = 0;
  return ask(n, "SEARCH", "/remote.php/dav/", IS_XML, q) ? is_multi(n) && read_files(n, user, take_file, t) : (http_close(n->h), 0);
}

/* ---- the calendar ---- */
#define EVENTS_MOST 500
typedef struct { bag *b; int gen; } events;
static void take_event(void *ctx, const ics_event *e)
{
  events *v = ctx;
  static item i;                                       /* the worker's */
  memset(&i, 0, sizeof i);
  i.kind = K_EVENT; i.time = e->begin; i.end = e->end; i.all_day = e->all_day; i.who = v->gen;
  i.id = (u32)v->b->seen + 1;
  str_copy(i.name, sizeof i.name, e->name[0] ? e->name : T(S_C_UNTITLED));
  event_sub(&i, e->place);
  bag_put(v->b, &i);
}
static int stamp(char *out, int cap, u32 t) { int y, m, d; day_date((int)(t / 86400), &y, &m, &d); return fmt(out, cap, "%04d%02d%02dT%02d%02d%02dZ", y, m, d, t / 3600 % 24, t / 60 % 60, t % 60); }
/* one calendar. 0: n->why */
static int read_calendar(net *n, const char *path, u32 from, u32 to, int expand, bag *b)
{
  enum { MOST = 256 * 1024 };
  static char *text;                                   /* the worker's: one event with all its times */
  static xml *x;
  char q[900], a[20], z[20];
  int e, len = 0, in = 0, files = 0;
  events v = { b, n->gen };
  if ((!text && !(text = os_alloc(MOST))) || (!x && !(x = os_alloc(sizeof *x)))) { str_copy(n->why, sizeof n->why, T(S_C_MEMORY)); return 0; }
  stamp(a, sizeof a, from); stamp(z, sizeof z, to);
  int k = fmt(q, sizeof q, "<?xml version=\"1.0\"?><c:calendar-query xmlns:d=\"DAV:\" xmlns:c=\"urn:ietf:params:xml:ns:caldav\"><d:prop><c:calendar-data>");
  if (expand) k += fmt(q + k, (int)sizeof q - k, "<c:expand start=\"%s\" end=\"%s\"/>", a, z);
  fmt(q + k, (int)sizeof q - k, "</c:calendar-data></d:prop><c:filter><c:comp-filter name=\"VCALENDAR\"><c:comp-filter name=\"VEVENT\"><c:time-range start=\"%s\" end=\"%s\"/></c:comp-filter></c:comp-filter></c:filter></c:calendar-query>", a, z);
  if (!ask(n, "REPORT", path, "Depth: 1\r\n" IS_XML, q)) { http_close(n->h); return 0; }
  if (!is_multi(n)) return 0;
  xml_start(x, from_http, n);
  while ((e = xml_next(x)) > XML_END) {
    if (e == XML_TEXT) { if (in && len + x->n < MOST - 1) { memcpy(text + len, x->text, (u32)x->n); len += x->n; } else if (in) in = 2; continue; }
    if (x->ns != NS_CAL || !str_eq(x->name, "calendar-data")) continue;
    if (e == XML_OPEN) { in = 1; len = 0; continue; }
    if (in == 1 && len) { text[len] = 0; ics_read(text, (u32)len + 1, from, to, os_offset(), take_event, &v); }
    in = 0;
    if (++files > 5000 || b->failed) break;
  }
  if (e == XML_BAD) { http_close(n->h); str_copy(n->why, sizeof n->why, T(S_C_BAD_ANSWER)); return 0; }
  http_done(n->h);
  return 1;
}
int cloud_expand = 1;                                  /* 0: what repeats is laid out here, as for a server that cannot do it. For the tests */
static int list_events(net *n, int days, bag *b)
{
  enum { CALENDARS = 24 };
  static char paths[CALENDARS][300];                   /* the worker's */
  static xml *x;
  char at[400], user[80], href[600];
  int count = 0, e, len = 0, is_calendar = 0, has_events = 0, has_set = 0, off = 0, in_href = 0, ok = 1, in_off = 0;
  u32 from = now_utc(), today = local(from) / 86400, to = (today + (u32)days) * 86400;
  int o = os_offset() * 60;
  to = o < 0 ? to + (u32)-o : to - (u32)o;             /* midnight in the car, after that many days */
  own_user(n, user, sizeof user);
  int k = put_path(at, sizeof at, put(at, sizeof at, 0, "/remote.php/dav/calendars/"), user, 0);
  k = put(at, sizeof at, k, "/");
  if (k < 0 || !user[0] || (!x && !(x = os_alloc(sizeof *x)))) return 0;
  if (!ask(n, "PROPFIND", at, "Depth: 1\r\n" IS_XML, "<?xml version=\"1.0\"?><d:propfind" SPACES " xmlns:c=\"urn:ietf:params:xml:ns:caldav\"><d:prop><d:resourcetype/><c:supported-calendar-component-set/><oc:calendar-enabled/></d:prop></d:propfind>")) {
    http_close(n->h);
    return n->status == 404 || n->status == 405 || n->status == 501;      /* no calendars on this server: nothing coming up */
  }
  if (!is_multi(n)) return 0;
  xml_start(x, from_http, n);
  while ((e = xml_next(x)) > XML_END) {
    if (e == XML_TEXT) { if (in_href) for (int c = 0; c < x->n && len < (int)sizeof href - 1; c++) href[len++] = x->text[c]; if (in_off && x->text[0] == '0') off = 1; continue; }
    int dav = x->ns == NS_DAV, cal = x->ns == NS_CAL;
    if (e == XML_OPEN) {
      if (dav && str_eq(x->name, "response")) { len = is_calendar = has_events = has_set = off = 0; }
      if (dav && str_eq(x->name, "href")) in_href = !len;
      if (cal && str_eq(x->name, "calendar")) is_calendar = 1;
      if (cal && str_eq(x->name, "comp")) { has_set = 1; if (str_eq(x->attr, "VEVENT")) has_events = 1; }
      if (x->ns == NS_OC && str_eq(x->name, "calendar-enabled")) in_off = 1;
      continue;
    }
    if (dav && str_eq(x->name, "href")) in_href = 0;
    if (x->ns == NS_OC) in_off = 0;
    if (!dav || !str_eq(x->name, "response") || !is_calendar || (has_set && !has_events) || off || count >= CALENDARS) continue;
    href[len] = 0;
    /* the server's own spelling, from the part both know: below this user's calendars, one name, nothing odd in it */
    int where = str_find(href, "/remote.php/dav/calendars/"), bad;
    if (where < 0) continue;
    bad = (int)strlen(href + where) >= (int)sizeof paths[0];
    const char *name = href + where;
    for (int s = 0; !bad && s < 5; name++) { if (!*name) bad = 1; else if (*name == '/') s++; }      /* after /remote.php/dav/calendars/user/ */
    if (bad || !*name || str_find(name, "..") >= 0 || str_find(name, "%2f") >= 0) continue;
    for (const char *c = name; *c && !bad; c++) bad = (u8)*c < 33 || (u8)*c > 126 || *c == '?' || *c == '#' || (*c == '/' && c[1]);
    char start[400];                                   /* the user's part must be this user */
    int s = 0;
    for (const char *c = href + where; c < name && s < 399; ) { if (*c == '%' && c[1] && c[2]) { char h[3] = { c[1], c[2], 0 }; int v = 0; for (int g = 0; g < 2; g++) { int d = h[g] | 32; v = v * 16 + (d >= 'a' ? d - 'a' + 10 : d - '0'); } start[s++] = (char)v; c += 3; } else start[s++] = *c++; }
    start[s] = 0;
    char want[140];
    fmt(want, sizeof want, "/remote.php/dav/calendars/%s/", user);
    if (!bad && str_eq(start, want)) str_copy(paths[count++], sizeof paths[0], href + where);
  }
  if (e == XML_BAD) { http_close(n->h); str_copy(n->why, sizeof n->why, T(S_C_BAD_ANSWER)); return 0; }
  http_done(n->h);
  int fine = 0;
  for (int i = 0; i < count; i++) {                    /* one that cannot be read does not hide the others */
    int had = b->n, seen = b->seen;
    ok = read_calendar(n, paths[i], from, to, cloud_expand, b);
    if (!ok && cloud_expand && n->status >= 400 && n->status != 401) { if (!b->full) { b->n = had; b->seen = seen; } ok = read_calendar(n, paths[i], from, to, 0, b); }      /* it stumbled over a rule */
    fine += ok;
    if (n->status < 0) return 0;
  }
  return !count || fine;
}

/* ---- the pages ---- */
#ifndef PART                                           /* the tests take a smaller one */
#define PART 1000                                      /* of a folder at a time */
#endif
#define FEW 120                                        /* of photos and things found */
static int fill_home(net *n, page *p)
{
  bag b = { .keep = 16, .how = SORT_NEWEST };
  take t = { .b = &b };
  if (!search(n, "", 0, 0, 0, 0, "d:getlastmodified", 1, 0, g_set.hidden ? 16 : 40, &t)) { os_free(b.a); return 0; }
  if (b.seen > b.keep) b.seen = b.keep;
  if (!bag_row(n, p, &b, S_C_RECENT, SHAPE_SQUARE)) return 0;
  bag f = { .keep = 24, .how = SORT_NAME };
  t.b = &f;
  if (list_faves(n, &t)) { if (!bag_row(n, p, &f, S_C_FAVES, SHAPE_SQUARE)) return 0; } else os_free(f.a);
  if (n->status == 401) return 0;
  bag e = { .keep = 6, .how = BY_TIME };
  if (list_events(n, g_set.cal_days < 7 ? 7 : g_set.cal_days, &e)) { if (!bag_row(n, p, &e, S_C_COMING, SHAPE_LIST)) return 0; } else os_free(e.a);
  return n->status != 401;
}
/* a folder or the favourites: all of it is read each time, and the part that comes after what is there is kept */
static int fill_files(net *n, page *p)
{
  row *r = p->rows ? &p->r[0] : new_row(p, 0, SHAPE_LIST);
  bag b = { .keep = PART, .how = g_set.sort };
  static item last;                                    /* the worker's */
  if (r->count) { last = r->items[r->count - 1]; b.after = &last; b.how = r->got; }      /* the order it began with */
  take t = { .b = &b, .about = p->fill == FILL_FOLDER && !r->count ? p : 0 };
  int ok = p->fill == FILL_FAVES ? list_faves(n, &t) : list_folder(n, p->about.path[0] ? p->about.path : "/", &t);
  if (ok && !bag_done(&b)) { ok = 0; str_copy(n->why, sizeof n->why, T(S_C_MEMORY)); }
  if (ok) {
    r->got = b.how;
    ok = add_items(r, b.a, b.n, b.n ? b.seen : 0);
    if (!ok) str_copy(n->why, sizeof n->why, T(S_C_MEMORY));
    p->rows = 1;
  }
  os_free(b.a);
  return ok;
}
static int fill_found(net *n, page *p)                 /* photos, and names */
{
  row *r = p->rows ? &p->r[0] : new_row(p, 0, p->fill == FILL_PHOTOS ? SHAPE_SQUARE : SHAPE_LIST);
  int photos = p->fill == FILL_PHOTOS, wild = 0, added = 0, more = 1, ok = 1;
  for (const char *c = p->about.name; *c; c++) wild |= *c == '%' || *c == '_';      /* they stand for anything in the server's search */
  if (!photos && !p->about.name[0]) { p->rows = 1; return 1; }
  for (int turns = 0; ok && more && !added && turns < 5; turns++) {      /* a part may be hidden files only */
    bag b = { .keep = FEW, .how = SORT_NEWEST };
    take t = { .b = &b, .types = photos ? K_IMAGE : 0, .find = !photos && wild ? p->about.name : 0 };
    if (photos) { since_ = p->about.time; until_ = p->about.end; }
    ok = search(n, photos ? g_set.photos : "", photos ? "d:getcontenttype" : "d:displayname", photos ? "image/" : p->about.name, photos ? "" : "%", "%", "d:getlastmodified", !photos || !g_set.photo_sort, r->got, FEW, &t);
    if (ok) {
      r->got += t.got; more = t.got >= FEW;
      ok = photos ? 1 : bag_sort(&b);                  /* photos come in their order; what is found: folders first */
      if (ok) ok = add_items(r, b.a, b.n, r->count + b.n + (more ? 1 : 0));
      if (!ok) str_copy(n->why, sizeof n->why, T(S_C_MEMORY));
      added = b.n; p->rows = 1;
    }
    os_free(b.a);
  }
  if (ok && !added) { os_lock(LOCK_UI); r->total = r->count; os_unlock(LOCK_UI); }
  return ok;
}
#define SONGS_MOST 3000
static int fill_music(net *n, page *p)                 /* the server can sort by name or date, not by folder: all of it is read, and sorted here */
{
  if (p->rows) { p->r[0].total = p->r[0].count; return 1; }
  row *r = new_row(p, 0, SHAPE_LIST);
  bag b = { .keep = SONGS_MOST, .how = BY_FOLDER };
  take t = { .b = &b, .types = K_SONG };
  int ok = 1;
  for (int from = 0; ok; from += 500) { ok = search(n, g_set.music, "d:getcontenttype", "audio/", "", "%", "d:displayname", 0, from, 500, &t); if (t.got < 500 || from > 20000) break; }
  if (ok && (!bag_done(&b) || !add_items(r, b.a, b.n, b.n))) { ok = 0; str_copy(n->why, sizeof n->why, T(S_C_MEMORY)); }
  if (ok) p->rows = 1;
  os_free(b.a);
  return ok;
}
static int fill_events(net *n, page *p)
{
  bag b = { .keep = EVENTS_MOST, .how = BY_TIME };
  if (!list_events(n, g_set.cal_days, &b)) { os_free(b.a); return 0; }
  b.seen = b.n;
  return bag_row(n, p, &b, 0, SHAPE_LIST);
}
static u32 read_iso(const char *t)                     /* 2026-12-30T10:00:00+00:00 */
{
  if (strlen(t) < 19) return 0;
  int y = str_int(t, 0), m = str_int(t + 5, 0), d = str_int(t + 8, 0), ahead = strlen(t) >= 25 && (t[19] == '+' || t[19] == '-') ? (str_int(t + 20, 0) * 60 + str_int(t + 23, 0)) * 60 : 0;
  if (y < 1971 || y > 2105 || m < 1 || m > 12 || d < 1 || d > 31 || ahead > 90000 || ahead < 0) return 0;
  u32 v = (u32)day_number(y, m, d) * 86400u + (u32)(str_int(t + 11, 0) % 24) * 3600u + (u32)(str_int(t + 14, 0) % 60) * 60u + (u32)(str_int(t + 17, 0) % 60);
  return t[19] == '-' ? v + (u32)ahead : v - (u32)ahead;
}
#define NOTICES "/ocs/v2.php/apps/notifications/api/v2/notifications"
static int fill_notices(net *n, page *p)
{
  u8 *t = ask_all(n, "GET", NOTICES "?format=json", "", 0, 2u << 20);
  if (!t) return n->status == 404;                     /* the app for them is not there */
  bag b = { .keep = 200, .how = SORT_NEWEST };
  jv list = ocs(t), it = { 0, 0 };
  static item i;                                       /* the worker's */
  while (json_next(list, &it)) {
    char when[40];
    memset(&i, 0, sizeof i);
    i.kind = K_NOTICE; i.who = n->gen;
    i.id = (u32)json_int(json_key(it, "notification_id"), 0);
    json_str(json_key(it, "subject"), i.name, sizeof i.name);
    json_str(json_key(it, "message"), i.sub, sizeof i.sub);
    i.time = read_iso(json_str(json_key(it, "datetime"), when, sizeof when));
    if (!i.sub[0] && i.time) { int k = day_text(i.sub, sizeof i.sub, local(i.time), 1); k += fmt(i.sub + k, (int)sizeof i.sub - k, " "); clock_text(i.sub + k, (int)sizeof i.sub - k, local(i.time)); }
    if (i.id && i.name[0] && !bag_put(&b, &i)) break;
  }
  os_free(t);
  b.seen = b.n;
  return bag_row(n, p, &b, 0, SHAPE_LIST);
}
/* any bytes as a text: UTF-8, UTF-16 with its mark, and what is neither as the letters of Western Europe. At most most - 1 bytes and a 0. cut: some is left */
static u32 make_text(const u8 *s, u32 n, char *out, u32 most, int *cut)
{
  static const u16 WIN[32] = { 0x20AC, '?', 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039, 0x152, '?', 0x17D, '?', '?', 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A, 0x153, '?', 0x17E, 0x178 };
  int wide = n > 1 && s[0] == 0xFF && s[1] == 0xFE ? 1 : n > 1 && s[0] == 0xFE && s[1] == 0xFF ? 2 : 0;
  u32 o = 0, i = wide ? 2 : n > 2 && s[0] == 0xEF && s[1] == 0xBB && s[2] == 0xBF ? 3 : 0;
  while (i < n) {
    u32 c;
    if (o + 5 > most) { *cut = 1; break; }
    if (wide) {
      if (i + 1 >= n) break;
#define UNIT(k) (wide == 1 ? s[k] | (u32)s[(k) + 1] << 8 : s[(k) + 1] | (u32)s[k] << 8)
      c = UNIT(i); i += 2;
      if (c >> 10 == 0x36 && i + 1 < n && UNIT(i) >> 10 == 0x37) { c = 0x10000 + ((c & 1023) << 10) + (UNIT(i) & 1023); i += 2; }
#undef UNIT
    } else {
      char l[5] = { 0 };
      const char *q = l;
      for (u32 k = 0; k < 4 && i + k < n; k++) l[k] = (char)s[i + k];
      int v = l[0] ? utf8_next(&q) : ' ';
      if (v >= 0) { c = (u32)v; i += l[0] ? (u32)(q - l) : 1; }
      else if (i + 4 > n && *cut) break;               /* the file goes on: a letter that was cut */
      else { c = s[i] < 0xA0 ? WIN[s[i] - 0x80] : s[i]; i++; }
    }
    if (c == '\r') { if (i < n && s[i + (wide == 2 && i + 1 < n)] == '\n') continue; c = '\n'; }
    if ((c < 32 && c != '\n' && c != '\t') || c == 127) c = ' ';
    o += (u32)utf8_put(out + o, c);
  }
  out[o] = 0;
  return o;
}
#define TEXT_MOST (256u * 1024)
static int fill_text(net *n, page *p)
{
  static char at[1500];                                /* the worker's */
  char range[64];
  u32 got = 0, from, all;
  if (!cloud_file_path(at, sizeof at, &p->about)) { str_copy(n->why, sizeof n->why, T(S_C_GONE)); return 0; }
  fmt(range, sizeof range, "Range: bytes=0-%u\r\n", TEXT_MOST - 1);
  int ok = p->about.size || p->about.size_high || !p->about.id ? ask(n, "GET", at, range, 0) : 1, cut = 0, r = 0;
  int asked = p->about.size || p->about.size_high || !p->about.id;
  if (!ok && n->status == 416) { http_close(n->h); ok = 1; asked = 0; }      /* an empty file has no first byte */
  if (!ok) { http_close(n->h); return 0; }
  u8 *raw = os_alloc(TEXT_MOST);
  char *text = os_alloc(TEXT_MOST);
  while (raw && text && asked && got < TEXT_MOST && (r = http_read(n->h, raw + got, TEXT_MOST - got, 30000)) > 0) got += (u32)r;
  if (asked) { if (http_range(n->h, &from, &all) ? all > got : got == TEXT_MOST) cut = 1; http_done(n->h); }
  if (!raw || !text || r < 0) { str_copy(n->why, sizeof n->why, r < 0 ? http_error(n->h) : T(S_C_MEMORY)); os_free(raw); os_free(text); return 0; }
  u32 k = make_text(raw, got, text, TEXT_MOST, &cut);
  os_free(raw);
  os_lock(LOCK_UI); char *old = p->text; p->text = text; p->text_n = k; p->text_cut = cut; os_unlock(LOCK_UI);
  os_free(old);
  return 1;
}

static void fill_work(net *n, page *p)
{
  static const char *const NAMES[] = { "home", "folder", "photos", "music", "search", "favourites", "events", "notices", "text" };
  static int (*const HOW[])(net *, page *) = { fill_home, fill_files, fill_found, fill_music, fill_found, fill_files, fill_events, fill_notices, fill_text };
  int things = 0, again = p->loaded, ok = 0;
  u32 t = os_ticks();
  p->error[0] = 0;
  if (!p->dropped && p->fill >= 0 && p->fill < COUNT(HOW)) {
    if (!again) { os_lock(LOCK_UI); p->rows = 0; for (int i = 0; i < ROWS; i++) { os_free(p->r[i].items); memset(&p->r[i], 0, sizeof p->r[i]); } os_unlock(LOCK_UI); }      /* what a try that failed has left */
    n->why[0] = 0;
    http_stop(n->h, &p->dropped);
    if (again && (p->fill == FILL_HOME || p->fill > FILL_FAVES || !p->rows || p->r[0].count >= p->r[0].total)) ok = 1;      /* there is no next part */
    else ok = n->gen == login_gen && HOW[p->fill](n, p);
    http_stop(n->h, 0);
    if (!ok && n->gen != login_gen) str_copy(n->why, sizeof n->why, T(S_C_SESSION));
    if (!ok) str_copy(p->error, sizeof p->error, n->why[0] ? n->why : T(S_C_BAD_ANSWER));
    for (int i = 0; i < p->rows; i++) things += p->r[i].count;
    os_log("[cloud] page %s: %s after %u ms, %d rows with %d things", NAMES[p->fill], ok ? "filled" : p->dropped ? "dropped" : "failed", os_ticks() - t, p->rows, things);
  }
  os_lock(LOCK_UI); p->loaded = ok || again; p->busy = 0; os_unlock(LOCK_UI);
}

/* ---- who I am ---- */
static cloud_info me;                                  /* with LOCK_JOBS */
void cloud_me(cloud_info *c) { os_lock(LOCK_JOBS); *c = me; os_unlock(LOCK_JOBS); }
#define STATUS "/ocs/v2.php/apps/user_status/api/v1/user_status"
static const char *const STATES[] = { "online", "away", "dnd", "invisible" };

static void no_controls(char *s) { for (; *s; s++) if ((u8)*s < 0x20 || *s == 0x7F) *s = ' '; }      /* a name with a tab or a line in it would break settings.txt */
static int read_me(net *n, login *l, cloud_info *c)    /* l: gets the uid and the name, may be 0 */
{
  char t[16];
  u8 *a = ask_all(n, "GET", "/ocs/v2.php/cloud/user?format=json", "", 0, 1u << 20);
  if (!a) return 0;
  jv o = ocs(a), q = json_key(o, "quota"), free = json_key(q, "free");
  json_str(json_key(o, "display-name"), c->name, sizeof c->name);
  if (!c->name[0]) json_str(json_key(o, "displayname"), c->name, sizeof c->name);
  c->used_mb = json_mb(json_key(q, "used")); c->free_mb = json_mb(free);
  c->free_known = free.p && *free.p >= '0' && *free.p <= '9';
  int ok = 1;
  if (l) {
    char id[100];
    json_str(json_key(o, "id"), id, sizeof id);
    ok = id[0] && strlen(id) < sizeof l->user && str_find(id, "/") < 0;
    str_copy(l->user, sizeof l->user, id); str_copy(l->name, sizeof l->name, c->name[0] ? c->name : id);
    no_controls(l->user); no_controls(l->name);
  }
  if (!c->name[0]) json_str(json_key(o, "id"), c->name, sizeof c->name);
  os_free(a);
  c->status = STATUS_ONLINE;
  if (l) return ok;
  if ((a = ask_all(n, "GET", STATUS "?format=json", "", 0, 65536))) {      /* 404: nobody has set one yet, or there is no such app */
    json_str(json_key(ocs(a), "status"), t, sizeof t);
    for (int i = 0; i < COUNT(STATES); i++) if (str_eq(t, STATES[i])) c->status = i;
    if (str_eq(t, "busy")) c->status = STATUS_DND;
    os_free(a);
  }
  if ((a = ask_all(n, "GET", "/ocs/v2.php/cloud/capabilities?format=json", "", 0, 4u << 20))) { json_str(json_key(json_key(ocs(a), "version"), "string"), c->version, sizeof c->version); os_free(a); }
  return 1;
}

/* ---- the login ---- */
static void now_using(login *o)                        /* g_set and o change places; with LOCK_LOGIN */
{
  login was;
  int fits = str_eq(g_set.address, token_for);
  str_copy(was.address, sizeof was.address, fits || !g_set.token[0] ? g_set.address : token_for);
  str_copy(was.token, sizeof was.token, g_set.token); str_copy(was.user, sizeof was.user, g_set.user);
  str_copy(was.login, sizeof was.login, g_set.login); str_copy(was.name, sizeof was.name, g_set.name); was.check = g_set.check;
  str_copy(g_set.address, sizeof g_set.address, o->address); str_copy(g_set.token, sizeof g_set.token, o->token); str_copy(g_set.user, sizeof g_set.user, o->user);
  str_copy(g_set.login, sizeof g_set.login, o->login); str_copy(g_set.name, sizeof g_set.name, o->name); g_set.check = o->check;
  str_copy(token_for, sizeof token_for, g_set.address);
  *o = was;
  login_gen++;
}
static void drop_other(int i)
{
  if (i < 0 || i >= g_other_count) return;
  memmove(&g_others[i], &g_others[i + 1], (size_t)(g_other_count - i - 1) * sizeof *g_others);
  memset(&g_others[--g_other_count], 0, sizeof *g_others);
}
static void forget_me(void) { os_lock(LOCK_JOBS); memset(&me, 0, sizeof me); os_unlock(LOCK_JOBS); }
static int drive_clear(net *n);
static volatile int drive_busy, drive_done;            /* done: it was seen to while this drive lasts, set or left alone */
static void switch_work(net *n, int i)
{
  if (i >= 0 && i < g_other_count) {
    if (drive_text[0]) { drive_clear(n); drive_text[0] = 0; }      /* the status of the one who leaves */
    drive_done = 0;
    os_lock(LOCK_LOGIN);
    if (i < g_other_count) { now_using(&g_others[i]); if (!g_others[i].token[0]) drop_other(i); }      /* nobody had signed in yet: an added one that was given up */
    login_state = g_set.token[0] ? LOGIN_IN : LOGIN_NONE;
    os_unlock(LOCK_LOGIN);
    forget_me();
    settings_save(); settings_tell();
    os_log("[login] switched to another one, %d others", g_other_count);
  }
  login_switching = 0;
}
static void add_work(net *n)
{
  if (g_set.token[0] && g_other_count < OTHERS) {
    if (drive_text[0]) { drive_clear(n); drive_text[0] = 0; }
    os_lock(LOCK_LOGIN);
    memset(&g_others[g_other_count], 0, sizeof *g_others);
    now_using(&g_others[g_other_count++]);             /* with an empty one */
    str_copy(g_set.address, sizeof g_set.address, g_others[g_other_count - 1].address); g_set.check = g_others[g_other_count - 1].check;
    login_state = LOGIN_NONE;
    os_unlock(LOCK_LOGIN);
    forget_me();
    settings_save();
    os_log("[login] another one can sign in now, %d others", g_other_count);
  }
  login_switching = 0;
}

static int state_of(int my, int gen, int state, const char *text)      /* 0: this try is over, and says nothing any more */
{
  os_lock(LOCK_LOGIN);
  int ok = my == turn && gen == login_gen;
  if (ok) { if (text) str_copy(login_text, sizeof login_text, text); login_state = state; }
  os_unlock(LOCK_LOGIN);
  if (ok && state == LOGIN_FAILED) os_log("[login] failed");
  return ok;
}
/* is there a Nextcloud at l->address? Asked without a password: that goes nowhere before this is known. Where it is may be added to the address. 0: n->why */
static int find_cloud(net *n, login *l)
{
  char v[40];
  server s;
  for (int round = 0; ; round++) {
    n->secret = "";
    u8 *t = ask_all(n, "GET", "/status.php", "", 0, 65536);
    n->secret = 0;
    if (n->status < 0) return 0;
    if (n->status >= 300 && n->status < 400) {         /* never followed: the user is told, and types it */
      server to;
      const char *where = http_location(n->h);
      if (!cloud_server(&s, l->address, l->check)) return 0;
      if (where[0] && where[0] != '/' && server_parse(&to, where)) {
        if (to.tls && !s.tls && str_eq(to.host, s.host)) str_copy(n->why, sizeof n->why, T(S_C_USE_HTTPS));
        else if (!str_eq(to.host, s.host)) fmt(n->why, sizeof n->why, T(S_C_ELSEWHERE), to.host);
        else str_copy(n->why, sizeof n->why, T(S_C_NOT_CLOUD));
      } else str_copy(n->why, sizeof n->why, T(S_C_NOT_CLOUD));
    } else {
      jv o = t ? json((char *)t, (u32)strlen((char *)t)) : (jv) { 0, 0 };
      json_str(json_key(o, "version"), v, sizeof v);
      int right = json_key(o, "installed").p && v[0], resting = json_true(json_key(o, "maintenance"));
      os_free(t);
      if (right && !resting && str_int(v, 0) >= 20) { os_log("[login] a Nextcloud, version %s", v); cloud_server(&s, l->address, l->check); str_copy(login_server, sizeof login_server, s.host); return 1; }
      str_copy(n->why, sizeof n->why, T(right ? resting ? S_C_MAINTENANCE : S_C_TOO_OLD : n->status == 503 ? S_C_MAINTENANCE : S_C_NOT_CLOUD));
      if (right) return 0;
    }
    /* many have it in a folder of that name */
    if (round || !cloud_server(&s, l->address, l->check) || s.base[0] || strlen(l->address) > sizeof l->address - 12) return 0;
    char was[200], why[200];
    str_copy(was, sizeof was, l->address); str_copy(why, sizeof why, n->why);
    fmt(l->address, sizeof l->address, "%s://%s", s.tls ? "https" : "http", s.host);
    int k = (int)strlen(l->address);
    if (s.port != (s.tls ? 443 : 80)) k += fmt(l->address + k, (int)sizeof l->address - k, ":%d", s.port);
    if (k + 11 >= (int)sizeof l->address) { str_copy(l->address, sizeof l->address, was); return 0; }
    fmt(l->address + k, (int)sizeof l->address - k, "/nextcloud");
    /* the second question may only say yes */
    n->secret = ""; t = ask_all(n, "GET", "/status.php", "", 0, 65536); n->secret = 0;
    int there = t && json_key(json((char *)t, (u32)strlen((char *)t)), "installed").p != 0;
    os_free(t);
    if (!there) { str_copy(l->address, sizeof l->address, was); str_copy(n->why, sizeof n->why, why); return 0; }
  }
}
/* l has a name and an app password that the server took: it is the login now. 0: n->why, and the password is given back */
static int take_login(net *n, login *l, int my, int gen)
{
  cloud_info c;
  char typed[160];
  memset(&c, 0, sizeof c);
  no_controls(l->token); no_controls(l->login);
  int ok = l->token[0] && l->login[0] && read_me(n, l, &c);
  if (ok) {
    os_lock(LOCK_LOGIN);
    ok = my == turn && gen == login_gen;
    if (ok) {
      str_copy(typed, sizeof typed, l->address);
      str_copy(g_set.address, sizeof g_set.address, typed); str_copy(token_for, sizeof token_for, typed);
      str_copy(g_set.token, sizeof g_set.token, l->token); str_copy(g_set.user, sizeof g_set.user, l->user);
      str_copy(g_set.login, sizeof g_set.login, l->login); str_copy(g_set.name, sizeof g_set.name, l->name); g_set.check = l->check;
      for (int i = g_other_count - 1; i >= 0; i--) if (str_eq(g_others[i].user, l->user) && str_eq(g_others[i].address, typed)) drop_other(i);
      login_gen++;
      drive_text[0] = 0; drive_done = 0;
      login_state = LOGIN_IN;
    }
    os_unlock(LOCK_LOGIN);
    if (ok) { forget_me(); settings_save(); os_log("[login] done, and kept"); settings_tell(); return 1; }
  }
  char why[200];
  str_copy(why, sizeof why, n->why[0] ? n->why : T(S_C_BAD_ANSWER));
  if (l->token[0]) { http_stop(n->h, 0); ask_only(n, "DELETE", "/ocs/v2.php/core/apppassword?format=json", "", 0); }
  str_copy(n->why, sizeof n->why, why);
  return 0;
}
/* what the server calls the app password in its list of devices: another one for each login, so that the right one can be taken away there */
static const char *device(char *out, int cap) { u8 r[2]; os_random(r, sizeof r); fmt(out, cap, "User-Agent: Senscloud in the car (%02x%02x)\r\n", (u32)r[0], (u32)r[1]); return out; }

static int begin_login(net *n, login *l, int my, int gen)      /* 0: over, or it is not an address */
{
  memset(l, 0, sizeof *l);
  os_lock(LOCK_LOGIN);
  int ok = my == turn && gen == login_gen;             /* pressed for a login that is not there any more, as after Cancel and going back: nothing of the one that is there is touched */
  if (ok) { login_stop = 0; login_state = LOGIN_WORKING; login_url[0] = 0; str_copy(l->address, sizeof l->address, g_set.address); l->check = g_set.check; }
  os_unlock(LOCK_LOGIN);
  if (!ok) { os_log("[login] a try that is over is not begun"); return 0; }
  server s;
  n->as = l; n->gen = gen;
  if (cloud_server(&s, l->address, l->check)) return 1;
  state_of(my, gen, LOGIN_FAILED, T(S_C_ADDRESS));
  n->as = 0;
  return 0;
}
static void connect_work(net *n, int my, int gen)
{
  static login l;                                      /* the worker's */
  char token[260], body[300], where[300], url[400], ua[64];
  static const char FORM[] = "Content-Type: application/x-www-form-urlencoded\r\n";
  if (!begin_login(n, &l, my, gen)) return;
  http_stop(n->h, &login_stop);
  if (!find_cloud(n, &l)) { state_of(my, gen, LOGIN_FAILED, n->why); goto out; }
  /* most servers know both paths, some only one */
  const char *root = "/index.php";
  device(ua, sizeof ua);
  u8 *t = ask_all(n, "POST", "/index.php/login/v2", ua, 0, 65536);
  if (!t && n->status >= 300 && n->status < 500) { root = ""; t = ask_all(n, "POST", "/login/v2", ua, 0, 65536); }
  if (!t) { state_of(my, gen, LOGIN_FAILED, n->status == 429 || n->status < 0 ? n->why : T(S_C_NO_FLOW)); goto out; }
  jv o = json((char *)t, (u32)strlen((char *)t)), poll = json_key(o, "poll");
  json_str(json_key(poll, "token"), token, sizeof token);
  json_str(json_key(poll, "endpoint"), url, sizeof url);
  /* the token is only ever sent to the server that was typed. Where it says to ask counts if that is itself, by its path; what is before it may be the name behind a proxy */
  server s, e;
  fmt(where, sizeof where, "%s/login/v2/poll", root);
  if (cloud_server(&s, l.address, l.check) && server_parse(&e, url) && str_eq(e.host, s.host)) {
    int at = 0, k = (int)strlen(s.base);
    for (int i = 0; e.base[i] && !at; i++) if (str_starts(e.base + i, "/index.php/login/v2/poll") || str_starts(e.base + i, "/login/v2/poll")) at = i + 1;
    if (at && at - 1 == k && str_starts(e.base, s.base)) str_copy(where, sizeof where, e.base + k);
  }
  json_str(json_key(o, "login"), url, sizeof url);
  raise_link(url, sizeof url, &s);
  os_free(t);
  int n_body = put_path(body, sizeof body, put(body, sizeof body, 0, "token="), token, 0);
  if (!token[0] || n_body < 0 || (str_find(url, "https://") && str_find(url, "http://")) || strlen(url) > 398) { state_of(my, gen, LOGIN_FAILED, T(S_C_NO_FLOW)); goto out; }
  no_controls(url);
  os_lock(LOCK_LOGIN); if (my == turn) str_copy(login_url, sizeof login_url, url); os_unlock(LOCK_LOGIN);
  if (!state_of(my, gen, LOGIN_LINK, 0)) goto out;
  u32 began = os_ticks();
  for (int missed = 0; ; ) {
    for (int i = 0; i < 20 && my == turn; i++) os_sleep(100);
    if (my != turn || gen != login_gen) goto out;
    if ((t = ask_all(n, "POST", where, FORM, body, 65536))) break;
    if (my != turn) goto out;
    if (n->status == 404) missed = 0;                  /* not yet */
    else if (++missed > 15) { state_of(my, gen, LOGIN_FAILED, n->why); goto out; }
    if (os_ticks() - began > 20 * 60000u) { state_of(my, gen, LOGIN_FAILED, T(S_C_LINK_OLD)); goto out; }      /* the server forgets it then */
  }
  o = json((char *)t, (u32)strlen((char *)t));
  json_str(json_key(o, "loginName"), l.login, sizeof l.login);
  json_str(json_key(o, "appPassword"), l.token, sizeof l.token);
  memset(t, 0, strlen((char *)t));
  os_free(t);
  if (!take_login(n, &l, my, gen)) state_of(my, gen, LOGIN_FAILED, n->why);
out:
  memset(token, 0, sizeof token); memset(body, 0, sizeof body); memset(&l, 0, sizeof l);
  http_stop(n->h, 0);
  n->as = 0;
}
static void password_work(net *n, int my, int gen, const char *name, char *password)
{
  static login l;                                      /* the worker's */
  char ua[64];
  if (!begin_login(n, &l, my, gen)) { memset(password, 0, strlen(password)); return; }
  http_stop(n->h, &login_stop);
  str_copy(l.login, sizeof l.login, name);
  int ok = find_cloud(n, &l);
  if (ok) {
    n->secret = password;
    u8 *t = ask_all(n, "GET", "/ocs/v2.php/core/getapppassword?format=json", device(ua, sizeof ua), 0, 65536);
    n->secret = 0;
    if (t) { json_str(json_key(ocs(t), "apppassword"), l.token, sizeof l.token); memset(t, 0, strlen((char *)t)); os_free(t); ok = l.token[0] != 0; if (!ok) str_copy(n->why, sizeof n->why, T(S_C_BAD_ANSWER)); }
    else if (n->status == 403 && strlen(password) < sizeof l.token) str_copy(l.token, sizeof l.token, password);      /* it is one already */
    else { ok = 0; if (n->status == 401) str_copy(n->why, sizeof n->why, T(S_C_WRONG)); }
    if (ok && !(ok = take_login(n, &l, my, gen)) && n->status == 401) str_copy(n->why, sizeof n->why, T(S_C_WRONG));
  }
  if (!ok) state_of(my, gen, LOGIN_FAILED, n->why);
  memset(password, 0, strlen(password)); memset(&l, 0, sizeof l);
  http_stop(n->h, 0);
  n->as = 0;
}
static void logout_work(net *n)
{
  if (drive_text[0]) { drive_clear(n); drive_text[0] = 0; }
  if (g_set.token[0]) ask_only(n, "DELETE", "/ocs/v2.php/core/apppassword?format=json", "", 0);
  os_lock(LOCK_LOGIN);
  if (n->gen == login_gen) { memset(g_set.token, 0, sizeof g_set.token); g_set.user[0] = g_set.login[0] = g_set.name[0] = 0; login_gen++; if (!g_other_count) login_state = LOGIN_NONE; }
  os_unlock(LOCK_LOGIN);
  forget_me();
  os_log("[login] signed out");
  if (g_other_count) { login_switching = 1; switch_work(n, 0); return; }      /* the next one who is signed in */
  settings_save();
}

typedef struct { login who[OTHERS + 1]; int count; } leaving;
static void give_back(void *arg)
{
  leaving *l = arg;
  net *n = os_alloc(sizeof *n);
  if (n) n->h = http_new(0);
  for (int i = 0; n && n->h && i < l->count; i++) { n->as = &l->who[i]; os_log("[login] app password %d of %d given back: %d", i + 1, l->count, ask_only(n, "DELETE", "/ocs/v2.php/core/apppassword?format=json", "", 0)); http_close(n->h); }
  memset(l, 0, sizeof *l);
  os_free(l);
  if (n) http_free(n->h);
  os_free(n);
}
void cloud_forget_all(void)
{
  leaving *l = os_alloc(sizeof *l);                    /* without memory for it they are still forgotten here */
  os_lock(LOCK_LOGIN);
  turn++; login_stop = 1; login_gen++;
  if (l && g_set.token[0]) {
    login *o = &l->who[l->count++];
    str_copy(o->address, sizeof o->address, token_for); str_copy(o->token, sizeof o->token, g_set.token); str_copy(o->login, sizeof o->login, g_set.login); o->check = g_set.check;
  }
  for (int i = 0; l && i < g_other_count; i++) if (g_others[i].token[0]) l->who[l->count++] = g_others[i];
  memset(g_others, 0, sizeof g_others); g_other_count = 0;
  for (int i = 0; i < COUNT(texts); i++) if (texts[i].to != g_set.skip_update) memset(texts[i].to, 0, (size_t)texts[i].cap);
  memset(token_for, 0, sizeof token_for);
  g_set.pin_tries = 0; g_set.pin_auto = 0; g_set.check = 1;
  login_url[0] = login_text[0] = login_server[0] = 0;
  login_state = LOGIN_NONE; login_switching = 0;
  os_unlock(LOCK_LOGIN);
  forget_me();
  settings_save();
  os_log("[login] all are forgotten");
  if (l && l->count) os_thread("leaving", give_back, l); else os_free(l);
}

/* ---- "Driving" ---- */
int cloud_drive_on = 10000, cloud_drive_off = 60000;   /* ms: a traffic light is no stop. The tests make them shorter */
static volatile u32 drive_at;
static const char CAR[] = "\xF0\x9F\x9A\x97";
/* 1: the message is what this app has put there; 0: another, or none; -1: not known */
static int drive_ours(net *n, int *any)
{
  char text[100], icon[20];
  u8 *t = ask_all(n, "GET", STATUS "?format=json", "", 0, 65536);
  *any = 0;
  if (!t) return n->status == 404 ? 0 : -1;
  json_str(json_key(ocs(t), "message"), text, sizeof text); json_str(json_key(ocs(t), "icon"), icon, sizeof icon);
  os_free(t);
  *any = text[0] || icon[0];
  return drive_text[0] && str_eq(text, drive_text) && str_eq(icon, CAR);
}
static int drive_clear(net *n)                         /* 0: the server was not reached */
{
  int any, ours = drive_ours(n, &any);
  if (ours == 1) ask_only(n, "DELETE", STATUS "/message?format=json", "", 0);
  return ours >= 0 && n->status > 0;
}
static void drive_work(net *n, int on)
{
  int any, ours, ok = 0;
  char body[300];
  if (!on) {
    if (!drive_text[0]) ok = 1;
    else if (drive_clear(n)) { ok = 1; drive_text[0] = 0; settings_save(); }
    if (ok) drive_done = 0;
  } else if ((ours = drive_ours(n, &any)) >= 0) {
    ok = 1;
    if (ours || !any) {                                /* one that the user has written stays */
      char text[64];
      str_copy(text, sizeof text, T(S_C_DRIVING));
      int k = fmt(body, sizeof body, "{\"statusIcon\":\"%s\",\"message\":", CAR);
      k += json_quote(body + k, 200, text);
      fmt(body + k, (int)sizeof body - k, ",\"clearAt\":%u}", now_utc() + 7200);      /* by itself, if the car goes out of reach. Told again every 45 minutes */
      ok = ask_only(n, "PUT", STATUS "/message/custom?format=json", "", body);
      if (ok) { str_copy(drive_text, sizeof drive_text, text); settings_save(); }
      else if (n->status >= 400 && n->status < 500) ok = 1;      /* no such app */
    }
    if (ok) drive_done = 1;
  }
  if (!ok) os_log("[cloud] the status could not be changed now");
  drive_at = os_ticks(); drive_busy = 0;
}

/* ---- one thing at a time that the user waits for ---- */
static cloud_result did;                               /* with LOCK_JOBS */
static struct { item i; char name[160]; int flag, gen; } act;      /* its, while did.busy */
static volatile int save_stop;
void cloud_did(cloud_result *r) { os_lock(LOCK_JOBS); *r = did; os_unlock(LOCK_JOBS); }
static void act_done(int ok, const char *text)
{
  os_lock(LOCK_JOBS);
  did.ok = ok; str_copy(did.text, sizeof did.text, text ? text : ""); did.busy = 0; did.count++;
  os_unlock(LOCK_JOBS);
}
static int name_ok(const char *s)
{
  int n = (int)strlen(s);
  if (!n || n > 158 || s[0] == ' ' || s[n - 1] == ' ' || str_eq(s, ".") || str_eq(s, "..")) return 0;
  for (; *s; s++) if (*s == '/' || *s == '\\' || (u8)*s < 32 || *s == 127) return 0;
  return 1;
}
static int link_work(net *n, const item *i, char *url, int cap)
{
  char q[1300], body[1100];
  int k = put_path(q, sizeof q, put(q, sizeof q, 0, "/ocs/v2.php/apps/files_sharing/api/v1/shares?format=json&path="), i->path, 1);
  url[0] = 0;
  if (k < 0) return 0;
  u8 *t = ask_all(n, "GET", q, "", 0, 1u << 20);
  if (t) {
    jv it = { 0, 0 }, list = ocs(t);
    while (!url[0] && json_next(list, &it)) {          /* one that only shows, without a password */
      jv word = json_key(it, "password");
      if (json_int(json_key(it, "share_type"), -1) == 3 && !(json_int(json_key(it, "permissions"), 15) & 14) && !(word.p && *word.p == '"')) json_str(json_key(it, "url"), url, cap);
    }
    os_free(t);
  } else if (n->status < 0 || n->status == 401) return 0;
  if (!url[0]) {
    k = fmt(body, sizeof body, "{\"shareType\":3,\"permissions\":1,\"path\":");
    k += json_quote(body + k, (int)sizeof body - k - 2, i->path);
    fmt(body + k, (int)sizeof body - k, "}");
    if (!(t = ask_all(n, "POST", "/ocs/v2.php/apps/files_sharing/api/v1/shares?format=json", "", body, 65536))) {
      if (n->status == 403 || n->status == 404 || n->status == 400) str_copy(n->why, sizeof n->why, n->said[0] ? n->said : T(S_C_NO_SHARE));
      return 0;
    }
    json_str(json_key(ocs(t), "url"), url, cap);
    os_free(t);
  }
  server s;
  os_lock(LOCK_LOGIN); if (cloud_server(&s, g_set.address, 1)) raise_link(url, cap, &s); os_unlock(LOCK_LOGIN);
  if (!str_find(url, "https://") || !str_find(url, "http://")) return 1;
  str_copy(n->why, sizeof n->why, T(S_C_BAD_ANSWER));
  return 0;
}
static void act_work(net *n, int what)
{
  static char at[1500], head[2000], link[400];         /* the worker's */
  static item to;
  char user[80], body[60];
  const item *i = &act.i;
  int ok = 0, files = what == DO_FAVE || what == DO_DELETE || what == DO_RENAME || what == DO_FOLDER || what == DO_LINK;
  n->why[0] = 0;
  link[0] = 0;
  own_user(n, user, sizeof user);
  if (n->gen != login_gen || !mine(i) || (files && (!dav_path(at, sizeof at, user, i->path) || (!i->path[1] && what != DO_FOLDER)))) { act_done(0, T(S_C_GONE)); return; }
  if (what == DO_FAVE) {
    fmt(head, sizeof head, "<?xml version=\"1.0\"?><d:propertyupdate" SPACES "><d:set><d:prop><oc:favorite>%d</oc:favorite></d:prop></d:set></d:propertyupdate>", act.flag);
    ok = ask_only(n, "PROPPATCH", at, IS_XML, head);
  } else if (what == DO_DELETE) ok = ask_only(n, "DELETE", at, "", 0) || n->status == 404;
  else if (what == DO_FOLDER || what == DO_RENAME) {
    int k = 0;                                         /* the folder it is, or will be, in */
    str_copy(to.path, sizeof to.path, i->path);
    if (what == DO_RENAME) { for (int c = 0; to.path[c]; c++) if (to.path[c] == '/') k = c; } else k = to.path[1] ? (int)strlen(to.path) : 0;
    if (!name_ok(act.name) || k + 2 + strlen(act.name) > sizeof to.path) str_copy(n->why, sizeof n->why, T(S_C_BAD_NAME));
    else {
      fmt(to.path + k, (int)sizeof to.path - k, "/%s", act.name);
      if (what == DO_FOLDER) ok = dav_path(at, sizeof at, user, to.path) && ask_only(n, "MKCOL", at, "", 0);
      else {
        server s;
        os_lock(LOCK_LOGIN); int there = cloud_server(&s, g_set.address, g_set.check); os_unlock(LOCK_LOGIN);
        k = fmt(head, sizeof head, "Overwrite: F\r\nDestination: %s://%s:%d", s.tls ? "https" : "http", s.host, s.port);
        if (s.port == (s.tls ? 443 : 80)) k = fmt(head, sizeof head, "Overwrite: F\r\nDestination: %s://%s", s.tls ? "https" : "http", s.host);
        k = put(head, sizeof head, k, s.base);
        if (there && k > 0 && dav_path(head + k, (int)sizeof head - k - 3, user, to.path)) { fmt(head + strlen(head), 3, "\r\n"); ok = ask_only(n, "MOVE", at, head, 0); }
      }
    }
  } else if (what == DO_LINK) ok = link_work(n, i, link, sizeof link);
  else if (what == DO_STATUS) {
    fmt(body, sizeof body, "{\"statusType\":\"%s\"}", STATES[act.flag < COUNT(STATES) ? act.flag : 0]);
    ok = ask_only(n, "PUT", STATUS "/status?format=json", "", body);
    if (ok && act.flag == STATUS_CLEAR) { ok = ask_only(n, "DELETE", STATUS "/message?format=json", "", 0); drive_text[0] = 0; }
    if (!ok && n->status == 404) str_copy(n->why, sizeof n->why, T(S_C_NO_STATUS));
    if (ok) { os_lock(LOCK_JOBS); me.status = act.flag < COUNT(STATES) ? act.flag : STATUS_ONLINE; os_unlock(LOCK_JOBS); }
  } else if (what == DO_DISMISS) {
    fmt(at, sizeof at, NOTICES "/%u?format=json", i->id);
    ok = ask_only(n, "DELETE", at, "", 0) || n->status == 404;
  } else if (what == DO_ACCOUNT) {
    static cloud_info c;
    server s;
    memset(&c, 0, sizeof c);
    if ((ok = read_me(n, 0, &c))) {
      os_lock(LOCK_LOGIN); if (cloud_server(&s, g_set.address, 1)) str_copy(c.server, sizeof c.server, s.host); os_unlock(LOCK_LOGIN);
      c.known = 1;
      os_lock(LOCK_JOBS); if (n->gen == login_gen) me = c; os_unlock(LOCK_JOBS);
    }
  }
  os_log("[cloud] action %d: %s, status %d", what, ok ? "done" : "failed", n->status);
  act_done(ok, ok ? link : n->why[0] ? n->why : T(S_C_BAD_ANSWER));
}

/* a film takes minutes: saving has a thread of its own, and the worker is not kept from the rest. One at a time: did.busy */
static u32 saved_kb;                                   /* of the files before this one */
static void tell_saved(u32 got) { os_lock(LOCK_JOBS); did.done = saved_kb + (got >> 10); if (did.whole < did.done) did.whole = did.done; os_unlock(LOCK_JOBS); }
static int save_over(net *n) { return save_stop || n->gen != login_gen; }
/* to: its name on the stick, with folders. 1: it is there. 0: this one cannot be saved, -1: nor can any other, now; *why */
static int save_file(net *n, const item *i, const char *to, const char **why)
{
  static char at[1500], said[200];
  static u8 part[32768];
  char head[160];
  u32 got = 0, kb = i->size >> 10, tries = 0, from, all;
  int done = 0, one = 0;                               /* one: it is only about this file */
  *why = 0;
  if (i->size_high) { *why = T(S_C_TOO_BIG); return 0; }
  if (!cloud_file_path(at, sizeof at, i)) { *why = T(S_C_GONE); return n->gen == login_gen ? 0 : -1; }
  os_file *f = os_stick_create(to, kb + 1);
  if (!f) { u32 room = os_stick_room(); *why = T(S_C_NO_STICK); return room > 256 && room - 256 > kb + 1 ? 0 : -1; }      /* there is room: then it is its name */
  while (!*why && !done) {                             /* a connection on the road breaks: it goes on where it was, if the file is still the same */
    int r = 0, len = 0;
    u32 began = got;
    if (got) len = fmt(head, sizeof head, "Range: bytes=%u-\r\nIf-Range: \"%s\"\r\n", got, i->etag);
    head[len] = 0;
    if (ask(n, "GET", at, head, 0) && (!got || (n->status == 206 && http_range(n->h, &from, &all) && from == got))) {
      while (!save_over(n) && (r = http_read(n->h, part, sizeof part, 20000)) > 0) {
        if ((u32)r > 0xFFFFFFFFu - got) { *why = T(S_C_TOO_BIG); one = 1; break; }
        if (!os_stick_write(f, part, (u32)r)) { *why = T(S_C_STICK_FAILED); break; }
        got += (u32)r;
        tell_saved(got);
      }
      if (!r && !*why && !save_over(n)) done = 1;
    } else if (n->status >= 200 && n->status != 401 && n->status != 502 && n->status != 503 && n->status != 504) { str_copy(said, sizeof said, n->why); *why = n->status < 300 ? T(S_N_LOST) : said; one = 1; }      /* it is another file now, or refused */
    else if (n->status == 401) { str_copy(said, sizeof said, n->why); *why = said; }
    if (save_over(n)) { *why = T(S_C_STOPPED); done = one = 0; }
    if (*why || done) break;
    http_close(n->h);
    tries = got > began ? 1 : tries + 1;
    if (tries > 5) *why = T(S_N_LOST);
    for (u32 k = 0; k < tries * 10 && !*why && !save_stop; k++) os_sleep(100);
  }
  if (!done) http_close(n->h);
  if (!os_stick_close(f, done) && done) { done = 0; *why = T(S_C_STICK_FAILED); }
  return done ? 1 : one ? 0 : -1;
}
typedef struct { item *a; int n, cap; const char *skip; } heap;
#define HEAP_MOST 5000                                 /* things in one folder, and folders that wait: 5 MB */
static int take_all(void *ctx, item *i)
{
  heap *h = ctx;
  if (h->skip && str_eq(i->path, h->skip)) return 1;
  if (h->n == h->cap) {
    int cap = h->cap ? h->cap * 2 : 32;
    item *a = h->n < HEAP_MOST ? os_alloc((size_t)cap * sizeof *a) : 0;
    if (!a) return 0;
    if (h->n) memcpy(a, h->a, (size_t)h->n * sizeof *a);
    os_free(h->a);
    h->a = a; h->cap = cap;
  }
  h->a[h->n++] = *i;
  return 1;
}
static int save_folder(net *n, const item *top, int *left, const char **why)      /* 1: all of it, but for *left files */
{
  static char said[200], folder[400];
  heap wait = { 0 };
  int base = 0, ok = 1;
  os_entry e;
  for (int k = 0; top->path[k]; k++) if (top->path[k] == '/' && top->path[k + 1]) base = k + 1;      /* its own name is the folder's on the stick */
  if (!top->path[0] || !top->path[1]) { *why = T(S_C_GONE); return 0; }
  if (!os_stick() || (!os_stick_there(top->path + base, &e) && os_stick_room() <= did.whole)) { *why = T(S_C_NO_STICK); return 0; }
  ok = take_all(&wait, (item *)top);
  while (ok && wait.n) {
    heap in = { .skip = folder };
    str_copy(folder, sizeof folder, wait.a[--wait.n].path);
    int listed = 0;
    for (u32 tries = 0; !listed && tries < 5 && !save_over(n); tries++) {
      if (tries) for (u32 k = 0; k < tries * 10 && !save_stop; k++) os_sleep(100);
      in.n = 0;
      listed = list_with(n, folder, take_all, &in);
      if (!listed && n->status >= 200) break;
    }
    if (!listed) { str_copy(said, sizeof said, save_over(n) ? T(S_C_STOPPED) : n->why); *why = said; ok = 0; }
    for (int k = 0; ok && k < in.n; k++) {
      item *i = &in.a[k];
      int r = 1;
      if (save_over(n)) { *why = T(S_C_STOPPED); ok = 0; break; }
      if (i->kind == K_FOLDER) { if (!take_all(&wait, i)) { *why = T(S_C_MEMORY); ok = 0; } continue; }
      /* saved before, as when it was stopped on the way: of the same size, and not changed since. A day more, as the car's clock and FAT know no time zones */
      if (!(os_stick_there(i->path + base, &e) && !e.folder && !i->size_high && e.bytes == i->size && (e.time > 0xFFFFFFFFu - 86400u || e.time + 86400u >= i->time))) r = save_file(n, i, i->path + base, why);
      if (r > 0) { saved_kb += i->size >> 10; os_lock(LOCK_JOBS); did.files++; os_unlock(LOCK_JOBS); }
      if (!r) { ++*left; *why = 0; }
      if (r < 0) ok = 0;
      tell_saved(0);
    }
    os_free(in.a);
  }
  if (!ok && !*why) *why = T(S_C_MEMORY);
  os_free(wait.a);
  return ok;
}
static void save_thread(void *unused)
{
  const char *why = 0;
  net *n = os_alloc(sizeof *n);
  int done = 0, left = 0, files = 1;
  char t[200] = "";
  (void)unused;
  saved_kb = 0;
  if (n && (n->h = http_new(&save_stop))) {
    n->gen = act.gen; n->saver = 1;
    if (!os_stick()) why = T(S_C_NO_STICK);
    else if (act.i.kind == K_FOLDER) { done = save_folder(n, &act.i, &left, &why); files = did.files; }
    else done = save_file(n, &act.i, act.i.name, &why) > 0;
    http_close(n->h);
  } else why = T(S_C_MEMORY);
  if (done && left) fmt(t, sizeof t, T(S_C_LEFT_OUT), left);
  os_log("[cloud] saved to the stick: %s, %d files, %d left out", done ? "yes" : "no", done || act.i.kind == K_FOLDER ? files : 0, left);
  if (done) { os_lock(LOCK_JOBS); did.done = did.whole; os_unlock(LOCK_JOBS); }      /* the sizes were rounded to kB, and some may be left out */
  act_done(done, done ? t : why);
  if (n) http_free(n->h);
  os_free(n);
}

/* ---- the worker ---- */
enum { JOB_FILL, JOB_CONNECT, JOB_PASSWORD, JOB_LOGOUT, JOB_SWITCH, JOB_ADD, JOB_ACT, JOB_DRIVE };
typedef struct { int what, gen, flag; page *p; char name[100], word[260]; } job;      /* gen: login_gen when it was put */
#define JOBS 16
static job jobs[JOBS];
static u32 jobs_in, jobs_out;
static int put_job(int what, page *p, int flag, const char *a, const char *b)
{
  os_lock(LOCK_JOBS);
  int ok = jobs_in - jobs_out < JOBS;
  if (ok) {
    job *j = &jobs[jobs_in++ % JOBS];
    j->what = what; j->p = p; j->gen = login_gen; j->flag = flag;
    str_copy(j->name, sizeof j->name, a ? a : ""); str_copy(j->word, sizeof j->word, b ? b : "");
  } else { os_log("[cloud] too much to do at once, job %d is dropped", what); if (p) p->busy = 0; }
  os_unlock(LOCK_JOBS);
  return ok;
}
static void find_transcoder(net *n)
{
  n->gen = login_gen;
  u8 *t = ask_all(n, "GET", "/index.php/apps/memories/api/config", "", 0, 1u << 20);
  if (!t && n->status < 0) return;                     /* asked again later */
  jv off = t ? json_key(json((char *)t, (u32)strlen((char *)t)), "vod_disable") : (jv) { 0, 0 };
  int on = off.p && *off.p == 'f';
  os_free(t);
  vod = on; vod_gen = n->gen;
  os_log("[cloud] films through the server: %s", on ? "yes" : "no");
}
static void work(net *n, job *j)
{
  n->gen = j->gen; n->as = 0; n->secret = 0;
  if (j->what == JOB_FILL) fill_work(n, j->p);
  else if (j->what == JOB_CONNECT) connect_work(n, j->flag, j->gen);
  else if (j->what == JOB_PASSWORD) password_work(n, j->flag, j->gen, j->name, j->word);
  else if (j->what == JOB_SWITCH) { n->gen = login_gen; switch_work(n, j->flag); }
  else if (j->what == JOB_ADD) { n->gen = login_gen; add_work(n); }
  else if (j->what == JOB_ACT) act_work(n, j->flag);
  else if (j->gen != login_gen) { os_log("[cloud] what was meant for the one before is not sent"); if (j->what == JOB_DRIVE) drive_busy = 0; }
  else if (j->what == JOB_DRIVE) drive_work(n, j->flag);
  else logout_work(n);
}
static void worker(void *unused)
{
  static job now;
  static net n;
  u32 idle = 0;
  n.h = http_new(0);
  if (n.h) http_wait(n.h, 30000);                      /* a small server may think that long about a search */
  (void)unused;
  while (n.h) {
    int any;
    os_lock(LOCK_JOBS);
    if ((any = jobs_in != jobs_out)) { now = jobs[jobs_out % JOBS]; memset(&jobs[jobs_out++ % JOBS], 0, sizeof now); }
    os_unlock(LOCK_JOBS);
    if (any) { work(&n, &now); memset(&now, 0, sizeof now); idle = 0; continue; }
    if (idle == 3 && login_state == LOGIN_IN && vod_gen != login_gen) { n.as = 0; find_transcoder(&n); }
    if (++idle == 330) http_close(n.h);                /* ten seconds: the car's leave to be online is given back then */
    os_sleep(30);
  }
}
void cloud_start(void) { login_state = g_set.token[0] ? LOGIN_IN : LOGIN_NONE; os_thread("cloud", worker, 0); }
void cloud_fill(page *p) { p->busy = 1; put_job(JOB_FILL, p, 0, 0, 0); }
static int new_turn(int state)
{
  os_lock(LOCK_LOGIN);
  int t = ++turn;
  login_stop = 1;
  if (state >= 0) login_state = state;
  os_unlock(LOCK_LOGIN);
  return t;
}
void cloud_cancel(void) { new_turn(g_set.token[0] && expired != login_gen && str_eq(g_set.address, token_for) ? LOGIN_IN : LOGIN_NONE); }
void cloud_connect(void) { if (!login_switching && !put_job(JOB_CONNECT, 0, new_turn(LOGIN_WORKING), 0, 0)) cloud_cancel(); }
void cloud_password(const char *n, const char *p) { if (!login_switching && !put_job(JOB_PASSWORD, 0, new_turn(LOGIN_WORKING), n, p)) cloud_cancel(); }
void cloud_logout(void) { new_turn(LOGIN_WORKING); put_job(JOB_LOGOUT, 0, 0, 0, 0); }
void cloud_switch(int other) { new_turn(-1); login_switching = 1; if (!put_job(JOB_SWITCH, 0, other, 0, 0)) login_switching = 0; }
void cloud_add(void) { new_turn(-1); login_switching = 1; if (!put_job(JOB_ADD, 0, 0, 0, 0)) login_switching = 0; }

static void act_begin(int what, const item *i, const char *name, int flag)
{
  os_lock(LOCK_JOBS);
  int free = !did.busy;
  if (free) {
    memset(&act, 0, sizeof act);
    if (i) act.i = *i;
    if (name) str_copy(act.name, sizeof act.name, name);
    if (name && strlen(name) >= sizeof act.name) act.name[0] = 0;      /* too long: refused, not cut */
    act.flag = flag; act.gen = login_gen;
    did.what = what; did.busy = 1; did.ok = 0; did.done = 0; did.files = 0; did.text[0] = 0;
    did.whole = what == DO_SAVE ? i->size_high << 22 | i->size >> 10 : 0;
  }
  os_unlock(LOCK_JOBS);
  if (!free) { os_log("[cloud] action %d has to wait for another one", what); return; }
  if (what == DO_SAVE) { save_stop = 0; os_thread("save", save_thread, 0); }
  else if (!put_job(JOB_ACT, 0, what, 0, 0)) act_done(0, T(S_N_LOST));
}
void cloud_fave(const item *i, int on) { act_begin(DO_FAVE, i, 0, on != 0); }
void cloud_delete(const item *i) { act_begin(DO_DELETE, i, 0, 0); }
void cloud_link(const item *i) { act_begin(DO_LINK, i, 0, 0); }
void cloud_status(int which) { act_begin(DO_STATUS, 0, 0, which); }
void cloud_dismiss(const item *i) { act_begin(DO_DISMISS, i, 0, 0); }
void cloud_save(const item *i) { act_begin(DO_SAVE, i, 0, 0); }
void cloud_new_folder(const char *in, const char *name) { static item i; str_copy(i.path, sizeof i.path, in[0] ? in : "/"); act_begin(DO_FOLDER, &i, name, 0); }
void cloud_rename(const item *i, const char *name) { act_begin(DO_RENAME, i, name, 0); }
void cloud_account(void) { act_begin(DO_ACCOUNT, 0, 0, 0); }
void cloud_do_cancel(void) { save_stop = 1; }

void cloud_driving(int moving)
{
  static int was = -1;
  static u32 since;
  u32 now = os_ticks();
  if (moving != was) { was = moving; since = now; }
  if (login_state != LOGIN_IN || drive_busy) return;
  int on = g_set.drive_status && moving && now - since >= (u32)cloud_drive_on, off = !g_set.drive_status || (!moving && now - since >= (u32)cloud_drive_off);
  if (on ? drive_done && now - drive_at < 45 * 60000u : !off || !(drive_text[0] || drive_done)) return;
  static int tried;
  if (tried && now - drive_at < (u32)cloud_drive_on) return;      /* the server was not reached, or the switch goes to and fro */
  tried = 1; drive_busy = 1;
  if (!put_job(JOB_DRIVE, 0, on, 0, 0)) drive_busy = 0;
}
