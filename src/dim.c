/* dim.c - what plays, on the driver display: four lines and the path of a picture for QVICIFBuiltInDIM of QtVictoriaIF.dll. The car shows them
 * while this app has the sound; its DIMManager.exe reads the picture itself (8 to 153599 bytes). An 8-inch display leaves the picture out.
 * (From aaayd's Plex app, which has it from Android Auto+, where this runs in a car.)
 *
 *   [dim thread]: looks at the player, and is the only one that calls the car
 *   [cover thread]: gets the picture, so that a slow server holds up neither the text nor the next song */
#include "unit.h"
#include "../core/art.h"
#include "../core/browse.h"
#include "../core/fetch.h"

int player_now(item *i, char *title, char *artist, char *album);      /* player.c */

typedef struct { const char *p; u32 n; } text;
/* the 0 at the end counts: the car copies just so many bytes and then reads on to a 0 */
static text text_of(const char *s) { text t = { s, (u32)strlen(s) }; if (t.n) t.n++; return t; }
static int (*tell)(const void *, const text *, const text *, const text *, const text *, const text *);

/* ---- the picture. What is asked for belongs to the cover thread while fetching is 1 ---- */
static volatile int fetching, drop, fetched;           /* drop: it is not wanted any more */
static item ask_for;
static char ask_name[16];
static int ask_who;                                    /* the login it is of: cloud_who */

/* PNG: whether the car reads anything else is not known, and the server gives JPEG at times. So it is always written anew, without packing: 120 kB for 200 x 200 */
static u32 crc_of(u32 c, const u8 *p, u32 n) { c = ~c; while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1))); } return ~c; }
static void put32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }
static u32 chunk(u8 *o, const char *type, u32 n) { put32(o, n); memcpy(o + 4, type, 4); put32(o + 8 + n, crc_of(0, o + 4, n + 4)); return n + 12; }
static u8 *png_of(const u8 *rgb, int w, int h, u32 *size)
{
  int tw = w, th = h, most = w > h ? w : h;
  if (most > 200) { tw = w * 200 / most; th = h * 200 / most; if (!tw) tw = 1; if (!th) th = 1; }
  u32 row = (u32)tw * 3 + 1, raw = row * (u32)th, n = 8;
  u8 *o = ihu_alloc(raw + raw / 65535 * 5 + 200), *d = ihu_alloc(raw);
  if (!o || !d) { ihu_free(o); ihu_free(d); return 0; }
  for (int y = 0; y < th; y++) for (int x = 0; x < tw; x++) memcpy(d + (u32)y * row + 1 + x * 3, rgb + ((u32)(y * h / th) * (u32)w + (u32)(x * w / tw)) * 3, 3);
  memcpy(o, "\x89PNG\r\n\x1a\n", 8);
  put32(o + n + 8, (u32)tw); put32(o + n + 12, (u32)th); memcpy(o + n + 16, "\x08\x02\0\0\0", 5);
  n += chunk(o + n, "IHDR", 13);
  u32 k = 0, a = 1, b = 0;
  u8 *z = o + n + 8;
  z[k++] = 0x78; z[k++] = 1;
  for (u32 at = 0; at < raw; ) {
    u32 m = raw - at < 65535 ? raw - at : 65535;
    z[k++] = at + m == raw; z[k++] = (u8)m; z[k++] = (u8)(m >> 8); z[k++] = (u8)~m; z[k++] = (u8)(~m >> 8);
    memcpy(z + k, d + at, m);
    k += m; at += m;
  }
  for (u32 i = 0; i < raw; i++) { a += d[i]; if (a >= 65521) a -= 65521; b += a; if (b >= 65521) b -= 65521; }
  put32(z + k, b << 16 | a);
  n += chunk(o + n, "IDAT", k + 4);
  n += chunk(o + n, "IEND", 0);
  ihu_free(d);
  *size = n;
  return o;
}

static DWORD cover(void *unused)
{
  static server s;
  static char auth[600], path[1300];
  http *h = http_new(&drop);
  (void)unused;
  touch_stack(20);                                     /* BearSSL's arithmetic has large frames */
  for (;; Sleep(100)) {
    u32 n = 0, size = 0;
    int w = 0, hh = 0;
    if (!__atomic_load_n(&fetching, __ATOMIC_ACQUIRE)) continue;
    /* the login is looked at after it was read: another one's server is not asked */
    u8 *p = h && cloud_login(&s, auth, sizeof auth) && cloud_who() == ask_who && cloud_preview_path(path, sizeof path, &ask_for, 200, 200, 1) ? http_all(h, &s, "GET", path, auth, 0, 1u << 20, &n, 0) : 0;
    if (h) http_close(h);
    u8 *rgb = p && !drop ? art_decode(p, n, &w, &hh) : 0, *png = rgb ? png_of(rgb, w, hh, &size) : 0;
    fetched = png && size < 153600 && !drop && os_save(ask_name, png, size);
    if (!fetched && !drop) LOG("[dim] no picture: %u bytes came", n);
    os_free(p); os_free(rgb); ihu_free(png);
    __atomic_store_n(&fetching, 0, __ATOMIC_RELEASE);
  }
  return 0;
}

/* ---- what plays ---- */
typedef struct { char title[100], artist[100], album[100], cover[60]; int any; } playing;      /* cover: a name for the picture, "" for none */
static item now_of, want_of;                           /* what `now` and `want` below are of */
static void look(playing *p)
{
  memset(p, 0, sizeof *p);                             /* all of it: they are compared as a whole */
  int locked = ui_locked();                            /* then nobody is told what plays */
  if (!g_set.display || locked || !player_now(&now_of, p->title, p->artist, p->album)) return;
  p->any = 1;
  if (!p->title[0]) {                                  /* the file's name, without its ending */
    str_copy(p->title, sizeof p->title, now_of.name);
    int n = (int)strlen(p->title), k = n;
    while (k > 0 && p->title[k] != '.') k--;
    if (k > 0 && n - k < 6) p->title[k] = 0;
  }
  if (now_of.preview && now_of.id && g_set.thumbs && !item_on_stick(&now_of)) fmt(p->cover, sizeof p->cover, "%u %s", now_of.id, now_of.etag);
}

static void *reach(void)
{
  void *(*instance)(void) = qvi("?GetInstance@QVICIFBuiltInDIM@@SAPAV1@XZ");
  void (*begin)(void *) = qvi("?Initialize@QVICIFBuiltInDIM@@QAAXXZ");
  tell = qvi("?RequestSetNowPlayingInfo@QVICIFBuiltInDIM@@QBA_NUQVICIF_Common_String@@0000@Z");
  void *dim = instance && begin && tell ? instance() : 0;
  LOG("[dim] %s", dim ? "the driver display is opened" : "the driver display cannot be reached on this unit");
  if (dim) { begin(dim); thread_start("cover", cover, 0, 256 * 1024, 252); }
  return dim;
}

static DWORD show(void *unused)
{
  static playing now, want;
  static char have[60], asked_for[60], path[340];                    /* the picture we have: where it is from, and the file */
  void *dim = 0;
  int left = 0, was_ours = 0, turn = 0, need = 0, need_who = 0, asked = 0, again = 0, have_who = 0;      /* left: how often it is still to be sent; again: another song with the same cover began while that was asked for */
  u32 at = 0, wait = 0, since = 0;
  (void)unused;
  for (;; Sleep(200)) {
    int ours = sound_ours(), who = cloud_who();
    u32 t = GetTickCount();
    if (ours && !was_ours && want.any) left = 2;       /* the car may have shown another's meanwhile */
    was_ours = ours;
    if (!ours) continue;                               /* it shows the other source */
    look(&now);
    if (who != have_who) { have[0] = 0; have_who = need_who = who; need = want.cover[0] != 0; }      /* another server may have another picture there */
    if (memcmp(&now, &want, sizeof now)) {
      if (!str_eq(now.cover, want.cover) || !asked) { drop = 1; need = now.cover[0] && !str_eq(now.cover, have); need_who = who; again = 0; }      /* one that did not come is asked for again with the next song */
      else again = 1;
      want = now; want_of = now_of; left = 2; since = t;                 /* the car drops an update while it is busy with the last one, and says nothing: so each goes twice */
      if (wait > 700) wait = 700;
      if (!want.any) wait = 0;                         /* the app may be closing */
    }
    if (!dim && want.any && !(dim = reach())) return 0;
    if (asked && !__atomic_load_n(&fetching, __ATOMIC_ACQUIRE)) {
      asked = 0;
      if (fetched && !drop && ask_who == who) {
        turn ^= 1;                                     /* another name each time: the display may keep a picture by its name */
        str_copy(have, sizeof have, asked_for); fmt(path, sizeof path, "%S%s", g_data, ask_name);
        left = 2;
        if (wait > 700) wait = 700;
      } else if (again && !drop) { need = 1; need_who = who; }
      again = 0;
    }
    if (need && !asked && player_state != PLAYER_LOADING) {      /* what plays comes first */
      ask_for = want_of; str_copy(asked_for, sizeof asked_for, want.cover); fmt(ask_name, sizeof ask_name, "cover%d.png", turn ^ 1); ask_who = need_who;
      need = drop = 0; asked = 1;
      __atomic_store_n(&fetching, 1, __ATOMIC_RELEASE);
    }
    if (!left || t - at < wait || ((need || (asked && !drop)) && t - since < 2000)) continue;      /* a picture that comes soon goes with the text */
    int pictured = want.cover[0] && str_eq(want.cover, have);
    text l[5] = { text_of(want.any ? "Senscloud" : ""), text_of(want.artist), text_of(want.album), text_of(want.title), text_of(pictured ? path : "") };
    int ok = tell(dim, &l[0], &l[1], &l[2], &l[3], &l[4]) & 0xFF;
    LOG("[dim] %s%s: %s", want.any ? "what plays" : "nothing plays", pictured ? ", with its picture" : "", ok ? "taken" : "not taken");
    if (ok) left--;
    at = GetTickCount(); wait = !ok ? 5000 : left ? 3000 : 700;
  }
  return 0;
}
void dim_start(void) { thread_start("dim", show, 0, 0, 252); }
