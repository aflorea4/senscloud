/* art.c - see art.h */
#include "art.h"
#include "photo.h"

static void *again(void *p, size_t old, size_t n)
{
  void *q = os_alloc(n);
  if (q && p) memcpy(q, p, old < n ? old : n);
  if (q) os_free(p);
  return q;
}
#define STBI_MALLOC os_alloc
#define STBI_FREE os_free
#define STBI_REALLOC_SIZED again
#define STBI_ASSERT(x) ((void)0)
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_MAX_DIMENSIONS 2048
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_FAILURE_STRINGS
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "../third_party/stb/stb_image.h"

enum { ART_PAGE = 3 };                                 /* a size, too: a page of a PDF, in the places for whole pictures */
enum { EMPTY, WANTED, COMING, COME, THERE, NOTHING };  /* COME: decoded, not with OpenGL yet. NOTHING: it cannot be had */
enum { COVERS = ART_SLOTS - 5, FULLS = ART_SLOTS - 3 };      /* the slots from here on are for covers, and for whole pictures: a large one takes 3 MB */
static struct { item of; int size, state, w, h, stale, ahead; u32 used, since, tint; u8 *rgb; art_piece z; } slots[ART_SLOTS];      /* stale: it is another user's by now */
static struct { u32 id, size, until; } bad[100];       /* what could not be had, so that it is not asked for each time it is scrolled past. until: 0, or when to try again */
static int bad_at;
volatile int art_news;

static int is_bad(u32 id, int size, u32 now)
{
  for (int i = 0; i < (int)(sizeof bad / sizeof *bad); i++) if (bad[i].id == id && bad[i].size == (u32)size + 1) {
    if (bad[i].until && (int)(now - bad[i].until) > 0) { bad[i].size = 0; return 0; }
    return 1;
  }
  return 0;
}
int art_get(const item *it, int size, u32 ticks, u32 *since, float *aspect, int *failed)
{
  int from = size == ART_SMALL ? 0 : size == ART_COVER ? COVERS : FULLS, end = size == ART_SMALL ? COVERS : size == ART_COVER ? FULLS : ART_SLOTS, free = -1, found = -1, r = -1;
  *since = 0;
  *aspect = 1;
  *failed = 0;
  if (!it->preview || !it->id) { *failed = 1; return -1; }
  os_lock(LOCK_ART);
  for (int i = from; i < end; i++) {
    if (slots[i].state != EMPTY && !slots[i].stale && slots[i].size == size && slots[i].of.id == it->id && str_eq(slots[i].of.etag, it->etag)) { found = i; break; }
    if (slots[i].state == COMING || slots[i].state == COME) continue;
    if (slots[i].state == EMPTY) { if (free < 0 || slots[free].state != EMPTY) free = i; }
    else if (ticks - slots[i].used > 200 && (free < 0 || (slots[free].state != EMPTY && (int)(slots[i].used - slots[free].used) < 0))) free = i;      /* the one not seen for longest */
  }
  if (found >= 0) {
    slots[found].used = ticks;
    if (slots[found].state == THERE) { r = found; *since = slots[found].since; *aspect = (float)slots[found].w / (float)slots[found].h; }
    if (slots[found].state == NOTHING) { *failed = 1; if (!is_bad(it->id, size, ticks)) slots[found].state = EMPTY; }
  } else if ((!g_set.thumbs && size != ART_FULL && it->path[0] == '/') || is_bad(it->id, size, ticks)) *failed = 1;
  else if (free >= 0) { slots[free].of = *it; slots[free].size = size; slots[free].used = ticks; slots[free].stale = 0; slots[free].state = WANTED; }
  os_unlock(LOCK_ART);
  return r;
}

/* ---- pages of a PDF: asked for here, drawn by pdf.c's thread ---- */
int art_page(const art_piece *z, int ahead, u32 ticks, u32 *since, float *aspect, int *failed)
{
  int free = -1, found = -1, r = -1;
  *since = 0; *aspect = 1; *failed = 0;
  os_lock(LOCK_ART);
  for (int i = FULLS; i < ART_SLOTS; i++) {
    if (slots[i].state != EMPTY && !slots[i].stale && slots[i].size == ART_PAGE && !memcmp(&slots[i].z, z, sizeof *z)) { found = i; break; }
    if (slots[i].state == COMING || slots[i].state == COME) continue;
    if (slots[i].state == EMPTY) { if (free < 0 || slots[free].state != EMPTY) free = i; }
    else if (ticks - slots[i].used > 200 && (free < 0 || (slots[free].state != EMPTY && (int)(slots[i].used - slots[free].used) < 0))) free = i;
  }
  if (found >= 0) {
    slots[found].used = ticks; slots[found].ahead = ahead;
    if (slots[found].state == THERE) { r = found; *since = slots[found].since; *aspect = (float)slots[found].w / (float)slots[found].h; }
    if (slots[found].state == NOTHING) *failed = 1;
  } else if (free >= 0) { slots[free].z = *z; slots[free].size = ART_PAGE; slots[free].used = ticks; slots[free].ahead = ahead; slots[free].stale = 0; slots[free].state = WANTED; }
  os_unlock(LOCK_ART);
  return r;
}
int art_page_wanted(int gen, art_piece *z)
{
  int k = -1;
  u32 now = os_ticks();
  os_lock(LOCK_ART);
  for (int i = FULLS; i < ART_SLOTS; i++) if (slots[i].state == WANTED && slots[i].size == ART_PAGE) {
    if (now - slots[i].used > 1500 && now - slots[i].used < 0x80000000u) { slots[i].state = EMPTY; continue; }      /* leafed past */
    if (slots[i].z.doc == gen && (k < 0 || slots[i].ahead < slots[k].ahead || (slots[i].ahead == slots[k].ahead && (int)(slots[i].used - slots[k].used) > 0))) k = i;
  }
  if (k >= 0) { slots[k].state = COMING; *z = slots[k].z; }
  os_unlock(LOCK_ART);
  return k;
}
void art_page_come(int k, u8 *rgb, int w, int h)
{
  os_lock(LOCK_ART);
  slots[k].rgb = rgb; slots[k].tint = 0; slots[k].w = w; slots[k].h = h; slots[k].state = rgb ? COME : slots[k].stale ? EMPTY : NOTHING;
  os_unlock(LOCK_ART);
  art_news = 1;
}
void art_page_end(int gen)
{
  os_lock(LOCK_ART);
  for (int i = FULLS; i < ART_SLOTS; i++) if (slots[i].size == ART_PAGE && slots[i].z.doc == gen && (slots[i].state == WANTED || slots[i].state == COMING)) slots[i].state = EMPTY;
  os_unlock(LOCK_ART);
}
u32 art_tint(const item *it)
{
  u32 r = 0;
  os_lock(LOCK_ART);
  for (int i = COVERS; i < FULLS && !r; i++) if (slots[i].state == THERE && slots[i].size == ART_COVER && slots[i].of.id == it->id && !slots[i].stale) r = slots[i].tint;
  os_unlock(LOCK_ART);
  return r;
}
int art_waits(void) { int n = 0; for (int i = 0; i < ART_SLOTS; i++) n += slots[i].state == WANTED || slots[i].state == COMING || slots[i].state == COME; return n; }
void art_forget(void)
{
  os_lock(LOCK_ART);
  for (int i = 0; i < ART_SLOTS; i++) if (slots[i].state == COMING || slots[i].state == COME) slots[i].stale = 1; else slots[i].state = EMPTY;
  memset(bad, 0, sizeof bad);
  os_unlock(LOCK_ART);
}
u8 *art_ready(int *slot, int *w, int *h)
{
  u8 *r = 0;
  os_lock(LOCK_ART);
  for (int i = 0; i < ART_SLOTS && !r; i++) if (slots[i].state == COME) { *slot = i; *w = slots[i].w; *h = slots[i].h; r = slots[i].rgb; }
  os_unlock(LOCK_ART);
  return r;
}
void art_taken(int i)
{
  os_lock(LOCK_ART);
  os_free(slots[i].rgb);
  slots[i].rgb = 0; slots[i].state = slots[i].stale ? EMPTY : THERE; slots[i].since = os_ticks();
  os_unlock(LOCK_ART);
  art_news = 1;
}

/* smaller, each point the middle of those it stands for; in place, as nothing is written before it has been read */
static void shrink(u8 *p, int *w, int *h, int tw, int th)
{
  if (tw < 1) tw = 1;
  if (th < 1) th = 1;
  if (tw > *w) tw = *w;
  if (th > *h) th = *h;
  if (tw == *w && th == *h) return;
  u8 *o = p;
  for (int y = 0; y < th; y++) for (int x = 0; x < tw; x++) {
    int x0 = x * *w / tw, x1 = (x + 1) * *w / tw, y0 = y * *h / th, y1 = (y + 1) * *h / th;
    u32 sum[3] = { 0, 0, 0 }, n = (u32)((x1 - x0) * (y1 - y0));
    for (int j = y0; j < y1; j++) for (const u8 *q = p + (j * *w + x0) * 3, *e = q + (x1 - x0) * 3; q < e; q += 3) { sum[0] += q[0]; sum[1] += q[1]; sum[2] += q[2]; }
    for (int c = 0; c < 3; c++) *o++ = (u8)((sum[c] + n / 2) / n);
  }
  *w = tw; *h = th;
}
static void fit(u8 *rgb, int *w, int *h, int size)     /* to what is shown of it */
{
  int least = *w < *h ? *w : *h, most = *w > *h ? *w : *h, a = size == ART_SMALL ? least : most, b = size == ART_SMALL ? 160 : size == ART_COVER ? 512 : 1024;
  if (size == ART_SMALL && most > 640) { a = most; b = 640; }      /* a very long one */
  if (a > b) shrink(rgb, w, h, *w * b / a, *h * b / a);
}
static u8 *decode(const u8 *p, u32 n, int *w, int *h, int size)
{
  int c;
  /* asked first: a small file can say that it is huge, and there are only some 40 MB for all of the app */
  if (n > 0x7FFFFFFF || !stbi_info_from_memory(p, (int)n, w, h, &c) || *w < 1 || *h < 1 || *w > 2048 || *h > 2048 || *w * *h > 1300 * 1024) return 0;
  u8 *rgb = stbi_load_from_memory(p, (int)n, w, h, &c, 3);
  if (rgb) fit(rgb, w, h, size);
  return rgb;
}
static u32 tint_of(const u8 *p, int w, int h)          /* what the picture is like: the middle of its colours, the strong ones counting more, and then dark */
{
  float sum[3] = { 0, 0, 0 }, all = 0;
  for (int y = 0; y < h; y += 8) for (int x = 0; x < w; x += 8) {
    const u8 *q = p + (y * w + x) * 3;
    int most = q[0] > q[1] ? q[0] : q[1], least = q[0] < q[1] ? q[0] : q[1];
    if (q[2] > most) most = q[2];
    if (q[2] < least) least = q[2];
    float k = (float)(4 + most - least);
    for (int c = 0; c < 3; c++) sum[c] += k * (float)q[c];
    all += k;
  }
  if (all <= 0) return 0;
  for (int c = 0; c < 3; c++) sum[c] /= all * 255;
  while (0.2126f * sum[0] * sum[0] + 0.7152f * sum[1] * sum[1] + 0.0722f * sum[2] * sum[2] > 0.035f) for (int c = 0; c < 3; c++) sum[c] *= 0.95f;      /* squares are a little above the true brightness of dark colours: on the safe side */
  return 0xFF000000 | (u32)(sum[0] * 255) << 16 | (u32)(sum[1] * 255) << 8 | (u32)(sum[2] * 255);
}
static int from_stick(void *f, u32 at, u8 *p, u32 n) { return os_stick_read(f, at, p, n); }
static u8 *saved(const item *i, int *w, int *h, int size)      /* a picture that was saved on the USB stick, as large as the camera made it */
{
  os_file *f = os_stick_open(i->path + 4);
  if (!f) return 0;
  u8 *rgb = photo_small(from_stick, f, size == ART_SMALL ? 640 : 1024, w, h);
  if (rgb) fit(rgb, w, h, size);
  else if (i->size > 0 && i->size <= 3u << 20) {       /* PNG, and the kinds of JPEG that photo.c leaves out, if they are not large */
    u8 *t = os_alloc(i->size);
    u32 n = 0;
    while (t && n < i->size) { int k = os_stick_read(f, n, t + n, i->size - n > 65536 ? 65536 : i->size - n); if (k <= 0) break; n += (u32)k; }
    if (n) rgb = decode(t, n, w, h, size);
    os_free(t);
  }
  os_stick_close(f, 1);
  return rgb;
}
u8 *art_decode(const u8 *p, u32 n, int *w, int *h) { return decode(p, n, w, h, ART_FULL); }

static void loader(void *unused)
{
  static volatile int never;
  static const short SIDE[3] = { 160, 512, 1024 };
  static char path[700], auth[800];
  static item from;
  http *h = http_new(&never);
  u32 idle = 0;
  (void)unused;
  while (h) {
    int k = -1, w = 0, hh = 0, status = 0, ok = 0;
    u32 n = 0, now = os_ticks();
    server s;
    os_lock(LOCK_ART);                                 /* the large ones first, and of those what was asked for last: it is what is on the screen */
    for (int i = 0; i < ART_SLOTS; i++) if (slots[i].state == WANTED && slots[i].size != ART_PAGE) {
      if (now - slots[i].used > 1500 && now - slots[i].used < 0x80000000u) { slots[i].state = EMPTY; continue; }      /* scrolled past */
      if (k < 0 || slots[i].size > slots[k].size || (slots[i].size == slots[k].size && (int)(slots[i].used - slots[k].used) > 0)) k = i;
    }
    if (k >= 0) {
      int size = slots[k].size;
      slots[k].state = COMING;
      from = slots[k].of;
      ok = from.path[0] == '/' && cloud_preview_path(path, sizeof path, &slots[k].of, SIDE[size], SIDE[size], size == ART_SMALL);
    }
    os_unlock(LOCK_ART);
    if (k < 0) { if (++idle == 250) http_close(h); os_sleep(40); continue; }
    idle = 0;
    int size = slots[k].size, stick = from.path[0] == 'u';
    u8 *t = ok && cloud_login(&s, auth, sizeof auth) ? http_all(h, &s, "GET", path, auth, 0, size == ART_SMALL ? 700u << 10 : 3u << 20, &n, &status) : 0, *rgb = t ? decode(t, n, &w, &hh, size) : stick ? saved(&from, &w, &hh, size) : 0;
    os_free(t);
    u32 tint = rgb && size == ART_COVER ? tint_of(rgb, w, hh) : 0;
    if (!rgb && status != 404) os_log("[art] a picture cannot be shown: status %d, %u bytes came", status, n);
    os_lock(LOCK_ART);
    slots[k].rgb = rgb; slots[k].tint = tint; slots[k].w = w; slots[k].h = hh; slots[k].state = rgb ? COME : slots[k].stale ? EMPTY : NOTHING;
    if (!rgb && !slots[k].stale) {
      bad[bad_at].id = slots[k].of.id; bad[bad_at].size = (u32)size + 1; bad[bad_at].until = !t && !stick && (status < 400 || status >= 500 || status == 429) ? (os_ticks() + 15000) | 1 : 0;      /* the way there was broken: again later */
      bad_at = (bad_at + 1) % (int)(sizeof bad / sizeof *bad);
    }
    os_unlock(LOCK_ART);
    art_news = 1;
  }
}
void art_start(void) { os_thread("pictures", loader, 0); }
