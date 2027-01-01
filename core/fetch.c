/* fetch.c - see fetch.h.
 *
 * The fetcher always wants the first byte that is missing from the reader's place on, and asks for a range from there whenever its connection
 * does not stand just there: at the start, after a jump, and after the connection was lost. So all three are the same thing. */
#include "fetch.h"
#include "media.h"

#define BLOCK 65536u
#define ROOM 224                                       /* 14 MB: a minute of a film at 2 Mbit/s, or two or three songs */
#define BEHIND 12u                                     /* blocks that stay behind the reader's place while there is need for others, for going back a little */
#define UNKNOWN 0xFFFFFFFFu
#define GIVE_UP 6
typedef struct { u32 file, size, start, gap; int server, dead, tries, who, most; u32 ms; item i; } source;      /* file: a number, 0 none. gap: no block is missing between start and it */
static struct { u32 file, no, have; } block[ROOM];
static u8 *room;
static int blocks;
/* LOCK_FETCH */
static source cur, nxt;
static u32 serial, from, retry_at, hungry, came;
static volatile int quit;                              /* what the fetcher is at is not wanted any more */
static char why[200];
static struct { int known; u32 ms, length; } stream;   /* of cur, through the server */

int item_on_stick(const item *i) { return !memcmp(i->path, STICK_PATH, sizeof STICK_PATH - 1); }
int item_same(const item *a, const item *b) { return str_eq(a->path, b->path) && str_eq(a->etag, b->etag) && a->size == b->size && a->time == b->time; }

/* ---- the blocks, with the lock ---- */
static int find(u32 file, u32 no) { for (int k = 0; k < blocks; k++) if (block[k].file == file && block[k].no == no) return k; return -1; }
static u32 full(const source *s, u32 no) { u32 left = s->size - no * BLOCK; return left < BLOCK ? left : BLOCK; }
/* the first byte missing from `at` on; UNKNOWN: none is, up to the end or `most` blocks */
static u32 missing(source *s, u32 at, u32 most)
{
  u32 first = at / BLOCK, no = first;
  if (s->gap && first >= s->start && first <= s->gap) no = s->gap; else s->start = first;
  for (; no * (u64)BLOCK < s->size && no < first + most; no++) {
    int k = find(s->file, no);
    if (k < 0 || block[k].have < full(s, no)) { s->gap = no; return no * BLOCK + (k < 0 ? 0 : block[k].have); }
  }
  s->gap = no;
  return UNKNOWN;
}
/* a place for a block, in the order in which others are least needed. -1: all are */
static int place(const source *s, u32 no)
{
  int best = -1;
  u32 score = 0, here = from / BLOCK, mine = s->file == cur.file;
  for (int k = 0; k < blocks; k++) {
    u32 f = block[k].file, n = block[k].no, v = 0;
    if (!f || (f != cur.file && f != nxt.file)) v = UNKNOWN;
    else if (f == cur.file) { if (n < here) v = 0x20000000u + (here - n); else if (mine && n > no) v = n - no; }
    else if (mine) v = 0x10000000u + n;
    if (v > score) { score = v; best = k; }
  }
  if (best >= 0) { block[best].file = s->file; block[best].no = no; block[best].have = 0; }
  return best;
}

/* ---- the connection. Only the fetcher's ---- */
static struct { int open; u32 file, at; os_file *stick; char of[sizeof ((item *)0)->path]; } line;
static http *net;
static struct { hls list; char name[200], client[36]; item i; int most, ready, part; u32 done; } film;      /* part: -1 the init. done: bytes of it */
static void hang_up(void) { if (line.stick) os_stick_close(line.stick, 1); line.stick = 0; if (net && line.open) http_close(net); line.open = 0; line.file = 0; }

enum { FAIL_AGAIN = 0, FAIL_FOR_GOOD = -1, FINE = 1 };
static int fail(int how, int text) { str_copy(why, sizeof why, T(text)); return how; }      /* why: read by others only through fetch_error, a torn text for a moment does no harm */
static int fail_status(int status)
{
  if (status < 0) { str_copy(why, sizeof why, http_error(net)); return FAIL_AGAIN; }
  os_log("[fetch] the server says %d", status);
  if (status == 401 || status == 403) return fail(FAIL_FOR_GOOD, P_DENIED);
  if (status == 404 || status == 410) return fail(FAIL_FOR_GOOD, P_GONE);
  if (status == 416) return fail(FAIL_FOR_GOOD, P_CHANGED);
  fmt(why, sizeof why, T(P_SERVER_ERROR), status);
  return status >= 500 || status == 408 || status == 409 || status == 423 || status == 429 ? FAIL_AGAIN : FAIL_FOR_GOOD;
}
static int skip(u32 n)                                 /* a server that begins at the beginning all the same */
{
  static u8 bin[8192];
  u32 t = os_ticks();
  while (n) {
    int r = http_read(net, bin, n < sizeof bin ? n : sizeof bin, 1000);
    if (r == 0 || r == -1 || (r == -2 && os_ticks() - t > 25000)) return fail(FAIL_AGAIN, P_LOST);
    if (r > 0) { n -= (u32)r; t = os_ticks(); }
  }
  return FINE;
}
static int sign_in(const source *s, server *to, char *headers, int cap)
{
  if (!cloud_login(to, headers, cap) || cloud_who() != s->who) return fail(FAIL_FOR_GOOD, P_LOST);
  return FINE;
}
static int ask_file(source *s, u32 at, u32 *size)
{
  static server to;
  static char path[1300], headers[700];
  u32 first = 0, all = 0;
  int e = sign_in(s, &to, headers, 600);
  if (e != FINE) return e;
  if (!cloud_file_path(path, sizeof path, &s->i)) return fail(FAIL_FOR_GOOD, P_GONE);
  int n = (int)strlen(headers);
  fmt(headers + n, (int)sizeof headers - n, "Range: bytes=%u-\r\n", at);
  http_wait(net, 20000);
  int status = http_ask(net, &to, "GET", path, headers, 0);
  if (status == 206) { if (!http_range(net, &first, &all) || first != at) return fail(FAIL_AGAIN, P_LOST); }
  else if (status == 200) all = http_length(net);
  else if (status == 416 && at && at == s->size) { *size = at; return FINE; }
  else return fail_status(status);
  if (all) *size = all;
  if (status == 200 && at) { os_log("[fetch] the server does not give parts: %u kB are read once more", at >> 10); return skip(at); }
  return FINE;
}

/* ---- through the server's transcoder: a list of qualities, a list of parts, and the parts one after the other ---- */
static char *get_list(source *s, const char *name, u32 *n, int *e)
{
  static server to;
  static char path[1300], headers[600];
  int status = 0;
  if ((*e = sign_in(s, &to, headers, sizeof headers)) != FINE) return 0;
  if (!cloud_transcode_path(path, sizeof path, &s->i, film.client, name)) { *e = fail(FAIL_FOR_GOOD, P_BAD_FILM); return 0; }
  http_wait(net, 40000);
  char *t = (char *)http_all(net, &to, "GET", path, headers, 0, 4u << 20, n, &status);
  if (!t) *e = status >= 200 && status < 300 ? fail(FAIL_AGAIN, P_LOST) : fail_status(status);
  return t;
}
static int get_lists(source *s)
{
  u32 n = 0;
  int e = FINE;
  if (film.ready && film.most == s->most && item_same(&film.i, &s->i)) return FINE;
  hls_free(&film.list); film.ready = 0;
  if (!film.client[0] || !item_same(&film.i, &s->i)) { u8 r[16]; os_random(r, sizeof r); for (int i = 0; i < 16; i++) fmt(film.client + 2 * i, 3, "%02x", (u32)r[i]); }
  film.i = s->i;
  char *t = get_list(s, "", &n, &e);
  if (!t) return e;
  int any = hls_pick(t, n, s->most, film.name, sizeof film.name);
  os_free(t);
  if (!any) return fail(FAIL_FOR_GOOD, P_TOO_LARGE);
  if (!(t = get_list(s, film.name, &n, &e))) return e;
  if (!hls_read(&film.list, t, n)) { hls_free(&film.list); return fail(FAIL_FOR_GOOD, P_BAD_FILM); }
  film.most = s->most; film.ready = 1;
  os_log("[fetch] the server's film: %u parts, %u s, %s", film.list.count, film.list.length / 1000, film.list.init[0] ? "MP4" : "MPEG-TS");
  return FINE;
}
static int ask_part(source *s, u32 at)
{
  static server to;
  static char path[1300], headers[600], name[200];
  int e = get_lists(s);
  if (e != FINE) return e;
  if (!at) {                                           /* the stream begins: which part has the time that is wanted? */
    int k = 0;
    while ((u32)k + 1 < film.list.count && film.list.part[k + 1].ms <= s->ms) k++;
    film.part = k; film.done = 0;
    os_lock(LOCK_FETCH);
    if (cur.file == s->file) { stream.ms = film.list.part[k].ms; stream.length = film.list.length; stream.known = 1; }
    os_unlock(LOCK_FETCH);
    if (film.list.init[0]) film.part = -1 - k;         /* the init first, then part k */
  }
  if (film.part < 0) str_copy(name, sizeof name, film.list.init); else if (!hls_name(&film.list, (u32)film.part, name, sizeof name)) return fail(FAIL_FOR_GOOD, P_BAD_FILM);
  if ((e = sign_in(s, &to, headers, sizeof headers)) != FINE) return e;
  if (!cloud_transcode_path(path, sizeof path, &s->i, film.client, name)) return fail(FAIL_FOR_GOOD, P_BAD_FILM);
  http_wait(net, 60000);                               /* the first part is made while we wait */
  int status = http_ask(net, &to, "GET", path, headers, 0);
  if (status != 200) { if (!at) film.ready = 0; return fail_status(status); }      /* the lists may be from before the server was brought up to date */
  return film.done ? skip(film.done) : FINE;
}

/* ---- the thread ---- */
static int step(void)
{
  static source job;                                   /* what the lock is not held for */
  source *s = &cur;
  int slot = -1;
  u32 at = UNKNOWN, now = os_ticks();
  os_lock(LOCK_FETCH);
  if (quit) { quit = 0; os_unlock(LOCK_FETCH); hang_up(); return 1; }
  if (cur.file && !cur.dead && (int)(now - retry_at) >= 0) {
    at = missing(&cur, from, (u32)blocks - BEHIND);
    if (at == UNKNOWN && nxt.file && !nxt.dead && !cur.server && (cur.gap + 1) * (u64)BLOCK > cur.size) { s = &nxt; at = missing(&nxt, 0, (u32)blocks); }
  }
  if (at != UNKNOWN) { slot = find(s->file, at / BLOCK); if (slot < 0) slot = place(s, at / BLOCK); }
  if (slot >= 0) job = *s;
  os_unlock(LOCK_FETCH);
  if (slot < 0) return 0;

  u32 size = job.size, n = BLOCK - at % BLOCK;
  int r = 0, e = FINE, stick = item_on_stick(&job.i);
  if (n > 16384) n = 16384;
  if (size != UNKNOWN && n > size - at) n = size - at;
  if (stick) {
    if (line.file != job.file) hang_up();
    if (!line.stick) { line.stick = os_stick_open(job.i.path + sizeof STICK_PATH - 1); line.file = job.file; }
    r = line.stick ? os_stick_read(line.stick, at, room + (u32)slot * BLOCK + at % BLOCK, n) : -1;
    if (r < 0) e = fail(FAIL_FOR_GOOD, P_NO_STICK);
    else if (!r) size = at;
  } else {
    if (!line.open || line.file != job.file || line.at != at) {
      hang_up();
      e = job.server ? ask_part(&job, at) : ask_file(&job, at, &size);
      if (e == FINE) { line.open = 1; line.file = job.file; line.at = at; } else http_close(net);
      if (e == FINE && size != UNKNOWN && at >= size) n = 0;
      else if (size != UNKNOWN && n > size - at) n = size - at;
    }
    for (u32 t = os_ticks(); e == FINE && n && (r = http_read(net, room + (u32)slot * BLOCK + at % BLOCK, n, 1000)) == -2; )
      if (os_ticks() - t >= 25000 || quit) break;      /* silent for so long: another connection may do better, and what is there goes on playing */
    if (e == FINE && r == 0 && job.server) {           /* the end of a part */
      film.part = film.part < 0 ? -1 - film.part : film.part + 1; film.done = 0;
      http_done(net); line.open = 0;
      if ((u32)film.part >= film.list.count) size = at;
    } else if (e == FINE && r <= 0 && n) {
      if (r == 0 && size == UNKNOWN) size = at;
      else e = fail(FAIL_AGAIN, P_LOST);
    }
  }
  if (e != FINE && !stick) hang_up();
  if (r > 0) { line.at = at + (u32)r; if (job.server) film.done += (u32)r; }
  if (job.server && e == FINE && !line.open) line.at = at;      /* ask_part goes on by film.part, at whatever byte of the stream */

  os_lock(LOCK_FETCH);
  s = cur.file == job.file ? &cur : nxt.file == job.file ? &nxt : 0;
  if (s && !quit) {
    if (e == FINE && size != s->size) {
      if (s->size != UNKNOWN && s->size && at) { fail(0, P_CHANGED); s->dead = 1; } else s->size = size;
    }
    if (r > 0 && e == FINE && !s->dead) {
      block[slot].have += (u32)r; came += (u32)r;
      s->tries = 0;
      if (s == &cur) why[0] = 0;
    }
    if (e != FINE) {
      s->tries++;
      if (e == FAIL_FOR_GOOD || (s == &cur && s->tries > GIVE_UP && now - hungry < 90000 && hungry)) s->dead = 1;
      retry_at = os_ticks() + (s->tries < 2 ? 700 : s->tries < 6 ? 2500u * (u32)s->tries : 15000);
      os_log("[fetch] try %d failed%s", s->tries, s->dead ? ", given up" : "");
      if (s == &nxt) { why[0] = 0; retry_at = os_ticks() + 700; if (s->tries > 2) s->dead = 1; }
    }
  }
  os_unlock(LOCK_FETCH);
  return 1;
}
static void fetcher(void *unused)
{
  (void)unused;
  while (!(net = http_new(&quit))) os_sleep(1000);
  for (;;) if (!step()) os_sleep(20);
}

/* ---- the reader's side ---- */
static int memory(void)
{
  if (room) return 1;
  for (int k = ROOM; k >= 48 && !room; k = k * 3 / 4) if ((room = os_alloc((size_t)k * BLOCK))) blocks = k;
  if (blocks && blocks < ROOM) os_log("[fetch] the unit gives only %u kB to fetch ahead into", (u32)blocks * (BLOCK >> 10));
  return room != 0;
}
static void begin(source *s, const item *i, int server)
{
  memset(s, 0, sizeof *s);
  s->i = *i; s->server = server; s->who = cloud_who(); s->file = ++serial;
  s->size = server || !i->size ? UNKNOWN : i->size;
}
int fetch_open(const item *i)
{
  if (!memory()) return 0;
  os_lock(LOCK_FETCH);
  if (cur.file && !cur.server && item_same(&cur.i, i) && cur.who == cloud_who()) { cur.dead = cur.tries = 0; }
  else {
    if (nxt.file && item_same(&nxt.i, i) && nxt.who == cloud_who()) { cur = nxt; cur.dead = cur.tries = 0; nxt.file = 0; }
    else begin(&cur, i, 0);
    if (line.file != cur.file) quit = 1;
    from = 0;
  }
  why[0] = 0; retry_at = os_ticks(); hungry = 0;
  os_unlock(LOCK_FETCH);
  return 1;
}
int fetch_open_server(const item *i, u32 ms, int most)
{
  if (!memory()) return 0;
  os_lock(LOCK_FETCH);
  begin(&cur, i, 1);
  cur.ms = ms; cur.most = most; stream.known = 0;
  quit = 1; from = 0; why[0] = 0; retry_at = os_ticks(); hungry = 0;
  os_unlock(LOCK_FETCH);
  return 1;
}
int fetch_server_at(u32 *ms, u32 *length) { os_lock(LOCK_FETCH); int r = stream.known; *ms = stream.ms; *length = stream.length; os_unlock(LOCK_FETCH); return r; }
void fetch_close(void) { os_lock(LOCK_FETCH); cur.file = nxt.file = 0; quit = 1; why[0] = 0; os_unlock(LOCK_FETCH); }
void fetch_next(const item *i)
{
  os_lock(LOCK_FETCH);
  if (!i || !cur.file || cur.server) nxt.file = 0;
  else if (item_same(i, &cur.i)) nxt.file = 0;
  else if (!nxt.file || !item_same(i, &nxt.i)) begin(&nxt, i, 0);
  os_unlock(LOCK_FETCH);
}
int fetch_get(u32 at, u8 *p, u32 n)
{
  u32 got = 0;
  int r;
  os_lock(LOCK_FETCH);
  if (n > BLOCK) n = BLOCK;                            /* the lock is not held for long */
  while (got < n) {
    u32 in = (at + got) % BLOCK;
    int k = find(cur.file, (at + got) / BLOCK);
    if (k < 0 || block[k].have <= in) break;
    u32 m = block[k].have - in < n - got ? block[k].have - in : n - got;
    memcpy(p + got, room + (u32)k * BLOCK + in, m);
    got += m;
  }
  if (got) r = (int)got;
  else if (!cur.file) r = -1;
  else if (at >= cur.size) r = 0;
  else if (cur.dead) r = -1;
  else { r = -2; hungry = os_ticks() | 1; }
  os_unlock(LOCK_FETCH);
  return r;
}
void fetch_from(u32 at) { os_lock(LOCK_FETCH); from = at; os_unlock(LOCK_FETCH); }
u32 fetch_reach(void) { return ((u32)blocks - BEHIND - 2) * BLOCK; }
int fetch_rest(void) { os_lock(LOCK_FETCH); int r = !cur.file || missing(&cur, from, (u32)blocks - BEHIND) == UNKNOWN; os_unlock(LOCK_FETCH); return r; }
u32 fetch_ahead(void)
{
  os_lock(LOCK_FETCH);
  u32 m = cur.file ? missing(&cur, from, (u32)blocks) : from;
  if (m == UNKNOWN) { u64 e = cur.gap * (u64)BLOCK; m = e > cur.size ? cur.size : (u32)e; }
  m = m > from ? m - from : 0;
  os_unlock(LOCK_FETCH);
  return m;
}
u32 fetch_size(void) { os_lock(LOCK_FETCH); u32 r = cur.size; os_unlock(LOCK_FETCH); return r; }
const char *fetch_error(void) { os_lock(LOCK_FETCH); const char *r = cur.dead || cur.tries > 1 ? why : ""; os_unlock(LOCK_FETCH); return r; }
u32 fetch_count(void) { return came; }
void fetch_start(void) { os_thread("fetch", fetcher, 0); }
