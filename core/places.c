/* places.c - see places.h. places.txt: a line for each, the oldest first; last.bin: the queue around what played last. */
#include "places.h"
#include "os.h"
#define MOST 200
#define WINDOW 40                                      /* of the queue */
typedef struct { u32 a, b, at; } place;
static place all[MOST];
static int count, fresh;                               /* fresh: not written yet */
static struct { u32 magic, bytes, a, b; int count, at; } head;      /* a, b: whose it is */
static item *queue;                                    /* WINDOW of them */
static u32 last_id, last_ms, saved;
#define MAGIC 0x31545351u

static void mix(u32 *a, u32 *b, const char *s) { for (; *s; s++) { *a = (*a ^ (u8)*s) * 16777619u; *b = (*b + (u8)*s) * 2654435761u; *b ^= *b >> 15; } *a = (*a ^ 255) * 16777619u; }
static int from_stick(const item *i) { return i->path[0] == 'u'; }
static void whose(u32 *a, u32 *b) { *a = 2166136261u; *b = 77; os_lock(LOCK_LOGIN); mix(a, b, g_set.address); mix(a, b, g_set.user); os_unlock(LOCK_LOGIN); }
static place key(const item *i) { place k = { 2166136261u, 77, 0 }; if (!from_stick(i)) whose(&k.a, &k.b); mix(&k.a, &k.b, i->path); return k; }
static int find(const place *k) { for (int i = 0; i < count; i++) if (all[i].a == k->a && all[i].b == k->b) return i; return -1; }

u32 place_of(const item *i) { place k = key(i); int n = find(&k); return n < 0 ? 0 : all[n].at; }
static void put_away(const place *k)                   /* at 0: only takes it out */
{
  int n = find(k);
  if (n >= 0 && n == count - 1 && all[n].at == k->at) return;
  if (n < 0 && !k->at) return;
  if (n < 0 && count == MOST) n = 0;
  if (n >= 0) { memmove(all + n, all + n + 1, (size_t)(count - n - 1) * sizeof *all); count--; }
  if (k->at) all[count++] = *k;
  fresh = 1;
}
void place_keep(const item *i, u32 at, u32 of)
{
  place k = key(i);
  k.at = at;
  if (i->kind == K_DOC) { if (at + 1 >= of) k.at = 0; }
  else if (at < 10000 || !of || at + (i->kind == K_VIDEO ? 30000u : 10000u) >= of) k.at = 0;
  put_away(&k);
}

static void write_queue(void)
{
  u32 n = (u32)sizeof head + (u32)head.count * (u32)sizeof *queue;
  u8 *t = os_alloc(n);
  if (!t) return;
  memcpy(t, &head, sizeof head); memcpy(t + sizeof head, queue, (size_t)head.count * sizeof *queue);
  os_save("last.bin", t, n);
  os_free(t);
}
void last_keep(const item *q, int n, int at)
{
  int from = at - WINDOW / 4;
  if (n < 1 || at < 0 || at >= n || (!queue && !(queue = os_alloc(WINDOW * sizeof *queue)))) return;
  if (from > n - WINDOW) from = n - WINDOW;
  if (from < 0) from = 0;
  head.magic = MAGIC; head.bytes = sizeof *queue; head.count = n - from < WINDOW ? n - from : WINDOW; head.at = at - from;
  whose(&head.a, &head.b);
  memcpy(queue, q + from, (size_t)head.count * sizeof *queue);
  last_id = queue[head.at].id; last_ms = 0; fresh = 1;
  write_queue();
}
void last_at(const item *now, u32 ms)
{
  if (!head.count || (now->id == last_id && ms / 1000 == last_ms / 1000)) return;
  for (int i = 0; i < head.count; i++) if (queue[i].id == now->id && str_eq(queue[i].path, now->path)) { head.at = i; last_id = now->id; last_ms = ms; fresh = 1; return; }
}
int last_there(item *i)
{
  u32 a, b;
  if (!head.count) return 0;
  whose(&a, &b);
  if (!from_stick(&queue[head.at]) && (a != head.a || b != head.b || !g_set.token[0])) return 0;
  *i = queue[head.at];
  return 1;
}
int last_queue(item *q, int most, int *at, u32 *ms)
{
  static item i;
  if (!last_there(&i)) return 0;
  int n = head.count < most ? head.count : most, who = cloud_who();
  if (head.at >= n) return 0;
  memcpy(q, queue, (size_t)n * sizeof *q);
  for (int k = 0; k < n; k++) q[k].who = from_stick(&q[k]) ? 0 : who;      /* the number it had is of another run of the app */
  *at = head.at; *ms = last_ms;
  return n;
}

void places_save(int now)
{
  if (!fresh || (!now && saved && os_ticks() - saved < 20000)) return;
  enum { CAP = MOST * 36 + 100 };
  char *t = os_alloc(CAP);
  if (!t) return;
  int n = fmt(t, CAP, "last %u %u\r\n", last_id, last_ms);
  for (int i = 0; i < count; i++) n += fmt(t + n, CAP - n, "%u %u %u\r\n", all[i].a, all[i].b, all[i].at);
  n += fmt(t + n, CAP - n, "end\r\n");
  if (!os_save("places.txt", t, (u32)n)) os_log("[places] cannot be saved");
  os_free(t);
  fresh = 0; saved = os_ticks() | 1;
}
static u32 number(const char **p) { u32 v = 0; while (**p == ' ') (*p)++; while (**p >= '0' && **p <= '9') v = v * 10 + (u32)(*(*p)++ - '0'); return v; }
static int read_places(const char *file)               /* 0: not all of it is there, as after the car was switched off meanwhile */
{
  u32 n = 0;
  char *t = (char *)os_load(file, &n);
  int whole = 0;
  count = 0; last_id = last_ms = 0;
  for (const char *p = t; p && *p; ) {
    if (!str_find(p, "end")) { whole = 1; break; }
    if (!str_find(p, "last ")) { p += 5; last_id = number(&p); last_ms = number(&p); }
    else { place k; k.a = number(&p); k.b = number(&p); k.at = number(&p); if (k.at && count < MOST) all[count++] = k; }
    while (*p && *p != '\n') p++;
    while (*p == '\n' || *p == '\r') p++;
  }
  os_free(t);
  if (!whole) count = 0;
  return whole;
}
static int ended(const char *s, int cap) { for (int i = 0; i < cap; i++) if (!s[i]) return 1; return 0; }
void places_load(void)
{
  u32 n = 0;
  if (!read_places("places.txt")) read_places("places.txt.new");
  u8 *t = os_load("last.bin", &n);
  if (!t) t = os_load("last.bin.new", &n);
  if (t && n > sizeof head) {
    memcpy(&head, t, sizeof head);
    int ok = head.magic == MAGIC && head.bytes == sizeof *queue && head.count > 0 && head.count <= WINDOW && head.at >= 0 && head.at < head.count && n == sizeof head + (u32)head.count * sizeof *queue && (queue || (queue = os_alloc(WINDOW * sizeof *queue)));
    if (ok) memcpy(queue, t + sizeof head, (size_t)head.count * sizeof *queue);
    for (int i = 0; ok && i < head.count; i++) { item *q = &queue[i]; ok = ended(q->path, sizeof q->path) && ended(q->name, sizeof q->name) && ended(q->sub, sizeof q->sub) && ended(q->etag, sizeof q->etag) && (q->kind == K_SONG || q->kind == K_VIDEO); }
    if (!ok) memset(&head, 0, sizeof head);
    int at = -1;
    for (int i = 0; i < head.count; i++) if (queue[i].id == last_id) at = i;
    if (at >= 0) head.at = at; else last_ms = 0;
  }
  os_free(t);
  os_log("[places] %d kept, something played last: %s", count, head.count ? "yes" : "no");
}
void places_forget(void)
{
  memset(&head, 0, sizeof head); if (queue) memset(queue, 0, WINDOW * sizeof *queue);
  count = 0; last_id = last_ms = 0; fresh = 1;
  os_save("last.bin", "", 0); places_save(1);
}
