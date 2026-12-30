/* browse.c - see browse.h. The machinery is senstream's.
 *
 * A frame is put together from nothing each time, and whatever can be pressed says so while it is drawn (hot). A touch is looked up in
 * what the last frame has left. LOCK_UI is held throughout, as Qt draws on another thread than it takes touches on. */
#include "browse.h"
#include "art.h"
#include "pdf.h"
#include "audio.h"
#include "pin.h"
#include "places.h"
#include "qr.h"
#include "update.h"

/* BLUE and all inks are at least 5 to 1 on BACK and CARD; what is written on BLUE is dark */
enum { INK = 0xF2F4F8, DIM = 0xA7B1C2, FAINT = 0x7E8A9E, CARD = 0x161B25, LIFT = 0x252D3B, LINE = 0x222936, BACK = 0x0B0D12, BLUE = 0x5AA9FF, RED = 0xFF8088, GOLD = 0xFFC65C, GREEN = 0x5CCB95, WHITE = 0xFFFFFF };
#define EDGE 24.0f
#define HEAD (tile ? 64.0f : 76.0f)

item ui_queue[QUEUE_MOST];
int ui_count, ui_at;
u32 ui_from;
volatile int ui_passenger;
static float banner;                                   /* above py, under the unit's own banner */
int ui_video;

static float px, py, pw, ph;
static int tile, driving;
static volatile int moving = 1;
static u32 now, gone;                                  /* this frame's time, and ms since the last one */
static ui_player pl;
static int player_open, settings_open, users_open, details_open, viewer_open, entry_open, typing_login, other_server;
static volatile int locked;                            /* the PIN is asked for: nothing else is drawn, and nothing else can be touched */
static item subject;                                   /* what the details, and the questions about it, are of */
static u32 touched;                                    /* the controls over a film or a picture stay for a while after a touch */
static int update_seen, update_drawn;                  /* seen: Later was pressed, not again until the next start */
static cloud_result did;
static int did_seen;                                   /* the last result that was dealt with */

/* ---- what can be pressed ---- */
enum { H_NONE, H_FULL, H_BACK, H_SETTINGS, H_CARD, H_DETAILS, H_ALL, H_AGAIN, H_TILE, H_KEY, H_FIELD, H_SHOW_PASSWORD, H_CHECK, H_CONNECT, H_LOGIN, H_USE_PASSWORD, H_USE_LINK, H_OTHER,
  H_SET, H_LOGOUT, H_LOGOUT_SURE, H_TOGGLE, H_LATER, H_EARLIER, H_BAR, H_NEXT, H_PREV, H_OPEN_PLAYER, H_STOP, H_SHUFFLE, H_REPEAT, H_SEARCH, H_FIND,
  H_USERS, H_USER, H_ADD_USER, H_CANCEL_ADD, H_SHUFFLE_ALL, H_UPDATE_OK, H_UPDATE_SKIP, H_SORT, H_GRID, H_NEW_FOLDER, H_CHOOSE, H_EVERYWHERE,
  H_OPEN, H_PLAY_FILM, H_PASSENGER, H_PASSENGER_SURE, H_CONTINUE, H_SAVE_SHOW, H_PHOTO_SORT, H_PHOTO_DATE, H_DATE, H_YEAR, H_FAVE, H_SHARE, H_SAVE, H_SAVE_STOP, H_RENAME, H_DELETE, H_DELETE_SURE, H_ENTER, H_PICK, H_PICKED, H_CLOSE, H_DISMISS,
  H_ZOOM_IN, H_ZOOM_OUT, H_SLIDES, H_VIEW_DETAILS, H_PAPER_AGAIN, H_FILM_DETAILS, H_DELAY_OPEN, H_DELAY, H_QUALITY, H_STICK, H_LOCK, H_PIN, H_PAD_CANCEL, H_PIN_SET, H_PIN_CHANGE, H_PIN_OFF, H_FORGOT, H_FORGOT_SURE, H_NOTHING };
typedef struct { short id; int a, b; float x, y, w, h; } spot;
static spot spots[260];
static int spot_count;
static spot pressed;
static float press;                                    /* 0 to 1 */
static rect view;                                      /* what is clipped to */

static void clip_to(float x, float y, float w, float h) { rect r = { x, y, w, h }; view = r; d_clip(r); }
static float hot(int id, int a, int b, float x, float y, float w, float h)
{
  if (y < view.y) { h -= view.y - y; y = view.y; }
  if (y + h > view.y + view.h) h = view.y + view.h - y;
  if (h > 8 && spot_count < (int)(sizeof spots / sizeof *spots)) { spot s = { (short)id, a, b, x, y, w, h }; spots[spot_count++] = s; }
  return pressed.id == id && pressed.a == a && pressed.b == b ? press : 0;
}
static float to(float a, float b, float ms)            /* on its way from a to b */
{
  float k = (float)gone / ms, d = b - a;
  if (k >= 1 || (d < 0.004f && d > -0.004f)) return b;
  moving = 1;
  return a + d * k;
}

/* ---- the finger, and what it moves ---- */
static struct { float y0, y1; row *r; float most; } bands[ROWS];
static int band_count;
static float page_most;                                /* how far the page can go */
static float set_y, set_v;                             /* that of the settings, the users and the details */
static float *scroll_y = &set_y, *scroll_v = &set_v;
static struct { int on, drag; float x, y, lx, ly; u32 t, t0; row *r; float most; } finger;      /* drag 1: the page, 2: a row, 3: the bar, 4: a key, 5: a picture, 6: nothing more */
static int bar_pages;                                  /* the bar is that of a document */
static float bar_x, bar_w, bar_at = -1;                /* bar_at: where it is being pulled to, 0 to 1 */
#define HOLD 550                                       /* ms: a card held down opens its details */

/* ---- short notes at the bottom ---- */
static char note_text[420];
static u32 note_since;
static int note_bad;
static void note(const char *s, int bad) { if (locked) return; str_copy(note_text, sizeof note_text, s); note_since = now; note_bad = bad; moving = 1; }

/* ---- the pages one has gone through ---- */
#define DEEP 24
static page *stack[DEEP], *renew[DEEP], *trash[12];    /* renew: a newer one that is on its way to take the place of the one in the stack */
static u32 born[DEEP];
static int depth;
static int choosing, choose_base;                      /* 1: a folder for music is being picked, 2: for photos; the pages above choose_base are for that */
static u32 page_since;

static struct { page *p; int md, done, marks, room; float w, y; u32 at; int kind, since; struct mark { u32 at; float y; int kind; } *m; } doc;      /* the text that is read: where its lines are, see show_text */
static void doc_free(void) { os_free(doc.m); memset(&doc, 0, sizeof doc); }

static void throw_away(page *p)
{
  if (!p) return;
  if (finger.drag != 4) memset(&finger, 0, sizeof finger);      /* nothing may go on pointing into it */
  finger.r = 0;
  band_count = 0; scroll_y = &set_y; scroll_v = &set_v;
  if (doc.p == p) doc_free();
  p->dropped = 1;
  if (!p->busy) { page_free(p); return; }
  for (int i = 0; i < (int)(sizeof trash / sizeof *trash); i++) if (!trash[i]) { trash[i] = p; return; }      /* with none free it is never given back: small, and rare */
}
enum { FILL_STICK = 100, FILL_STICK_TEXT };            /* pages that need no server: what was saved on the USB stick */
static int on_stick(const item *i) { return i->path[0] == 'u' && i->path[1] == 's' && i->path[2] == 'b' && i->path[3] == ':'; }      /* "usb:name"; the server's begin with "/" */
static int has_end(const char *s, const char *end) { int n = (int)strlen(s), m = (int)strlen(end); return n > m && str_find(s + n - m, end) == 0; }
static int one_of(const char *name, const char *const *ends) { for (; *ends; ends++) if (has_end(name, *ends)) return 1; return 0; }
static void stick_item(item *i, const char *folder, const os_entry *e)      /* folder: "" or "usb:a/b" */
{
  static const char *const IMAGES[] = { ".jpg", ".jpeg", ".png", 0 }, *const FILMS[] = { ".mp4", ".m4v", ".mov", 0 }, *const VIDEOS[] = { ".mkv", ".avi", ".webm", ".mpg", ".mpeg", ".wmv", ".3gp", ".ts", 0 },
    *const TEXTS[] = { ".txt", ".md", ".markdown", ".csv", ".log", ".json", ".xml", ".ini", 0 }, *const DOCS[] = { ".pdf", ".doc", ".docx", ".odt", ".xls", ".xlsx", ".ods", ".ppt", ".pptx", ".odp", ".epub", 0 };
  memset(i, 0, sizeof *i);
  fmt(i->path, sizeof i->path, "%s%s%s", folder[0] ? folder : "usb:", folder[0] ? "/" : "", e->name); str_copy(i->name, sizeof i->name, e->name);
  i->size = e->bytes; i->time = e->time;
  i->id = 2166136261u; for (const char *c = i->path + 4; *c; c++) i->id = (i->id ^ (u8)*c) * 16777619u;
  i->id |= 1;
  fmt(i->etag, sizeof i->etag, "%u-%u", e->time, e->bytes);
  if (e->folder) { i->kind = K_FOLDER; return; }
  if (audio_kind(e->name, "")) { i->kind = K_SONG; i->playable = 1; }
  else if (one_of(e->name, IMAGES)) { i->kind = K_IMAGE; i->preview = 1; }
  else if (one_of(e->name, FILMS)) { i->kind = K_VIDEO; i->playable = 1; }
  else i->kind = one_of(e->name, VIDEOS) ? K_VIDEO : one_of(e->name, TEXTS) ? K_TEXT : one_of(e->name, DOCS) ? K_DOC : K_OTHER;
  if (e->bytes == 0xFFFFFFFF) str_copy(i->sub, sizeof i->sub, "> 4 GB");
  else if (e->bytes >= 1u << 20) fmt(i->sub, sizeof i->sub, "%u%s%u MB", e->bytes >> 20, g_set.lang == LANG_EN ? "." : ",", (e->bytes >> 10 & 1023) * 10 / 1024);
  else fmt(i->sub, sizeof i->sub, "%u kB", (e->bytes + 1023) >> 10);
}
#define TEXT_MOST (256u << 10)
static u32 clean_text(char *t, u32 n)                  /* what comes from a file may be anything: only whole UTF-8 letters and \n stay */
{
  u32 o = 0, i = n >= 3 && (u8)t[0] == 0xEF && (u8)t[1] == 0xBB && (u8)t[2] == 0xBF ? 3 : 0;
  while (i < n) {
    u8 c = (u8)t[i];
    u32 more = c >= 0xF0 && c < 0xF5 ? 3 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xC2 && c < 0xE0 ? 1 : 0, k = 1;
    if (c < 0x80) { i++; if (c == '\r') { if (i >= n || t[i] != '\n') t[o++] = '\n'; } else if (c) t[o++] = (char)c; continue; }
    while (k <= more && i + k < n && ((u8)t[i + k] & 0xC0) == 0x80) k++;
    if (!more || k <= more) { t[o++] = '?'; i += more ? k : 1; continue; }
    for (k = 0; k <= more; k++) t[o++] = t[i++];
  }
  t[o] = 0;
  return o;
}
static void stick_fill(void *arg)                      /* a thread of its own: a stick can be slow */
{
  enum { MOST = 500 };
  page *p = arg;
  int n = 0, cut = 0, ok = 0;
  u32 got = 0;
  item *items = 0;
  char *text = 0;
  if (p->fill == FILL_STICK) {
    os_entry *e = os_alloc(MOST * sizeof *e);
    ok = e && os_stick();
    if (ok) n = os_stick_list(p->about.path[0] ? p->about.path + 4 : "", e, MOST);
    if (n > MOST) n = MOST;
    if (n > 0) items = os_alloc((size_t)n * sizeof *items);
    if (items) for (int i = 0; i < n; i++) stick_item(&items[i], p->about.path, &e[i]); else n = 0;
    os_free(e);
  } else {
    os_file *f = os_stick_open(p->about.path + 4);
    text = f ? os_alloc(TEXT_MOST + 8) : 0;
    ok = text != 0;
    while (ok && got < TEXT_MOST) { int k = os_stick_read(f, got, (u8 *)text + got, TEXT_MOST - got > 32768 ? 32768 : TEXT_MOST - got); if (k < 0) ok = 0; if (k <= 0) break; got += (u32)k; }
    cut = p->about.size > got;
    if (f) os_stick_close(f, 1);
    if (text) got = clean_text(text, got);
  }
  os_lock(LOCK_UI);
  if (p->fill == FILL_STICK) { p->rows = 1; p->r[0].items = items; p->r[0].count = p->r[0].total = p->r[0].cap = n; p->r[0].shape = SHAPE_LIST; }
  else { p->text = text; p->text_n = got; p->text_cut = cut; }
  if (!ok) str_copy(p->error, sizeof p->error, T(S_NO_STICK));
  p->loaded = ok; p->busy = 0; moving = 1;
  os_unlock(LOCK_UI);
}
static page *new_page(int fill, const item *about)
{
  page *p = os_alloc(sizeof *p);
  if (!p) return 0;
  p->fill = fill;
  if (about) p->about = *about;
  if (fill == FILL_SEARCH && !p->about.name[0]) p->loaded = 1;      /* nothing asked yet */
  else if (fill >= FILL_STICK) { p->busy = 1; os_thread("stick", stick_fill, p); }
  else cloud_fill(p);
  return p;
}
static void open_page(int fill, const item *about)
{
  page *p = depth < DEEP ? new_page(fill, about) : 0;
  if (p) { born[depth] = now; stack[depth++] = p; page_since = now; }
}
static void close_page(void) { if (depth) { depth--; throw_away(stack[depth]); throw_away(renew[depth]); stack[depth] = renew[depth] = 0; } }
static void close_pages(void) { while (depth) close_page(); choosing = 0; viewer_open = details_open = entry_open = 0; }
static void refresh(int d)                             /* asks for it again; what is there stays until the new one has come */
{
  if (d >= 0 && d < depth && !renew[d] && stack[d]->loaded && stack[d]->fill != FILL_TEXT && stack[d]->fill != FILL_STICK_TEXT) { renew[d] = new_page(stack[d]->fill, &stack[d]->about); born[d] = now; }
}
static void take_renewed(void)
{
  for (int d = 0; d < depth; d++) {
    page *n = renew[d];
    if (!n || n->busy || finger.on || stack[d]->busy || (viewer_open && d == depth - 1)) continue;
    renew[d] = 0;
    if (!n->loaded || n->error[0]) { throw_away(n); continue; }
    n->y = stack[d]->y;
    for (int k = 0; k < n->rows && k < stack[d]->rows; k++) n->r[k].x = stack[d]->r[k].x;
    throw_away(stack[d]); stack[d] = n; moving = 1;
  }
}
static page *top_page(void) { return depth ? stack[depth - 1] : 0; }
static item *item_at(int r, int k) { page *p = top_page(); return p && !(p->busy && !p->loaded) && r >= 0 && r < p->rows && k >= 0 && k < p->r[r].count ? &p->r[r].items[k] : 0; }
static void top_folder(item *i) { memset(i, 0, sizeof *i); str_copy(i->path, sizeof i->path, "/"); i->kind = K_FOLDER; i->can_write = 1; }

/* ---- what lies over everything: questions, choices, the QR code ---- */
enum { D_NONE, D_PICK, D_DELETE, D_LINK, D_SAVE, D_SAY, D_LOGOUT, D_FORGOT, D_DELAY, D_PASSENGER, D_DATE };
static struct { int kind, what, say, title; u32 since; char link[400]; } dialog;      /* what: a P_ of the choice. say: a text's id */
static void open_dialog(int kind, int what) { memset(&dialog, 0, sizeof dialog); dialog.kind = kind; dialog.what = what; dialog.since = now; finger.r = 0; }

enum { P_LANG, P_SORT, P_SLIDES, P_REPEAT, P_DAYS, P_STATUS, P_QUALITY, P_REVERSE, P_LOCK };
static const u8 SECS[4] = { 3, 5, 10, 30 }, DAYS[4] = { 1, 7, 14, 30 };
static const short SORT_NAMES[SORTS] = { S_SORT_NAME, S_SORT_NEWEST, S_SORT_SIZE }, REPEAT_NAMES[REPEATS] = { S_REPEAT_OFF, S_REPEAT_ALL, S_REPEAT_ONE },
  STATUS_NAMES[5] = { S_ONLINE, S_AWAY, S_DND, S_INVISIBLE, S_CLEAR_STATUS },
  REVERSE_NAMES[REVERSES] = { S_REVERSE_VIDEO, S_REVERSE_ALL, S_REVERSE_NONE }, LOCK_NAMES[5] = { S_LOCK_LEAVING, S_LOCK_MINUTE, S_LOCK_MINUTES, S_LOCK_MINUTES, S_LOCK_START };
static int pick_count(int k) { return k == P_LANG ? LANG_COUNT : k == P_SORT ? SORTS : k == P_REPEAT ? REPEATS : k == P_STATUS || k == P_LOCK ? 5 : k == P_QUALITY ? QUALITIES : k == P_REVERSE ? REVERSES : 4; }
static const char *pick_text(int k, int i, char *t, int cap)
{
  if (i < 0 || i >= pick_count(k)) return "";
  if (k == P_LANG) return LANG_NAMES[i];
  if (k == P_SORT) return T(SORT_NAMES[i]);
  if (k == P_REPEAT) return T(REPEAT_NAMES[i]);
  if (k == P_STATUS) return T(STATUS_NAMES[i]);
  if (k == P_REVERSE) return T(REVERSE_NAMES[i]);
  if (k == P_QUALITY) return i == QUALITY_480 ? "480p" : i == QUALITY_720 ? "720p" : i == QUALITY_1080 ? "1080p" : T(S_AUTOMATIC);
  if (k == P_LOCK) { fmt(t, cap, T(LOCK_NAMES[i]), i == 2 ? 5 : 15); return t; }
  if (k == P_SLIDES) fmt(t, cap, T(S_SECONDS), SECS[i]);
  else if (DAYS[i] == 1) return T(S_TODAY);
  else fmt(t, cap, T(S_DAYS), DAYS[i]);
  return t;
}
static cloud_info me;
static int pick_now(int k)
{
  int v = k == P_LANG ? g_set.lang : k == P_SORT ? g_set.sort : k == P_REPEAT ? g_set.repeat : k == P_STATUS ? (me.known ? me.status : -1) : k == P_QUALITY ? g_set.quality : k == P_REVERSE ? g_set.reverse_pause : k == P_LOCK ? g_set.pin_auto : k == P_SLIDES ? g_set.slide_secs : g_set.cal_days;
  if (k != P_SLIDES && k != P_DAYS) return v;
  for (int i = 0; i < 4; i++) if (v == (k == P_SLIDES ? SECS[i] : DAYS[i])) return i;
  return -1;
}
static void set_done(void) { settings_save(); settings_tell(); }
static char saving[160];                               /* what is being saved */
static int saved_part(const cloud_result *r) { return r->whole ? (int)((float)r->done / (float)r->whole * 100) : 0; }
static int is_saving(void) { return did.busy && did.what == DO_SAVE; }
static int here(void);
static u32 today(void);
static void day_of(u32 days, int *y, int *m, int *d);
enum { ANY_DATE = 13, AS_BEFORE };
static void photos_from(int y, int m)                  /* m: 1 to 12, or 0 for the whole year. A new page in place of this one */
{
  static item about;
  page *p = top_page();
  if (!p || p->fill != FILL_PHOTOS) return;
  about = p->about;
  if (m == ANY_DATE) about.time = about.end = about.id = 0;
  if (m <= 12) {
    int last = !m || m == 12;
    about.time = (u32)(day_number(y, m ? m : 1, 1) * 86400LL - here()); about.end = (u32)(day_number(last ? y + 1 : y, last ? 1 : m + 1, 1) * 86400LL - here());
    about.id = (u32)(y * 16 + m);
  }
  close_page(); open_page(FILL_PHOTOS, &about);
}
static int busy_with_one(void) { if (did.busy) note(T(S_WAIT), 0); return did.busy; }
static int picked(int k, int i)
{
  if (i < 0 || i >= pick_count(k)) return UI_NOTHING;
  if (k == P_STATUS) { if (!busy_with_one()) cloud_status(i); return UI_NOTHING; }
  if (k == P_REVERSE) g_set.reverse_pause = i;
  if (k == P_LOCK) g_set.pin_auto = i;
  if (k == P_QUALITY && g_set.quality != i) {
    g_set.quality = i;
    set_done();
    if (!player_open || !pl.film || pl.now.playable != 2 || pl.show == SHOW_NOTHING) return UI_NOTHING;
    ui_queue[0] = pl.now; ui_count = 1; ui_at = 0; ui_from = pl.at; touched = now;      /* the same film from the same place, in the new quality */
    return UI_START;
  }
  if (k == P_LANG) { if (g_set.lang != i && login_state == LOGIN_IN) for (int d = 0; d < depth; d++) refresh(d); g_set.lang = i; }      /* the server's side of the app writes dates and sizes */
  if (k == P_SORT) { g_set.sort = i; for (int d = 0; d < depth; d++) if (stack[d]->fill == FILL_FOLDER) refresh(d); }
  if (k == P_REPEAT) g_set.repeat = i;
  if (k == P_SLIDES) g_set.slide_secs = SECS[i];
  if (k == P_DAYS) { g_set.cal_days = DAYS[i]; for (int d = 0; d < depth; d++) if (stack[d]->fill == FILL_EVENTS || stack[d]->fill == FILL_HOME) refresh(d); }
  set_done();
  return UI_NOTHING;
}

/* ---- typing ---- */
static char address[160], user[80], password[100], words[100], entry[160];
static int field, shift, signs, show_password;
enum { F_ADDRESS, F_USER, F_PASSWORD, F_WORDS, F_NONE, F_ENTRY };
static char *field_text(int *cap)
{
  static const int CAPS[6] = { sizeof address, sizeof user, sizeof password, sizeof words, sizeof words, sizeof entry };
  char *const text[6] = { address, user, password, words, words, entry };
  *cap = CAPS[field];
  return text[field];
}
static const char *const KEYS[3][4] = {
  { "1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm.-/" },
  { "1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM.-/" },
  { "1234567890", "!\"#$%&/()=?", "@+*'^~<>|\\:", "_-;,.{}[]" } };
enum { K_SHIFT = 1000, K_SIGNS, K_DELETE, K_SPACE };
static const struct { char key; u16 alt[8]; } ACCENTS[] = {      /* a letter held down gives these, as on a phone */
  { 'a', { 0x103, 0xE2, 0xE4, 0xE0, 0xE1, 0xE5, 0xE6, 0xE3 } }, { 'c', { 0xE7, 0x10D, 0x107 } }, { 'e', { 0xE9, 0xE8, 0xEA, 0xEB, 0x119, 0x11B } }, { 'i', { 0xEE, 0xED, 0xEC, 0xEF } }, { 'l', { 0x142 } },
  { 'n', { 0xF1, 0x144, 0x148 } }, { 'o', { 0xF6, 0xF8, 0xF3, 0xF2, 0xF4, 0xF5, 0x153 } }, { 's', { 0x219, 0xDF, 0x161, 0x15B } }, { 't', { 0x21B } }, { 'u', { 0xFC, 0xFA, 0xF9, 0xFB } },
  { 'y', { 0xFD, 0xFF } }, { 'z', { 0x17E, 0x17C, 0x17A } } };
static struct { int key, typed, n, at, open; u32 t; float x, y, w, h; int alt[8]; } held;      /* the key held down; open: its accents are drawn from x, y, each w x h */
static int capital(int c) { return c == 0xDF ? c : c == 0xFF ? 0x178 : c < 0x100 ? c - 32 : c - 1; }

static void type(int key)
{
  int cap, n;
  char *t = field_text(&cap);
  n = (int)strlen(t);
  if (field == F_NONE) return;
  if (key == K_SHIFT) { shift = !shift; return; }
  if (key == K_SIGNS) { signs = !signs; return; }
  if (key == K_DELETE) { while (n && ((u8)t[n - 1] & 0xC0) == 0x80) n--; if (n) n--; t[n] = 0; return; }
  if (n + 3 >= cap) return;
  if (key == K_SPACE) key = ' ';
  if (key >= 0x80) { t[n++] = (char)(0xC0 | key >> 6); t[n++] = (char)(0x80 | (key & 63)); } else t[n++] = (char)key;
  t[n] = 0;
  shift = 0;
}

/* ---- the viewer of pictures ---- */
static struct { int row, at, slides; float dx, zoom, zoom_to, x, y; u32 since, tap; float tx, ty; int doc, pages, want; art_piece part, next; u32 still; } vw;      /* at: the picture in that row of the page on top. dx: how far it is beside its place. x, y: the zoomed one's middle, in pictures */
static item paper;                                     /* the PDF that is read: then vw.doc is its number (pdf.h), and vw.at the page. part: what is drawn anew of a zoomed page, next: what will be, once it has been still for a moment */
static int next_picture(int dir, int around)           /* the next one in the row, or -1 */
{
  if (vw.doc) { int k = vw.at + dir; return k >= 0 && k < vw.pages ? k : -1; }
  page *p = top_page();
  if (!p || vw.row >= p->rows) return -1;
  row *r = &p->r[vw.row];
  for (int k = vw.at + dir; k >= 0 && k < r->count; k += dir) if (r->items[k].kind == K_IMAGE) return k;
  if (dir > 0 && r->count < r->total && !p->busy && !p->error[0] && p->loaded) { cloud_fill(p); return -1; }
  if (around && dir > 0 && !p->busy) for (int k = 0; k < vw.at; k++) if (r->items[k].kind == K_IMAGE) return k;
  return -1;
}
static void show_picture(int k, float dx) { vw.at = k; vw.dx = dx; vw.zoom = vw.zoom_to = 1; vw.x = vw.y = 0.5f; vw.since = now; vw.part.wide = vw.next.wide = 0; }
static void step_picture(int dir, int around)
{
  int k = next_picture(dir, around);
  if (k >= 0) show_picture(k, vw.dx + (dir > 0 ? pw : -pw));
}
static void open_viewer(int r, int k) { memset(&vw, 0, sizeof vw); vw.row = r; show_picture(k, 0); viewer_open = 1; touched = now; page_since = now; }
static void open_paper(const item *i)
{
  if (viewer_open && vw.doc && paper.id == i->id && str_eq(paper.path, i->path)) return;      /* it is open, under its details */
  item it = *i;                                        /* i may be paper */
  open_viewer(0, 0);
  paper = it; vw.want = (int)place_of(&paper); vw.doc = pdf_open(&paper);
}

/* ---- what a press does ---- */
static int film_problem(const item *i)                 /* why it cannot be played, a text's id; 0: it can */
{
  if (!ui_video) return S_FILM_UNIT;
  if (!i->playable) return on_stick(i) ? S_FILM_STICK : S_FILM_FORMAT;
  if (i->playable == 2 && !cloud_transcoder()) return S_FILM_SERVER;
  return 0;
}
static item rider_film;                                /* the one that the passenger is asked about */
static int start_film(const item *i, int passenger)
{
  if (locked) return UI_NOTHING;
  ui_passenger = 0;
  int why = driving && !passenger ? S_FILM_PARK : film_problem(i);
  if (why) { note(T(why), 1); return UI_NOTHING; }
  ui_queue[0] = *i; ui_count = 1; ui_at = 0; ui_from = place_of(i); player_open = 1; touched = now;
  ui_passenger = driving && passenger;
  if (ui_passenger) os_log("[view] a passenger watches: for this film only");
  if (ui_from) note(T(S_GOES_ON), 0);
  last_keep(ui_queue, 1, 0);
  return UI_START;
}
static int start_songs(const row *r, int index)        /* those of the list; index -1: any of them first */
{
  int before = 0, all = 0, skip = 0, n = 0;
  for (int k = 0; k < r->count; k++) if (r->items[k].kind == K_SONG && r->items[k].playable) { all++; if (k < index) before++; }
  if (!all) return UI_NOTHING;
  if (all > QUEUE_MOST && before > QUEUE_MOST / 3) { skip = before - QUEUE_MOST / 3; if (skip > all - QUEUE_MOST) skip = all - QUEUE_MOST; }      /* a long list: a stretch of it with this one in it */
  ui_count = ui_at = 0;
  for (int k = 0; k < r->count && ui_count < QUEUE_MOST; k++) {
    if (r->items[k].kind != K_SONG || !r->items[k].playable || n++ < skip) continue;
    if (k == index) ui_at = ui_count;
    ui_queue[ui_count++] = r->items[k];
  }
  if (index < 0) { u32 any; os_random((u8 *)&any, sizeof any); ui_at = (int)(any % (u32)ui_count); }
  ui_from = place_of(&ui_queue[ui_at]); player_open = 1; touched = now; ui_passenger = 0;
  if (ui_from) note(T(S_GOES_ON), 0);
  last_keep(ui_queue, ui_count, ui_at);
  return UI_START;
}
static int go_on_with(void)                            /* what played last, from where it was */
{
  item i;
  if (locked || !last_there(&i)) return UI_NOTHING;
  if (i.kind == K_VIDEO) { i.who = on_stick(&i) ? 0 : cloud_who(); return start_film(&i, 0); }
  int n = last_queue(ui_queue, QUEUE_MOST, &ui_at, &ui_from);
  if (!n) return UI_NOTHING;
  ui_count = n; player_open = 1; touched = now; ui_passenger = 0;
  return UI_START;
}
static void open_details(const item *i) { subject = *i; details_open = 1; set_y = set_v = 0; page_since = now; }
static int open_item(int r, int k)
{
  static item i;
  if (!item_at(r, k)) return UI_NOTHING;
  i = *item_at(r, k);                                  /* a copy: the page may be thrown away */
  if (i.kind == K_FOLDER) { if (depth == DEEP) note(T(S_TOO_DEEP), 1); else open_page(on_stick(&i) ? FILL_STICK : FILL_FOLDER, &i); }
  else if (choosing) return UI_NOTHING;
  else if (i.kind == K_SONG && i.playable) return start_songs(&top_page()->r[r], k);
  else if (i.kind == K_VIDEO && !driving && !film_problem(&i)) return start_film(&i, 0);
  else if (i.kind == K_IMAGE) open_viewer(r, k);
  else if (pdf_is(&i)) open_paper(&i);
  else if (i.kind == K_TEXT) open_page(on_stick(&i) ? FILL_STICK_TEXT : FILL_TEXT, &i);
  else if (i.kind == K_EVENT) { if (top_page()->fill != FILL_EVENTS) open_page(FILL_EVENTS, 0); }
  else if (i.kind != K_NOTICE) open_details(&i);
  return UI_NOTHING;
}
static void hold_card(void)                            /* it has been held down for long enough */
{
  item *i = pressed.id == H_CARD ? item_at(pressed.a, pressed.b) : 0;
  if (locked || !i || i->kind == K_EVENT || i->kind == K_NOTICE || choosing) return;
  os_log("[ui] held: a card (%d, %d)", pressed.a, pressed.b);
  open_details(i);
  pressed.id = H_NONE; finger.drag = 6;
}
enum { SET_HIDDEN, SET_THUMBS, SET_CHECK, SET_UPDATE, SET_DISPLAY, SET_DRIVE, SET_SHUFFLE, SET_GRID, SET_MUSIC, SET_PHOTOS };
static void set(int which)
{
  int *const v[] = { &g_set.hidden, &g_set.thumbs, &g_set.check, &g_set.update_check, &g_set.display, &g_set.drive_status, &g_set.shuffle, &g_set.grid };
  if (which == SET_MUSIC || which == SET_PHOTOS) {
    static item i;
    top_folder(&i);
    if (depth + 1 >= DEEP) return;
    choosing = which == SET_MUSIC ? 1 : 2; choose_base = depth; settings_open = 0;
    open_page(FILL_FOLDER, &i);
    return;
  }
  *v[which] = !*v[which];
  set_done();
  if (which == SET_UPDATE) update_start();
  if (which == SET_HIDDEN) for (int d = 0; d < depth; d++) refresh(d);
  if (which == SET_THUMBS) art_forget();
}
static void choose_done(const char *path)              /* 0: as it was */
{
  if (path) {
    char *to_ = choosing == 1 ? g_set.music : g_set.photos;
    if ((int)strlen(path) >= (int)sizeof g_set.music) { note(T(S_TOO_LONG), 1); return; }
    str_copy(to_, sizeof g_set.music, path);
    set_done();
    for (int d = 0; d < choose_base; d++) if (stack[d]->fill == (choosing == 1 ? FILL_MUSIC : FILL_PHOTOS)) refresh(d);
  }
  while (depth > choose_base) close_page();
  choosing = 0; settings_open = 1; page_since = now;
}
static void open_entry(int what, const char *text) { entry_open = what; str_copy(entry, sizeof entry, text); field = F_ENTRY; shift = what == 2; signs = 0; page_since = now; }      /* 1: rename, 2: a new folder */
static void someone_else(void)                         /* the pages and pictures were another user's */
{
  ui_passenger = 0;
  users_open = settings_open = player_open = 0; dialog.kind = D_NONE; note_text[0] = 0; close_pages(); art_forget(); memset(&me, 0, sizeof me);
  spot_count = 0;                                      /* and what is still on the screen cannot be pressed any more */
}
static void open_tile(int which)
{
  static item i;
  top_folder(&i);
  static const u8 FILLS[6] = { FILL_FOLDER, FILL_PHOTOS, FILL_MUSIC, FILL_EVENTS, FILL_FAVES, FILL_NOTICES };
  if (which >= 0 && which < 6) open_page(FILLS[which], which ? 0 : &i);
}

/* ---- the PIN ---- */
enum { PAD_UNLOCK, PAD_OLD_CHANGE, PAD_OLD_OFF, PAD_NEW, PAD_AGAIN };
static struct { int open, mode, n, say; char digits[PIN_DIGITS], first[PIN_DIGITS]; u32 shake; } pad;      /* open: over the settings. say: a text's id under the dots */
static int hidden, lock_due;                           /* hidden: the app is out of sight. lock_due: it is to lock as soon as the car stands */
static u32 hidden_at;
static void pad_begin(int mode) { pin_wipe(&pad, sizeof pad); pad.mode = mode; pad.open = mode != PAD_UNLOCK; }
static void lock_now(void)
{
  if (locked || pin_there() == PIN_NONE) return;
  os_log("[pin] locked");
  locked = 1; lock_due = 0; ui_passenger = 0;
  if (pin_state != PIN_WORKING) pin_seen();
  pad_begin(PAD_UNLOCK);
  dialog.kind = D_NONE; viewer_open = details_open = entry_open = 0; note_text[0] = 0;
  if (pl.film || pl.now.kind == K_VIDEO) player_open = 0;
  pin_wipe(password, sizeof password); show_password = 0;
  spot_count = band_count = 0; pressed.id = H_NONE; memset(&finger, 0, sizeof finger); memset(&held, 0, sizeof held); bar_at = -1;      /* what is still on the screen cannot be pressed any more */
  moving = 1;
}
static void auto_lock(void)                            /* never while the car moves: nobody is to be locked out on the road */
{
  static const u32 AFTER[4] = { 0, 60000, 300000, 900000 };
  int k = g_set.pin_auto;
  if (locked || !g_set.pin[0]) { lock_due = 0; return; }
  if (hidden && k >= 0 && k < 4 && os_ticks() - hidden_at >= AFTER[k]) lock_due = 1;
  if (lock_due && !driving) lock_now();
}
static void pad_key(int key)                           /* 0 to 9, 10: takes one back */
{
  if (driving || pin_state != PIN_IDLE || pin_wait(now)) return;
  if (key == 10) { if (pad.n) pad.digits[--pad.n] = 0; return; }
  if (pad.n >= PIN_DIGITS || key < 0 || key > 9) return;
  pad.digits[pad.n++] = (char)('0' + key); pad.say = 0;
  if (pad.n < PIN_DIGITS) return;
  if (pad.mode == PAD_NEW) { memcpy(pad.first, pad.digits, PIN_DIGITS); pin_wipe(pad.digits, PIN_DIGITS); pad.n = 0; pad.mode = PAD_AGAIN; return; }
  if (pad.mode == PAD_AGAIN) {
    int differ = 0;
    for (int i = 0; i < PIN_DIGITS; i++) differ |= pad.first[i] ^ pad.digits[i];
    if (!differ) pin_make(pad.digits);
    pin_wipe(pad.digits, PIN_DIGITS); pin_wipe(pad.first, PIN_DIGITS);
    if (differ) { pad.n = 0; pad.mode = PAD_NEW; pad.say = S_PIN_DIFFERENT; pad.shake = now | 1; }
    return;
  }
  if (!pin_check(pad.digits, now)) pad.n = 0;
  pin_wipe(pad.digits, PIN_DIGITS);                    /* the six dots stay until the answer is there */
}
static void pin_answer(void)
{
  int s = pin_state;
  if (s == PIN_IDLE || s == PIN_WORKING) return;
  pin_seen();
  moving = 1; pad.n = 0;
  if (s == PIN_MADE) { pad_begin(PAD_UNLOCK); note(T(S_PIN_IS_SET), 0); }
  else if (s == PIN_WRONG) { pad.say = S_PIN_WRONG; pad.shake = now | 1; }
  else if (locked) { locked = 0; pad_begin(PAD_UNLOCK); touched = page_since = now; }
  else if (pad.open && pad.mode == PAD_OLD_OFF) { pin_off(); pad_begin(PAD_UNLOCK); note(T(S_PIN_IS_OFF), 0); }
  else if (pad.open && pad.mode == PAD_OLD_CHANGE) pad_begin(PAD_NEW);
}

static const char *const PRESSED[H_NOTHING + 1] = { [H_FULL] = "full screen", [H_BACK] = "back", [H_SETTINGS] = "settings", [H_CARD] = "a card", [H_DETAILS] = "details", [H_ALL] = "see all", [H_AGAIN] = "try again",
  [H_TILE] = "a tile", [H_CHECK] = "validate certificate", [H_CONNECT] = "connect", [H_LOGIN] = "sign in", [H_USE_PASSWORD] = "use a password", [H_USE_LINK] = "use the phone", [H_OTHER] = "other server", [H_SET] = "a setting",
  [H_LOGOUT] = "sign out", [H_LOGOUT_SURE] = "sign out, sure", [H_TOGGLE] = "play or pause", [H_LATER] = "+30 s", [H_EARLIER] = "-10 s", [H_NEXT] = "next", [H_PREV] = "previous", [H_OPEN_PLAYER] = "open the player", [H_STOP] = "stop",
  [H_SHUFFLE] = "shuffle", [H_REPEAT] = "repeat", [H_SEARCH] = "search", [H_FIND] = "search for it", [H_USERS] = "users", [H_USER] = "another user", [H_ADD_USER] = "add user", [H_CANCEL_ADD] = "cancel adding",
  [H_SHUFFLE_ALL] = "shuffle all", [H_UPDATE_OK] = "update: later", [H_UPDATE_SKIP] = "update: skip this version", [H_SORT] = "sort", [H_GRID] = "list or grid", [H_NEW_FOLDER] = "new folder", [H_CHOOSE] = "choose this folder",
  [H_EVERYWHERE] = "choose everywhere", [H_OPEN] = "open", [H_PLAY_FILM] = "play a film", [H_PASSENGER] = "a passenger watches?", [H_PASSENGER_SURE] = "a passenger watches", [H_CONTINUE] = "continue", [H_SAVE_SHOW] = "how far saving is", [H_PHOTO_SORT] = "sort photos", [H_PHOTO_DATE] = "photos by date", [H_DATE] = "a date", [H_YEAR] = "another year", [H_FAVE] = "favourite", [H_SHARE] = "share", [H_SAVE] = "save", [H_SAVE_STOP] = "stop saving", [H_RENAME] = "rename", [H_DELETE] = "delete",
  [H_DELETE_SURE] = "delete, sure", [H_ENTER] = "enter", [H_PICK] = "a choice", [H_PICKED] = "chosen", [H_CLOSE] = "close", [H_DISMISS] = "dismiss", [H_ZOOM_IN] = "larger", [H_ZOOM_OUT] = "smaller", [H_SLIDES] = "slideshow",
  [H_VIEW_DETAILS] = "details of the picture", [H_FILM_DETAILS] = "details of the film", [H_PAPER_AGAIN] = "open the document again",
  [H_DELAY_OPEN] = "sound delay", [H_DELAY] = "sound delay, other", [H_QUALITY] = "quality", [H_STICK] = "the USB stick", [H_LOCK] = "lock", [H_PAD_CANCEL] = "no PIN", [H_PIN_SET] = "set a PIN", [H_PIN_CHANGE] = "change the PIN",
  [H_PIN_OFF] = "PIN off", [H_FORGOT] = "forgot the PIN", [H_FORGOT_SURE] = "forgot the PIN, sure" };      /* not the keys, neither the letters nor the digits: any app can read the log */
static int offline(void) { return login_state != LOGIN_IN && depth && stack[0]->fill == FILL_STICK; }      /* what is on the stick can be had without a login */
static int act(const spot *s)
{
  static item copy;
  if (s->id > 0 && s->id <= H_NOTHING && PRESSED[s->id]) os_log("[ui] pressed: %s (%d, %d), %d pages deep%s", PRESSED[s->id], s->a, s->b, depth, player_open ? ", in the player" : settings_open ? ", in the settings" : details_open ? ", in the details" : viewer_open ? ", in the viewer" : "");
  page *p = top_page();
  item *i;
  switch (s->id) {
  case H_FULL: return UI_FULL;
  case H_SETTINGS: settings_open = 1; set_y = set_v = 0; page_since = now; if (!did.busy) cloud_account(); break;
  case H_BACK:
    page_since = now;
    if (offline() && depth == 1 && !player_open && !details_open && !viewer_open) { close_pages(); break; }
    if (entry_open) entry_open = 0;
    else if (player_open) { player_open = 0; return pl.show != SHOW_NOTHING && pl.film ? UI_STOP : UI_NOTHING; }
    else if (details_open) details_open = 0;
    else if (viewer_open) viewer_open = 0;
    else if (users_open) users_open = 0;
    else if (settings_open) settings_open = 0;
    else if (choosing && depth <= choose_base + 1) choose_done(0);
    else if (depth > 1) {
      close_page();
      p = top_page();
      if (p->fill == FILL_SEARCH) { str_copy(words, sizeof words, p->about.name); field = F_NONE; }      /* its own words again, after a search further in */
      if (p->fill == FILL_HOME && now - born[0] > 300000) refresh(0);
    }
    break;
  case H_CARD: return open_item(s->a, s->b);
  case H_DETAILS: if ((i = item_at(s->a, s->b))) open_details(i); break;
  case H_ALL:
    if (!p || s->a < 0 || s->a >= p->rows) break;
    if (p->r[s->a].count && p->r[s->a].items[0].kind == K_EVENT) open_page(FILL_EVENTS, 0);
    else if (p->r[s->a].more[0]) { top_folder(&copy); str_copy(copy.path, sizeof copy.path, p->r[s->a].more); open_page(FILL_FOLDER, &copy); }
    else open_page(FILL_FAVES, 0);
    break;
  case H_AGAIN: if (p && !p->busy) { int f = p->fill; copy = p->about; close_page(); open_page(f, &copy); } break;
  case H_TILE: open_tile(s->a); break;
  case H_KEY: type(s->a); break;
  case H_FIELD: field = s->a; if (field == F_WORDS) shift = signs = 0; break;
  case H_SHOW_PASSWORD: show_password = !show_password; break;
  case H_CHECK: g_set.check = !g_set.check; break;
  case H_CONNECT: if (address[0]) { str_copy(g_set.address, sizeof g_set.address, address); other_server = typing_login = 0; cloud_connect(); } break;
  case H_USE_PASSWORD: cloud_cancel(); typing_login = 1; show_password = 0; field = F_USER; shift = signs = 0; break;
  case H_USE_LINK: typing_login = 0; cloud_connect(); break;
  case H_OTHER: cloud_cancel(); other_server = 1; typing_login = 0; field = F_ADDRESS; break;
  case H_LOGIN: if (user[0] && password[0]) { cloud_password(user, password); memset(password, 0, sizeof password); show_password = 0; } break;
  case H_SET: set(s->a); break;
  case H_PICK: open_dialog(D_PICK, s->a); break;
  case H_PICKED: dialog.kind = D_NONE; return picked(s->a, s->b);
  case H_CLOSE: dialog.kind = D_NONE; break;
  case H_LOGOUT: open_dialog(D_LOGOUT, 0); break;
  case H_LOGOUT_SURE: places_forget(); someone_else(); cloud_logout(); return UI_STOP;
  case H_TOGGLE: touched = now; return UI_TOGGLE;
  case H_LATER: case H_EARLIER: {
    int t = (int)pl.at + (s->id == H_LATER ? 30000 : -10000);
    touched = now;
    ui_from = t < 0 ? 0 : (u32)t;
    return pl.length && ui_from >= pl.length ? UI_NOTHING : UI_SEEK;
  }
  case H_NEXT: touched = now; return UI_NEXT;
  case H_PREV: touched = now; return UI_PREV;
  case H_OPEN_PLAYER: player_open = 1; touched = page_since = now; break;
  case H_STOP: player_open = 0; return UI_STOP;
  case H_SHUFFLE: set(SET_SHUFFLE); break;
  case H_REPEAT: g_set.repeat = (g_set.repeat + 1) % REPEATS; set_done(); break;
  case H_SHUFFLE_ALL: if (p && p->loaded && p->rows) { if (!g_set.shuffle) set(SET_SHUFFLE); return start_songs(&p->r[0], -1); } break;
  case H_USERS: users_open = 1; set_y = set_v = 0; page_since = now; break;
  case H_USER: case H_ADD_USER: case H_CANCEL_ADD:
    someone_else();
    if (s->id == H_ADD_USER) { typing_login = other_server = 0; user[0] = 0; str_copy(address, sizeof address, g_set.address); cloud_add(); }
    else cloud_switch(s->id == H_USER ? s->a : g_other_count - 1);
    return UI_STOP;
  case H_SEARCH: users_open = 0; words[0] = 0; field = F_WORDS; shift = signs = 0; open_page(FILL_SEARCH, 0); break;
  case H_FIND: if (p && p->fill == FILL_SEARCH && words[0]) { memset(&copy, 0, sizeof copy); str_copy(copy.name, sizeof copy.name, words); close_page(); open_page(FILL_SEARCH, &copy); field = F_NONE; } break;
  case H_UPDATE_OK: update_seen = 1; break;
  case H_UPDATE_SKIP: str_copy(g_set.skip_update, sizeof g_set.skip_update, update_version); settings_save(); break;
  case H_SORT: open_dialog(D_PICK, P_SORT); break;
  case H_GRID: set(SET_GRID); break;
  case H_NEW_FOLDER: if (p && p->fill == FILL_FOLDER) { subject = p->about; open_entry(2, ""); } break;
  case H_CHOOSE: if (p && choosing) choose_done(p->about.path[0] && !str_eq(p->about.path, "/") ? p->about.path : ""); break;
  case H_EVERYWHERE: if (choosing) choose_done(""); break;
  /* what can be done with one thing */
  case H_OPEN: details_open = 0; if (pdf_is(&subject)) open_paper(&subject); if (subject.kind == K_FOLDER) open_page(on_stick(&subject) ? FILL_STICK : FILL_FOLDER, &subject); if (subject.kind == K_TEXT) open_page(on_stick(&subject) ? FILL_STICK_TEXT : FILL_TEXT, &subject); break;
  case H_PLAY_FILM: return start_film(&subject, 0);
  case H_PASSENGER: rider_film = subject; open_dialog(D_PASSENGER, 0); dialog.title = S_PASSENGER_ASK; break;
  case H_PASSENGER_SURE: dialog.kind = D_NONE; details_open = 0; return start_film(&rider_film, 1);
  case H_CONTINUE: return go_on_with();
  case H_FAVE: if (!busy_with_one()) cloud_fave(&subject, !subject.fav); break;
  case H_SHARE: if (!busy_with_one()) { cloud_link(&subject); open_dialog(D_LINK, 0); } break;
  case H_SAVE: if (!os_stick()) note(T(S_NO_STICK), 1); else if (!busy_with_one()) { str_copy(saving, sizeof saving, subject.name); cloud_save(&subject); open_dialog(D_SAVE, 0); } break;
  case H_SAVE_SHOW: open_dialog(D_SAVE, 0); break;
  case H_PHOTO_SORT: g_set.photo_sort = !g_set.photo_sort; set_done(); photos_from(0, AS_BEFORE); break;
  case H_PHOTO_DATE: { page *p = top_page(); int y, m, d; day_of(today(), &y, &m, &d); open_dialog(D_DATE, p && p->about.id ? (int)p->about.id / 16 : y); break; }
  case H_YEAR: dialog.what += s->a; break;
  case H_DATE: { int y = dialog.what; dialog.kind = D_NONE; photos_from(y, s->a); break; }
  case H_SAVE_STOP: cloud_do_cancel(); dialog.what = 1; break;
  case H_RENAME: if (!busy_with_one()) open_entry(1, subject.name); break;
  case H_DELETE: open_dialog(D_DELETE, 0); break;
  case H_DELETE_SURE: dialog.kind = D_NONE; if (!busy_with_one() && !driving) cloud_delete(&subject); break;
  case H_ENTER:
    if (!entry[0] || busy_with_one()) break;
    if (entry_open == 1) { if (!str_eq(entry, subject.name)) cloud_rename(&subject, entry); } else cloud_new_folder(subject.path, entry);
    entry_open = 0;
    break;
  case H_DISMISS:                                      /* gone at once; should the server refuse it, it is there again the next time */
    if ((i = item_at(s->a, s->b)) && !p->busy && !busy_with_one()) {
      row *r = &p->r[s->a];
      cloud_dismiss(i);
      memmove(i, i + 1, (size_t)(r->count - s->b - 1) * sizeof *i); r->count--; if (r->total) r->total--;
    }
    break;
  /* the viewer */
  case H_ZOOM_IN: case H_ZOOM_OUT: vw.zoom_to *= s->id == H_ZOOM_IN ? 1.6f : 0.625f; if (vw.zoom_to < 1.1f) vw.zoom_to = 1; if (vw.zoom_to > 5) vw.zoom_to = 5; touched = now; vw.slides = 0; break;
  case H_SLIDES: vw.slides = !vw.slides; vw.zoom_to = 1; vw.since = now; touched = now - 2500; break;      /* the controls go soon */
  case H_PAPER_AGAIN: vw.doc = 0; open_paper(&paper); break;
  case H_VIEW_DETAILS: if (vw.doc) open_details(&paper); else if ((i = item_at(vw.row, vw.at))) { vw.slides = 0; open_details(i); } break;
  case H_FILM_DETAILS: player_open = 0; copy = pl.now; open_details(&copy); return UI_STOP;
  case H_DELAY_OPEN: open_dialog(D_DELAY, 0); break;
  case H_DELAY: { int d = s->a ? g_set.delay + 25 * s->a : 0; if (d >= -300 && d <= 500) { g_set.delay = d; set_done(); } touched = now; break; }
  case H_QUALITY: open_dialog(D_PICK, P_QUALITY); break;
  case H_STICK: if (login_state != LOGIN_IN) { cloud_cancel(); close_pages(); } open_page(FILL_STICK, 0); break;
  /* the lock */
  case H_LOCK: { int film = pl.show != SHOW_NOTHING && pl.film; lock_now(); return film ? UI_STOP : UI_NOTHING; }
  case H_PIN: pad_key(s->a); break;
  case H_PAD_CANCEL: if (pin_state != PIN_WORKING) { pad_begin(PAD_UNLOCK); page_since = now; } break;
  case H_PIN_SET: pad_begin(PAD_NEW); break;
  case H_PIN_CHANGE: pad_begin(PAD_OLD_CHANGE); break;
  case H_PIN_OFF: pad_begin(PAD_OLD_OFF); break;
  case H_FORGOT: open_dialog(D_FORGOT, 0); break;
  case H_FORGOT_SURE:                               /* the only way round it: everything that the lock kept is gone */
    if (pin_state == PIN_WORKING) break;
    places_forget(); someone_else(); cloud_forget_all(); pin_off(); pin_seen(); pad_begin(PAD_UNLOCK);
    locked = 0; address[0] = user[0] = 0; typing_login = other_server = 0;
    return UI_STOP;
  default: break;
  }
  return UI_NOTHING;
}
/* What stays in its place acts as soon as it is touched: with the arm stretched out in a car, a finger slides off before it is lifted.
 * What scrolls waits, as the finger may only want to scroll, and so does what cannot be taken back. */
static int on_down(const spot *s)
{
  switch (s->id) {
  case H_BACK: case H_SETTINGS: case H_SEARCH: case H_LOCK: case H_VIEW_DETAILS:
  case H_TOGGLE: case H_LATER: case H_EARLIER: case H_NEXT: case H_PREV: case H_OPEN_PLAYER: case H_STOP: case H_SHUFFLE: case H_REPEAT: case H_FILM_DETAILS: case H_DELAY_OPEN: case H_DELAY: case H_QUALITY:
  case H_ZOOM_IN: case H_ZOOM_OUT: case H_SLIDES:
  case H_FIELD: case H_SHOW_PASSWORD: case H_CHECK: case H_CONNECT: case H_LOGIN: case H_USE_PASSWORD: case H_USE_LINK: case H_OTHER: case H_FIND: case H_ENTER:
  case H_CHOOSE: case H_EVERYWHERE: case H_PICKED: case H_PIN: return 1;
  case H_USERS: return s->a == 1;                      /* 1: the name in the header; the settings have one that scrolls */
  case H_PICK: return s->a == P_LANG && !settings_open;
  case H_STICK: return s->a == 1;                      /* 1: that of the setup */
  case H_CLOSE: return s->a == 0;                      /* 1: the Cancel of a question */
  }
  return 0;
}
static int opened(void) { return player_open | settings_open << 1 | users_open << 2 | details_open << 3 | viewer_open << 4 | entry_open << 5 | typing_login << 7 | other_server << 8 | locked << 9 | pad.open << 10 | choosing << 11 | dialog.kind << 16; }
static int act_once(const spot *s)                     /* and what it leads to cannot be pressed before it has been drawn */
{
  spot was = *s;                                       /* a copy: the page may be thrown away */
  const page *p = top_page();
  int state = opened(), r = act(&was);
  if (p != top_page() || login_switching || state != opened()) spot_count = band_count = 0;
  return r;
}
/* one of the things the user waited for has come to its end */
static void it_did(void)
{
  int again = 0;
  if (did.what == DO_NOTHING || did.what == DO_ACCOUNT || login_state != LOGIN_IN) return;
  if (did.what == DO_LINK) {
    if (dialog.kind != D_LINK) return;
    if (did.ok) str_copy(dialog.link, sizeof dialog.link, did.text); else dialog.kind = D_NONE;
  }
  if (did.what == DO_SAVE && dialog.kind == D_SAVE) { int stopped = dialog.what; dialog.kind = D_NONE; if (stopped && !did.ok) { note(T(S_SAVE_STOPPED), 0); return; } }
  if (!did.ok) { note(did.text[0] ? did.text : T(S_FAILED), 1); if (did.what == DO_DISMISS && top_page() && top_page()->fill == FILL_NOTICES) refresh(depth - 1); return; }
  if (did.what == DO_FAVE) {
    subject.fav = !subject.fav;
    for (int d = 0; d < depth; d++) {
      page *p = stack[d];
      for (int k = 0; k < p->rows && (p->loaded || !p->busy); k++) for (int i = 0; i < p->r[k].count; i++) if (p->r[k].items[i].id == subject.id && p->r[k].items[i].kind == subject.kind) p->r[k].items[i].fav = subject.fav;
      if (p->fill == FILL_FAVES || p->fill == FILL_HOME) refresh(d);
    }
    note(T(subject.fav ? S_FAVE_ADDED : S_FAVE_REMOVED), 0);
  }
  if (did.what == DO_DELETE) { note(T(S_DELETED), 0); again = 1; }
  if (did.what == DO_RENAME) again = 1;
  if (did.what == DO_FOLDER) again = 1;
  if (did.what == DO_SAVE) { note(did.text[0] ? did.text : T(S_SAVED), did.text[0] != 0); for (int d = 0; d < depth; d++) if (stack[d]->fill == FILL_STICK) refresh(d); }
  if (did.what == DO_STATUS) cloud_account();
  if (again) { if (did.what != DO_FOLDER) details_open = viewer_open = 0; for (int d = 0; d < depth; d++) refresh(d); }
}

/* ---- touches ---- */
static int viewer_on(void) { return !locked && !pad.open && viewer_open && !player_open && !details_open && !entry_open && !dialog.kind && !driving; }
static void keep_in(void)                              /* the zoomed picture stays where it can be seen */
{
  float m = 0.5f / (vw.zoom_to > 1 ? vw.zoom_to : 1);
  if (vw.x < m) vw.x = m;
  if (vw.x > 1 - m) vw.x = 1 - m;
  if (vw.y < m) vw.y = m;
  if (vw.y > 1 - m) vw.y = 1 - m;
}
static float shown_w, shown_h;                         /* how large the picture is at zoom 1 */
static int viewer_touch(int kind, float x, float y, u32 ticks)
{
  float dx = x - finger.x, dy = y - finger.y;
  if (!finger.drag && kind == 2 && (dx > 14 || dx < -14 || dy > 14 || dy < -14)) { finger.drag = 5; finger.lx = x; finger.ly = y; pressed.id = H_NONE; vw.slides = 0; return UI_NOTHING; }
  if (finger.drag == 5 && kind == 2) {
    if (vw.zoom_to > 1) { if (shown_w > 1 && shown_h > 1) { vw.x -= (x - finger.lx) / (shown_w * vw.zoom); vw.y -= (y - finger.ly) / (shown_h * vw.zoom); keep_in(); } } else vw.dx += x - finger.lx;
    float t = (float)(ticks - finger.t);
    if (t > 0) { set_v = set_v * 0.4f + (x - finger.lx) / t * 600; finger.t = ticks; }
    finger.lx = x; finger.ly = y;
    return UI_NOTHING;
  }
  if (kind != 1) return UI_NOTHING;
  int drag = finger.drag;
  spot s = pressed;
  finger.on = finger.drag = 0; pressed.id = H_NONE;
  if (drag) {
    float v = ticks - finger.t > 90 ? 0 : set_v;
    set_v = 0;
    if (vw.zoom_to <= 1 && x > -500) { if (vw.dx < -pw / 4 || (v < -350 && vw.dx < -20)) step_picture(1, 0); else if (vw.dx > pw / 4 || (v > 350 && vw.dx > 20)) step_picture(-1, 0); }
    return UI_NOTHING;
  }
  if (x < -500) return UI_NOTHING;
  if (s.id != H_NONE) return x >= s.x - 12 && x < s.x + s.w + 12 && y >= s.y - 12 && y < s.y + s.h + 12 ? act_once(&s) : UI_NOTHING;
  if (vw.tap && ticks - vw.tap < 350 && x - vw.tx < 60 && vw.tx - x < 60 && y - vw.ty < 60 && vw.ty - y < 60) {      /* twice: zoomed to where it was touched, and back */
    vw.tap = 0; vw.slides = 0;
    if (vw.zoom_to > 1) vw.zoom_to = 1;
    else if (shown_w > 1 && shown_h > 1) { vw.zoom_to = 2.5f; vw.x = 0.5f + (x - (px + pw / 2)) / shown_w; vw.y = 0.5f + (y - (py + ph / 2)) / shown_h; keep_in(); }
    touched = ticks - 3000;
    return UI_NOTHING;
  }
  vw.tap = ticks | 1; vw.tx = x; vw.ty = y;
  touched = ticks - touched < 3000 ? ticks - 3000 : ticks;      /* once: the controls come or go */
  return UI_NOTHING;
}
static int bar_page(float k) { int n = (int)(k / 0.995f * (float)(vw.pages - 1) + 0.5f); return n < 0 ? 0 : n > vw.pages - 1 ? vw.pages - 1 : n; }
static int touch(int kind, float x, float y, u32 ticks)
{
  now = ticks;
  if (login_switching && !locked) { if (kind == 1) finger.on = finger.drag = 0; pressed.id = H_NONE; return UI_NOTHING; }      /* what is on the screen belongs to the one who goes */
  if (kind == 0) {
    int over_film = !locked && player_open && !dialog.kind && !entry_open && pl.film && pl.show == SHOW_PAUSE && ticks - touched > 3000;
    int flying = *scroll_v > 150 || *scroll_v < -150;
    memset(&finger, 0, sizeof finger);
    finger.on = 1; finger.x = finger.lx = x; finger.y = finger.ly = y; finger.t = finger.t0 = ticks;
    for (int i = 0; i < band_count; i++) if (y >= bands[i].y0 && y < bands[i].y1) { finger.r = bands[i].r; finger.most = bands[i].most; if (finger.r->v > 150 || finger.r->v < -150) flying = 1; finger.r->v = 0; }
    *scroll_v = 0;
    pressed.id = H_NONE; press = 0;
    if (!viewer_on()) touched = ticks;
    if (over_film) return UI_NOTHING;                  /* the first touch only brings the controls */
    for (int i = spot_count - 1; i >= 0; i--) if (x >= spots[i].x && x < spots[i].x + spots[i].w && y >= spots[i].y && y < spots[i].y + spots[i].h) { pressed = spots[i]; break; }
    if (flying && !on_down(&pressed)) { pressed.id = H_NONE; return UI_NOTHING; }      /* or stops what flies */
    if (pressed.id != H_NONE && on_down(&pressed)) {
      spot s = pressed;
      finger.drag = 6; finger.r = 0;
      int r = act_once(&s);
      finger.on = 1; finger.drag = 6;                  /* whatever became of the page: this finger has done its one thing */
      if (!locked || s.id == H_PIN) pressed = s;       /* it stays lit until the finger is lifted */
      return r;
    }
    if (pressed.id == H_BAR) finger.drag = 3;
    if (pressed.id == H_KEY) {                         /* a key types when pressed: a finger that slides or lifts beside it still counts */
      int cap, n = (int)strlen(field_text(&cap)), r;
      finger.drag = 4; r = act(&pressed);
      memset(&held, 0, sizeof held); held.key = pressed.a; held.t = ticks; held.at = -1; held.typed = (int)strlen(field_text(&cap)) > n;
      return r;
    }
  }
  if (finger.drag == 4 && kind && held.open) held.at = y >= held.y - 60 && y < held.y + held.h && x >= held.x && x < held.x + held.w * (float)held.n ? (int)((x - held.x) / held.w) : -1;
  if (finger.drag == 4 && kind == 1) { if (held.open && held.at >= 0 && held.typed) { type(K_DELETE); type(held.alt[held.at]); } memset(&held, 0, sizeof held); }      /* the accent in place of the letter */
  if (finger.drag == 4 && kind != 1) return UI_NOTHING;
  if (!finger.on) return UI_NOTHING;
  if (finger.drag == 6) { if (kind == 1) { finger.on = finger.drag = 0; pressed.id = H_NONE; } return UI_NOTHING; }
  if (viewer_on() && finger.drag != 3 && finger.drag != 4) return viewer_touch(kind, x, y, ticks);
  if (finger.drag == 3 && kind != 1 && bar_w > 0) { float k = (x - bar_x) / bar_w; bar_at = k < 0 ? 0 : k > 0.995f ? 0.995f : k; touched = ticks; return UI_NOTHING; }
  if (kind == 2) {
    float dx = x - finger.x, dy = y - finger.y, ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    if (!finger.drag && (ax > 14 || ay > 14)) { finger.drag = finger.r && ax > ay ? 2 : 1; finger.lx = x; finger.ly = y; pressed.id = H_NONE; }
    if (!finger.drag || (finger.drag == 2 && !finger.r)) return UI_NOTHING;
    float d = finger.drag == 2 ? finger.lx - x : finger.ly - y, t = (float)(ticks - finger.t), *at = finger.drag == 2 ? &finger.r->x : scroll_y, *v = finger.drag == 2 ? &finger.r->v : scroll_v;
    *at += d;
    if (t > 0) { *v = *v * 0.4f + d / t * 1000 * 0.6f; finger.t = ticks; }
    finger.lx = x; finger.ly = y;
  }
  if (kind == 1) {
    int drag = finger.drag;
    spot s = pressed;
    finger.on = 0; finger.drag = 0; pressed.id = H_NONE;
    if (drag == 3) { float k = bar_at; bar_at = -1; if (k < 0 || x < -500) return UI_NOTHING; if (bar_pages) { if (viewer_on() && vw.doc) show_picture(bar_page(k), 0); return UI_NOTHING; } if (!pl.length) return UI_NOTHING; ui_from = (u32)(k * (float)pl.length); return UI_SEEK; }
    if (drag) { if (ticks - finger.t > 90) { *scroll_v = 0; if (finger.r) finger.r->v = 0; } return UI_NOTHING; }      /* held still before it was lifted */
    if (s.id != H_NONE && x >= s.x - 12 && x < s.x + s.w + 12 && y >= s.y - 12 && y < s.y + s.h + 12) return act_once(&s);
  }
  return UI_NOTHING;
}
int ui_touch(int kind, int x, int y, u32 ticks)
{
  os_lock(LOCK_UI);
  auto_lock();
  int r = touch(kind, (float)x, (float)y, ticks);
  moving = 1;
  os_unlock(LOCK_UI);
  return r;
}

/* ---- pieces ---- */
static void centred(int size, float cx, float y, const char *s, float most, u32 rgb, float a) { float w = d_width(size, s); if (w > most) w = most; d_text(size, cx - w / 2, y, s, most, rgb, a); }
static void shades(float top, float bottom, float a)   /* behind what lies over a picture: dark at the edge, gone towards the middle */
{
  float t = (float)(int)(top / 2), b = (float)(int)(bottom / 2);
  d_shade(px, py, pw, t, 0, 0.8f * a, 0.6f * a); d_shade(px, py + t, pw, t, 0, 0.6f * a, 0);
  d_shade(px, py + ph - 2 * b, pw, b, 0, 0, 0.6f * a); d_shade(px, py + ph - b, pw, b, 0, 0.6f * a, 0.8f * a);
}
static void centred_lines(int size, float cx, float y, const char *s, float most, float step, int lines, u32 rgb)
{
  static char t[300];
  for (int n = 0; *s && n < lines; n++) { int next, k = d_fit(size, s, most, &next); str_copy(t, k + 1 < (int)sizeof t ? k + 1 : (int)sizeof t, s); centred(size, cx, y + (float)n * step, t, most, rgb, 1); s += next; }
}
static void right_text(int size, float right, float y, const char *s, float most, u32 rgb, float a) { float w = d_width(size, s); if (w > most) w = most; d_text(size, right - w, y, s, most, rgb, a); }
static float button_width(const char *s, int icon) { return d_width(NORMAL, s) + (icon >= 0 ? 88.0f : 56.0f); }
enum { B_PLAIN, B_STRONG, B_RED };
static void button_icon(int id, int a, float x, float y, float w, float h, int icon, const char *s, int look)      /* icon -1: none */
{
  float p = hot(id, a, 0, x, y, w, h), tw = d_width(NORMAL, s), room = w - (icon >= 0 ? 76 : 36);
  u32 ink = look == B_STRONG ? BACK : look == B_RED ? BACK : INK;
  if (tw > room) tw = room;
  d_box(x + p * 2, y + p * 2, w - p * 4, h - p * 4, 16, look == B_STRONG ? BLUE : look == B_RED ? RED : LIFT, 1 - 0.3f * p);
  float at = x + (w - tw - (icon >= 0 ? 40 : 0)) / 2;
  if (icon >= 0) { d_icon(icon, at + 14, y + h / 2, 30, ink, 1); at += 40; }
  d_text(NORMAL, at, y + h / 2 + 9, s, room, ink, 1);
}
static void button(int id, int a, float x, float y, float w, float h, const char *s, int look) { button_icon(id, a, x, y, w, h, -1, s, look); }
static void round_button(int id, int icon, float cx, float cy, float r, float size, u32 ink, float a)
{
  float p = hot(id, 0, 0, cx - r - 6, cy - r - 6, 2 * r + 12, 2 * r + 12), k = r * (1 - 0.08f * p);
  d_box(cx - k, cy - k, 2 * k, 2 * k, k, p > 0 ? 0x3A4558 : LIFT, 0.85f * a);
  if (icon >= 0) d_icon(icon, cx, cy, size, ink, a);
}
static float icon_button(int id, int a, int b, int icon, float right, float y, float h, u32 ink) { float p = hot(id, a, b, right - 64, y, 64, h); d_icon(icon, right - 32, y + h / 2, 34, p > 0 ? BLUE : ink, 1); return right - 64; }
#define BACK_W 160.0f                                  /* wide, to be hit with the arm stretched out; it reaches over the title, which cannot be pressed */
#define TITLE_X (EDGE + 44)                            /* where a title begins beside it */
static void back_button(float h, float cy, float a) { float p = hot(H_BACK, 0, 0, px, py, BACK_W, h); d_icon(I_BACK, px + EDGE + 10, cy, 52, p > 0 ? BLUE : INK, a); }
static void dots(float cx, float cy, float a)
{
  int t = (int)(now / 250 % 3);
  for (int i = 0; i < 3; i++) d_box(cx + (float)(i - 1) * 22 - 6, cy - 6, 12, 12, 6, BLUE, (i == t ? 1.0f : 0.35f) * a);
  moving = 1;
}
static void switch_at(float right, float cy, float knob, int on) { d_box(right - 68, cy - 19, 68, 38, 19, on ? BLUE : LIFT, 1); d_box(right - 64 + 30 * knob, cy - 15, 30, 30, 15, on ? BACK : INK, 1); }
static void clock_text(char *to_, int cap, u32 ms) { u32 s = ms / 1000; if (s >= 3600) fmt(to_, cap, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60); else fmt(to_, cap, "%d:%02d", s / 60, s % 60); }

/* moves on by itself after the finger has gone, and stops at the ends */
static void roll(float *at, float *v, float most)
{
  if (!finger.on || !finger.drag) {
    if (*v > 5 || *v < -5) { float t = (float)gone; *at += *v * t / 1000; *v -= *v * (t > 200 ? 0.6f : t / 330); moving = 1; } else *v = 0;
  }
  if (most < 0) most = 0;
  if (*at < 0) { *at = 0; *v = 0; }
  if (*at > most) { *at = most; *v = 0; }
}
static void scroll_bar(float at, float most, float top, float bottom)      /* where one is; only to look at */
{
  float h = bottom - top;
  if (most <= 8 || most > 1e8f) return;
  float k = h * h / (h + most);
  if (k < 44) k = 44;
  d_box(px + pw - 8, top + 6 + (h - 12 - k) * at / most, 4, k, 2, INK, 0.22f);
}
/* what is not for the driver: a calm word in place of it */
static void closed(float top, float bottom)
{
  float cy = (top + bottom) / 2, cx = px + pw / 2;
  int n = d_lines(NORMAL, 0, 0, T(S_MOVING_TEXT), pw - 160, 38, 4, DIM, 1, 0);
  float h = 96 + 62 + (float)n * 38, y = cy - h / 2;
  clip_to(px, top, pw, bottom - top);
  d_box(cx - 48, y, 96, 96, 48, CARD, 1);
  d_icon(I_CAR, cx, y + 48, 52, BLUE, 1);
  centred(BIG, cx, y + 146, T(S_MOVING), pw - 60, INK, 1);
  for (const char *s = T(S_MOVING_TEXT); *s && n > 0; n--) {      /* each line in the middle */
    int next, k = d_fit(NORMAL, s, pw - 160, &next);
    static char line[200];
    str_copy(line, k + 1 < (int)sizeof line ? k + 1 : (int)sizeof line, s);
    centred(NORMAL, cx, y + 192, line, pw - 100, DIM, 1);
    y += 38; s += next;
  }
}

/* ---- days ---- */
static int here(void) { return os_offset() * 60; }
static u32 today(void) { u32 days, secs; os_date(&days, &secs); long t = ((long)days - 719528) * 86400L + (long)secs + here(); return t > 0 ? (u32)(t / 86400) : 0; }      /* days since 1970, on this side of the world */
static u32 local(u32 utc) { int o = here(); return o < 0 && utc < (u32)-o ? 0 : utc + (u32)o; }
static void day_of(u32 days, int *y, int *m, int *d)   /* m: 0 to 11 */
{
  u32 z = days + 719468, era = z / 146097, doe = z - era * 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
  *d = (int)(doy - (153 * mp + 2) / 5) + 1; *m = (int)(mp < 10 ? mp + 2 : mp - 10); *y = (int)(yoe + era * 400) + (*m < 2);
}
static const char *day_text(u32 day, char *t, int cap)
{
  int y, m, d;
  u32 t0 = today();
  day_of(day, &y, &m, &d);
  int n = day == t0 ? fmt(t, cap, "%s, ", T(S_TODAY)) : day == t0 + 1 ? fmt(t, cap, "%s, ", T(S_TOMORROW)) : fmt(t, cap, "%s, ", T(S_SUNDAY + (int)((day + 4) % 7)));
  fmt(t + n, cap - n, T(S_DATE), d, T(S_JANUARY + m));
  return t;
}

/* ---- the head of every page ---- */
static float header(const char *title, int back, int icons)      /* icons 1: search and settings, 2: the item's details. Gives where the page begins */
{
  float h = HEAD, x = px + EDGE, cy = py + h / 2, right = px + pw - 10;
  clip_to(px, py, pw, ph);
  d_box(px, py, pw, h, 0, BACK, 1);
  if (back) { back_button(h, cy, 1); x = px + TITLE_X; }
  if (tile) right = icon_button(H_FULL, 0, 0, I_FULL, right, py, h, INK);
  if (icons == 1) {
    right = icon_button(H_SETTINGS, 0, 0, I_SETTINGS, right, py, h, INK);
    if (!tile && !driving) right = icon_button(H_SEARCH, 0, 0, I_SEARCH, right, py, h, INK);      /* it needs the keyboard, and the small place has no room for that */
  }
  if (icons == 2 && !driving) right = icon_button(H_VIEW_DETAILS, 0, 0, I_MORE, right, py, h, INK);
  if (icons == 1 && !back && g_set.pin[0]) right = icon_button(H_LOCK, 0, 0, I_LOCK, right, py, h, INK);
  if (!back && g_set.name[0]) {                        /* the home page says who is signed in, and leads to the others */
    float w = d_width(SMALL, g_set.name);
    if (w > 190) w = 190;
    float p = hot(H_USERS, 1, 0, right - w - 54, py, w + 54, h);
    d_icon(I_USER, right - w - 34, cy, 28, p > 0 ? BLUE : DIM, 1);
    d_text(SMALL, right - w - 14, cy + 7, g_set.name, 190, p > 0 ? BLUE : DIM, 1); right -= w + 60;
  }
  d_text(back ? NORMAL : BIG, x, cy + (back ? 9 : 14), title, right - x - 10, INK, 1);
  return py + h;
}

/* ---- one file, as a line or a card ---- */
static const u8 KIND_ICON[] = { I_FOLDER, I_IMAGE, I_SONG, I_TEXT, I_DOC, I_VIDEO, I_FILE, I_CALENDAR, I_BELL };
static const u32 KIND_INK[] = { BLUE, GREEN, 0xC3A0FF, 0x9FC3E8, 0xFFB070, 0xFF97A5, DIM, BLUE, GOLD };
static const short KIND_NAME[] = { S_K_FOLDER, S_K_IMAGE, S_K_SONG, S_K_TEXT, S_K_DOC, S_K_VIDEO, S_K_OTHER, S_CALENDAR, S_NOTICES };
static int kind_of(const item *i) { return i->kind >= 0 && i->kind <= K_NOTICE ? i->kind : K_OTHER; }
static int unplayable(const item *i) { return i->kind == K_SONG && !i->playable; }
static void play_sign(float cx, float cy, float r) { d_box(cx - r, cy - r, 2 * r, 2 * r, r, BACK, 0.72f); d_icon(I_PLAY, cx + r * 0.06f, cy, r * 1.05f, INK, 1); }
/* its preview, and until there is one the sign of what it is */
static void picture(const item *i, int size, float x, float y, float w, float h, float round, float a)
{
  u32 since = 0;
  float aspect = 1, s = w < h ? w : h;
  int failed, k = kind_of(i), near_ = y + h > view.y - 100 && y < view.y + view.h + 200 && x < px + pw + 170 && x + w > px - 100;      /* a little ahead of being seen */
  int slot = near_ && !driving && k != K_FOLDER ? art_get(i, size, now, &since, &aspect, &failed) : -1;
  float in = slot < 0 ? 0 : now - since < 220 ? (float)(now - since) / 220 : 1;
  if (in < 1) { d_box(x, y, w, h, round, CARD, a); d_box(x, y, w, h, round, KIND_INK[k], 0.07f * a); d_icon(KIND_ICON[k], x + w / 2, y + h / 2, s * (s < 100 ? 0.56f : 0.36f), KIND_INK[k], (unplayable(i) ? 0.4f : 1) * a * (1 - in)); }
  if (slot >= 0) d_art(slot, aspect, x, y, w, h, round, in * a);
  if (slot >= 0 && in < 1) moving = 1;
  if (k == K_VIDEO && slot >= 0) play_sign(x + w / 2, y + h / 2, s < 100 ? 15 : 26);
}
static void card(const item *i, int shape, int r, int k, float x, float y)
{
  float w = shape == SHAPE_WIDE ? 288 : 160, h = shape == SHAPE_WIDE ? 162 : 160;
  if (x > px + pw + 170 || x + w < px - 100 || y > view.y + view.h + 200 || y + h + 60 < view.y - 100) return;
  float p = hot(H_CARD, r, k, x, y, w, h + 58), in = 5 * p;
  picture(i, ART_SMALL, x + in, y + in, w - 2 * in, h - 2 * in, 12, 1 - 0.25f * p);
  if (i->fav) { d_box(x + w - 38, y + 8, 30, 30, 15, BACK, 0.72f); d_icon(I_STAR_ON, x + w - 23, y + 23, 20, GOLD, 1); }
  d_text(SMALL, x, y + h + 26, i->name, w, unplayable(i) ? FAINT : INK, 1);
  d_text(SMALL, x, y + h + 50, i->sub, w, DIM, 1);
}
static int is_playing(const item *i) { return pl.show != SHOW_NOTHING && i->kind == K_SONG && pl.now.kind == K_SONG && pl.now.id == i->id; }
#define LINE_H 84.0f
static float list_line(const page *p, const item *i, int r, int k, float y)
{
  float x = px + EDGE, w = pw - 2 * EDGE;
  int off = unplayable(i), more = !choosing, on = is_playing(i);
  (void)p;
  if (y > view.y + view.h + 100 || y + LINE_H < view.y) return y + LINE_H;
  float q = hot(H_CARD, r, k, x - 8, y, w + 8 - (more ? 64 : 0), LINE_H);
  if (q > 0) d_box(x - 10, y + 2, w + 20, LINE_H - 5, 14, CARD, q);
  picture(i, ART_SMALL, x, y + 12, 60, 60, 12, 1);
  float tx = x + 78, tw = w - 78 - (more ? 60 : 30), star = i->fav ? 30 : 0;
  float n = d_text(NORMAL, tx, y + 37, i->name, tw - star, on ? BLUE : off ? FAINT : INK, 1);
  if (i->fav) d_icon(I_STAR_ON, tx + n + 18, y + 28, 20, GOLD, 1);
  d_text(SMALL, tx, y + 65, off ? T(S_SONG_FORMAT) : i->sub, tw, off ? FAINT : DIM, 1);
  if (more) icon_button(H_DETAILS, r, k, I_MORE, x + w + 14, y, LINE_H, FAINT);
  else d_icon(I_ON, x + w - 14, y + LINE_H / 2, 30, FAINT, 1);
  d_box(tx, y + LINE_H - 1, w - 78, 1, 0, LINE, 1);
  return y + LINE_H;
}
static void event_where(char *t, int cap, const item *i, int day)      /* cloud.c writes "day time-time, place" for one who sees nothing else; here the times stand beside it, and in the calendar the day over it */
{
  static char at[12];
  const char *s = i->sub, *all = T(S_C_ALL_DAY);
  int k = str_find(s, ", "), n = 0, end = k < 0 ? (int)strlen(s) : k;
  if (i->all_day && k >= 0 && str_find(s + k + 2, all) == 0) { int m = k + 2 + (int)strlen(all); k = str_find(s + m, ", ") == 0 ? m : -1; }
  if (!i->all_day) { u32 a = local(i->time); fmt(at, sizeof at, " %02d:%02d", a / 3600 % 24, a / 60 % 60); int m = str_find(s, at); if (m >= 0 && m < end) end = m; }
  t[0] = 0;
  if (day && end < cap) { str_copy(t, end + 1, s); n = end; }
  if (k >= 0) fmt(t + n, cap - n, n ? " \xC2\xB7 %s" : "%s", s + k + 2);
}
static float event_line(const item *i, int r, int k, float y)
{
  static char where[120];
  static char t[60];
  float x = px + EDGE, w = pw - 2 * EDGE, h = 84;
  if (y > view.y + view.h + 100 || y + h < view.y) return y + h;
  if (top_page() && top_page()->fill != FILL_EVENTS) { float q = hot(H_CARD, r, k, x - 8, y, w + 16, h); if (q > 0) d_box(x - 10, y + 2, w + 20, h - 5, 14, CARD, q); }
  u32 a = local(i->time), b = local(i->end);
  if (i->all_day) d_lines(SMALL, x, y + (d_width(SMALL, T(S_ALL_DAY)) > 98 ? 37 : 48), T(S_ALL_DAY), 98, 24, 2, DIM, 1, 1);
  else {
    fmt(t, sizeof t, "%02d:%02d", a / 3600 % 24, a / 60 % 60); d_text(NORMAL, x, y + 37, t, 100, INK, 1);
    if (i->end > i->time) { fmt(t, sizeof t, "%02d:%02d", b / 3600 % 24, b / 60 % 60); d_text(SMALL, x, y + 65, t, 100, DIM, 1); }
  }
  d_box(x + 104, y + 14, 5, h - 28, 2.5f, BLUE, 1);
  int all = top_page() && top_page()->fill == FILL_EVENTS;
  event_where(where, sizeof where, i, !all);
  int place = where[0] != 0;
  d_text(NORMAL, x + 128, y + (place ? 37 : 51), i->name, w - 128, INK, 1);
  if (place && all) d_icon(I_PLACE, x + 137, y + 58, 20, DIM, 1);
  if (place) d_text(SMALL, x + (all ? 154 : 128), y + 65, where, w - (all ? 154 : 128), DIM, 1);
  return y + h;
}
static float notice_line(const item *i, int r, int k, float y)
{
  float x = px + EDGE, w = pw - 2 * EDGE, tw = w - 60 - 72;
  int n = d_lines(NORMAL, 0, 0, i->name, tw, 34, 3, INK, 1, 0), m = i->sub[0] ? d_lines(SMALL, 0, 0, i->sub, tw, 28, 2, DIM, 1, 0) : 0;
  float h = 34 + (float)n * 34 + (float)m * 28;
  if (h < 88) h = 88;
  if (y > view.y + view.h || y + h < view.y) return y + h + 12;
  d_box(x, y, w, h, 16, CARD, 1);
  d_icon(I_BELL, x + 32, y + 40, 28, GOLD, 1);
  d_lines(NORMAL, x + 60, y + 42, i->name, tw, 34, 3, INK, 1, 1);
  if (m) d_lines(SMALL, x + 60, y + 38 + (float)n * 34, i->sub, tw, 28, 2, DIM, 1, 1);
  icon_button(H_DISMISS, r, k, I_CLOSE, x + w - 4, y, h, DIM);
  return y + h + 12;
}

/* ---- a text ---- */
static void clean_marks(page *p)                       /* takes the signs for bold and code out of Markdown: they only disturb here */
{
  char *o = p->text;
  for (const char *s = p->text; *s; ) {
    if ((s[0] == '*' && s[1] == '*') || (s[0] == '_' && s[1] == '_')) { s += 2; continue; }
    if (s[0] == '`' && s[1] != '`' && (s == p->text || s[-1] != '`')) { s++; continue; }
    *o++ = *s++;
  }
  *o = 0; p->text_n = (u32)(o - p->text);
}
enum { L_TEXT, L_HEAD, L_HEAD2, L_DOT, L_MORE, L_RULE, L_EMPTY };      /* L_MORE: a bullet's next lines */
/* one line on the screen from s on. was: the kind of the line before. Gives its height */
static float text_line(const char *s, int begins, int was, float w, int *kind, int *skip, int *n, int *next)
{
  *kind = L_TEXT; *skip = 0;
  if (*s == '\n') { *kind = L_EMPTY; *n = 0; *next = 1; return 22; }
  if (doc.md && begins) {
    int k = 0, sp = 0;
    while (s[k] == '#' && k < 6) k++;
    if (k && s[k] == ' ') { *kind = k < 2 ? L_HEAD : L_HEAD2; *skip = k + 1; }
    while (s[sp] == ' ' && sp < 8) sp++;
    if ((s[sp] == '-' || s[sp] == '*' || s[sp] == '+') && s[sp + 1] == ' ') { *kind = L_DOT; *skip = sp + 2; }
    if ((s[0] == '-' && s[1] == '-' && s[2] == '-') || (s[0] == '`' && s[1] == '`' && s[2] == '`')) { for (k = 0; s[k] && s[k] != '\n'; ) k++; *kind = s[0] == '-' ? L_RULE : L_EMPTY; *n = 0; *next = k + (s[k] != 0); return 30; }
  } else if (doc.md && !begins) *kind = was == L_DOT || was == L_MORE ? L_MORE : was;
  *n = d_fit(*kind == L_HEAD ? BIG : NORMAL, s + *skip, *kind == L_DOT || *kind == L_MORE ? w - 34 : w, next);
  *next += *skip;
  return *kind == L_HEAD ? 58 : *kind == L_HEAD2 ? 50 : 38;
}
/* the text is gone through once, some of it with each frame, and every eighth line is noted; to draw, one begins at the mark before what is seen */
static float show_text(page *p, float top, float y0, float bottom)      /* y0: where the text begins on the screen, scrolled. Gives its height so far */
{
  float w = pw - 2 * EDGE;
  if (!p->text) return 0;
  if (doc.p != p || doc.w != w) {
    int fresh = doc.p != p;
    doc_free();
    doc.p = p; doc.w = w; doc.md = has_end(p->about.path, ".md") || has_end(p->about.path, ".markdown");
    if (fresh && doc.md) clean_marks(p);
    doc.room = (int)(p->text_n / 8) + 2;
    doc.m = os_alloc((size_t)doc.room * sizeof *doc.m);
  }
  if (!doc.m) return 0;
  int kind, skip, n, next;
  for (int k = 0; k < 1200 && !doc.done; k++) {
    const char *s = p->text + doc.at;
    if (!*s || doc.at >= p->text_n) { doc.done = 1; break; }
    if (doc.since++ % 8 == 0 && doc.marks < doc.room) { doc.m[doc.marks].at = doc.at; doc.m[doc.marks].y = doc.y; doc.m[doc.marks++].kind = doc.kind; }
    doc.y += text_line(s, !doc.at || s[-1] == '\n', doc.kind, w, &kind, &skip, &n, &next);
    doc.kind = kind; doc.at += (u32)next;
  }
  if (!doc.done) moving = 1;
  int a = 0, b = doc.marks;
  while (a < b) { int m = (a + b) / 2; if (y0 + doc.m[m].y < top - 60) a = m + 1; else b = m; }
  if (a) a--;
  if (!doc.marks) return doc.y;
  u32 at = doc.m[a].at;
  float y = y0 + doc.m[a].y, x = px + EDGE;
  for (int was = doc.m[a].kind; at < doc.at && y < bottom + 40; was = kind) {
    const char *s = p->text + at;
    float h = text_line(s, !at || s[-1] == '\n', was, w, &kind, &skip, &n, &next);
    if (y + h > top - 20) {
      if (kind == L_DOT) d_box(x + 8, y + 15, 9, 9, 4.5f, BLUE, 1);
      if (kind == L_RULE) d_box(x, y + 14, w, 2, 0, LINE, 1);
      if (n) d_slice(kind == L_HEAD ? BIG : NORMAL, x + (kind == L_DOT || kind == L_MORE ? 34 : 0), y + (kind == L_HEAD ? 42 : kind == L_HEAD2 ? 36 : 28), s + skip, n, kind == L_HEAD ? INK : kind == L_HEAD2 ? BLUE : 0xD5DAE3, 1);
    }
    y += h; at += (u32)next;
  }
  return doc.y;
}

/* ---- the pages ---- */
static float update_note(float y)                     /* a newer version is out, at the top of the home page */
{
  static char t[200];
  if (tile || !g_set.update_check || !update_ready || update_seen || str_eq(update_version, g_set.skip_update)) return y;      /* the tile has no room for it */
  fmt(t, sizeof t, T(S_UPDATE), update_version);
  float x = px + EDGE, w = pw - 2 * EDGE;
  int n = d_lines(NORMAL, x + 24, y + 44, t, w - 48, 36, 4, INK, 1, 0);
  float h = 44 + (float)n * 36 + 80;
  d_box(x, y + 4, w, h, 18, CARD, 1);
  d_lines(NORMAL, x + 24, y + 44, t, w - 48, 36, 4, INK, 1, 1);
  float a = button_width(T(S_LATER), -1), b = button_width(T(S_SKIP_VERSION), -1);
  button(H_UPDATE_OK, 0, x + 24, y + h - 80, a, 64, T(S_LATER), 1);
  button(H_UPDATE_SKIP, 0, x + 40 + a, y + h - 80, b, 64, T(S_SKIP_VERSION), 0);
  return y + h + 24;
}
static float home_tiles(float y)
{
  static const u8 ICON[6] = { I_FOLDER, I_IMAGE, I_SONG, I_CALENDAR, I_STAR_ON, I_BELL }, KIND[6] = { K_FOLDER, K_IMAGE, K_SONG, K_EVENT, K_NOTICE, K_VIDEO };
  static const short NAME[6] = { S_FILES, S_PHOTOS, S_MUSIC, S_CALENDAR, S_FAVES, S_NOTICES };
  float gap = 14, w = (pw - 2 * EDGE - 2 * gap) / 3, h = tile ? 92 : 116;
  for (int i = 0; i < 6; i++) {
    float x = px + EDGE + (float)(i % 3) * (w + gap), t = y + (float)(i / 3) * (h + gap), q = hot(H_TILE, i, 0, x, t, w, h);
    d_box(x + 2 * q, t + 2 * q, w - 4 * q, h - 4 * q, 18, q > 0 ? LIFT : CARD, 1);
    d_icon(ICON[i], x + 34, t + (tile ? 32 : 40), tile ? 34 : 40, KIND_INK[KIND[i]], 1);
    d_text(NORMAL, x + 16, t + h - (tile ? 16 : 22), T(NAME[i]), w - 28, INK, 1);
  }
  y += 2 * h + gap + 14;
  float w1 = pw - 2 * EDGE, q;
  static item before_;
  if (!pl.active && last_there(&before_) && !(driving && before_.kind == K_VIDEO)) {      /* it goes on after the car was off */
    q = hot(H_CONTINUE, 0, 0, px + EDGE, y, w1, 64);
    d_box(px + EDGE + 2 * q, y + 2 * q, w1 - 4 * q, 64 - 4 * q, 18, q > 0 ? LIFT : CARD, 1);
    d_icon(I_PLAY, px + EDGE + 34, y + 32, 28, BLUE, 1);
    float k = d_text(NORMAL, px + EDGE + 66, y + 41, T(S_CONTINUE), 200, INK, 1);
    d_text(SMALL, px + EDGE + 84 + k, y + 40, before_.name, w1 - k - 110, DIM, 1);
    y += 64 + 14;
  }
  q = hot(H_STICK, 0, 0, px + EDGE, y, w1, 64);      /* what was saved: it is there without internet, too */
  d_box(px + EDGE + 2 * q, y + 2 * q, w1 - 4 * q, 64 - 4 * q, 18, q > 0 ? LIFT : CARD, 1);
  d_icon(I_SAVE, px + EDGE + 34, y + 32, 30, DIM, 1); d_text(NORMAL, px + EDGE + 66, y + 41, T(S_STICK), w1 - 120, INK, 1); d_icon(I_ON, px + EDGE + w1 - 26, y + 32, 28, FAINT, 1);
  if (is_saving() && dialog.kind != D_SAVE) {          /* hidden: here one gets back to it */
    static char part_[60];
    fmt(part_, sizeof part_, "%d %%", saved_part(&did));
    float w2 = 150, x2 = px + EDGE + w1 - w2, k = hot(H_SAVE_SHOW, 0, 0, x2, y, w2, 64);
    d_box(x2 + 2 * k, y + 2 * k, w2 - 4 * k, 64 - 4 * k, 18, LIFT, 1); centred(NORMAL, x2 + w2 / 2, y + 41, part_, w2 - 20, BLUE, 1);
  }
  return y + 64 + 22;
}
static float folder_bar(const page *p, float y)        /* where one is, and how it is shown */
{
  static char t[460];
  float right = px + pw - 10, x = px + EDGE, h = 64;
  if (!choosing) {
    if (p->about.can_write && !driving && !tile) right = icon_button(H_NEW_FOLDER, 0, 0, I_NEW_FOLDER, right, y, h, INK);
    right = icon_button(H_GRID, 0, 0, g_set.grid ? I_LIST : I_GRID, right, y, h, INK);
    const char *s = T(SORT_NAMES[g_set.sort >= 0 && g_set.sort < SORTS ? g_set.sort : 0]);
    float w = d_width(SMALL, s) + 58, q = hot(H_SORT, 0, 0, right - w, y, w, h);
    d_icon(I_SORT, right - w + 20, y + h / 2, 26, q > 0 ? BLUE : INK, 1); d_text(SMALL, right - w + 40, y + h / 2 + 7, s, w, q > 0 ? BLUE : INK, 1);
    right -= w + 10;
  }
  /* Files > Trips > Norway: what does not fit goes from the left */
  int n = fmt(t, sizeof t, "%s", p->about.path[0] && !str_eq(p->about.path, "/") ? T(S_FILES) : "");      /* at the top the title says it already */
  for (const char *s = p->about.path; *s && n < (int)sizeof t - 8; ) {
    if (*s == '/') { if (s[1]) n += fmt(t + n, (int)sizeof t - n, " \xE2\x80\xBA "); s++; continue; }
    int k = 0;
    while (s[k] && s[k] != '/') k++;
    if (n + k >= (int)sizeof t - 8) break;
    memcpy(t + n, s, (size_t)k); n += k; t[n] = 0; s += k;
  }
  static char many[60];
  int count = p->rows && p->loaded ? p->r[0].total : 0;
  if (count) fmt(many, sizeof many, T(S_ITEMS), count);
  if (count && !n) { d_text(SMALL, x, y + h / 2 + 7, many, right - x, DIM, 1); return y + h + 4; }
  if (count) d_text(SMALL, x, y + 54, many, right - x, DIM, 1);
  const char *s = t;
  while (d_width(SMALL, s) > right - x) { int k = str_find(s + 1, "\xE2\x80\xBA"); if (k < 0) break; s += 1 + k; }
  d_text(SMALL, x, y + (count ? 27 : h / 2 + 7), s, right - x, count ? INK : DIM, 1);
  return y + h + 4;
}
static int same_folder(const char *a, const char *b)
{
  int i = 0, last = 0;
  while (a[i] && a[i] == b[i]) { if (a[i] == '/') last = i; i++; }
  for (int k = last + 1; a[k]; k++) if (a[k] == '/') return 0;
  for (int k = last + 1; b[k]; k++) if (b[k] == '/') return 0;
  return a[0] && b[0];
}
static const char *folder_of(const char *path)         /* the name of the folder it lies in */
{
  static char t[160];
  int end = 0, from = 0;
  for (int i = 0; path[i]; i++) if (path[i] == '/') end = i;
  for (int i = 0; i < end; i++) if (path[i] == '/') from = i + 1;
  if (path[0] == 'u') return T(S_STICK);
  if (end - from < 1) return T(S_FILES);
  str_copy(t, end - from + 1 < (int)sizeof t ? end - from + 1 : (int)sizeof t, path + from);
  return t;
}
static float grid_cards(page *p, int k, float y)       /* the cards of a folder */
{
  row *r = &p->r[k];
  float w = 160, h = 160;
  int across = (int)((pw - 2 * EDGE + 20) / (w + 20));
  if (across < 1) across = 1;
  float gap = across > 1 ? (pw - 2 * EDGE - w * (float)across) / (float)(across - 1) : 0;
  for (int i = 0; i < r->count; i++) card(&r->items[i], SHAPE_SQUARE, k, i, px + EDGE + (float)(i % across) * (w + gap), y + 6 + (float)(i / across) * (h + 78));
  return y + 6 + (float)((r->count + across - 1) / across) * (h + 78);
}
static float grid_photos(page *p, int k, float y)      /* a wall of them, month by month */
{
  static char t[60];
  row *r = &p->r[k];
  int across = pw > 600 ? 4 : 3, n = 0, month = -1;
  float gap = 6, side = (pw - 2 * EDGE - gap * (float)(across - 1)) / (float)across;
  for (int i = 0; i < r->count; i++) {
    const item *it = &r->items[i];
    int yy, m, d;
    day_of(local(it->time) / 86400, &yy, &m, &d);
    if (it->time && yy * 12 + m != month) {
      if (n) y += side + gap;
      n = 0; month = yy * 12 + m;
      if (y < view.y + view.h && y + 58 > view.y) { fmt(t, sizeof t, "%s %d", T(S_JANUARY + m), yy); d_text(NORMAL, px + EDGE, y + 40, t, pw - 60, INK, 1); }
      y += 58;
    }
    if (n == across) { n = 0; y += side + gap; }
    float x = px + EDGE + (float)n * (side + gap);
    if (y < view.y + view.h + 200 && y + side > view.y - 100) {
      float q = hot(H_CARD, k, i, x, y, side, side), in = 4 * q;
      picture(it, ART_SMALL, x + in, y + in, side - 2 * in, side - 2 * in, 8, 1 - 0.25f * q);
    }
    n++;
  }
  return y + (n ? side + gap : 0);
}
static float photo_bar(const page *p, float y)         /* from when they are, and in which order */
{
  static char t[60];
  float h = 64, right = px + pw - 10;
  int id = (int)p->about.id;
  if (!id) str_copy(t, sizeof t, T(S_ANY_DATE)); else if (id % 16) fmt(t, sizeof t, "%s %d", T(S_JANUARY + id % 16 - 1), id / 16); else fmt(t, sizeof t, "%d", id / 16);
  float w = d_width(NORMAL, t) + 66, q = hot(H_PHOTO_DATE, 0, 0, px + EDGE, y, w, h);
  d_box(px + EDGE + q, y + 4 + q, w - 2 * q, h - 8 - 2 * q, 16, q > 0 ? LIFT : CARD, 1);
  d_icon(I_CALENDAR, px + EDGE + 28, y + h / 2, 28, BLUE, 1); d_text(NORMAL, px + EDGE + 50, y + h / 2 + 9, t, w, INK, 1);
  const char *s = T(g_set.photo_sort ? S_OLDEST : S_SORT_NEWEST);
  w = d_width(SMALL, s) + 58; q = hot(H_PHOTO_SORT, 0, 0, right - w, y, w, h);
  d_icon(I_SORT, right - w + 20, y + h / 2, 26, q > 0 ? BLUE : INK, 1); d_text(SMALL, right - w + 40, y + h / 2 + 7, s, w, q > 0 ? BLUE : INK, 1);
  return y + h + 8;
}
static void more_of(page *p, const row *r, float *y, float bottom)      /* there is more on the server: it is fetched before one gets there */
{
  if (r->count >= r->total || p->error[0]) return;
  if (!p->busy && p->loaded && *y < bottom + 900) cloud_fill(p);
  dots(px + pw / 2, *y + 30, 1); *y += 64;
}
static const char *empty_text(const page *p, char *t, int cap)
{
  switch (p->fill) {
  case FILL_SEARCH: if (!p->about.name[0]) return ""; fmt(t, cap, T(S_NOT_FOUND), p->about.name); return t;
  case FILL_PHOTOS: return T(p->about.id ? S_NO_PHOTOS_THEN : S_NO_PHOTOS);
  case FILL_MUSIC: return T(S_NO_MUSIC);
  case FILL_EVENTS: return T(S_NO_EVENTS);
  case FILL_NOTICES: return T(S_NO_NOTICES);
  case FILL_FAVES: return T(S_NO_FAVES);
  case FILL_TEXT: case FILL_STICK_TEXT: return T(S_EMPTY_TEXT);
  case FILL_STICK: return T(S_STICK_EMPTY);
  case FILL_HOME: return "";
  default: return T(S_EMPTY);
  }
}
static void show_page(page *p, float top, float bottom)
{
  static char t[260];
  float in = now - page_since < 180 ? (float)(now - page_since) / 180 : 1;
  int reading = p->fill == FILL_TEXT || p->fill == FILL_STICK_TEXT, growing = p->fill != FILL_HOME && !reading && p->busy && p->loaded, usable = p->loaded, any = 0;
  if (in < 1) moving = 1;
  clip_to(px, top, pw, bottom - top);
  if (driving && (p->fill == FILL_PHOTOS || reading)) { closed(top, bottom); return; }
  scroll_y = &p->y; scroll_v = &p->v;
  static const page *most_of;                          /* page_most is of the page that was drawn last: another one is not held to it */
  if (most_of != p) { most_of = p; page_most = 1e9f; }
  roll(&p->y, &p->v, page_most);
  float y = top - (float)(int)p->y + (float)(int)((1 - in) * 24) + 6, start = y;
  if (p->fill == FILL_HOME) y = home_tiles(update_note(y));
  if (p->fill == FILL_FOLDER) y = folder_bar(p, y);
  if (p->fill == FILL_PHOTOS) y = photo_bar(p, y);
  if (p->fill == FILL_MUSIC && usable && p->rows && p->r[0].count) {
    float w = button_width(T(S_SHUFFLE_ALL), I_SHUFFLE);
    button_icon(H_SHUFFLE_ALL, 0, px + EDGE, y + 6, w, 64, I_SHUFFLE, T(S_SHUFFLE_ALL), B_STRONG);
    fmt(t, sizeof t, T(S_SONGS), p->r[0].total > p->r[0].count ? p->r[0].total : p->r[0].count);
    right_text(SMALL, px + pw - EDGE, y + 45, t, pw - 2 * EDGE - w - 20, DIM, 1);
    y += 84;
  }
  for (int k = 0; usable && k < p->rows; k++) any |= p->r[k].count > 0;
  if (reading) any = p->text_n > 0;
  if (p->error[0] && !p->busy) {
    float w = button_width(T(S_AGAIN), -1);
    int n = d_lines(NORMAL, px + 60, y + 60, p->error, pw - 120, 36, 4, INK, 1, 1);
    button(H_AGAIN, 0, px + 60, y + 50 + (float)n * 36, w, 64, T(S_AGAIN), 0);
    y += 130 + (float)n * 36;
  } else if (!usable) { float at = p->fill == FILL_HOME ? y + 60 : (y + bottom) / 2; dots(px + pw / 2, at, 1); }
  else if (!any && !p->busy) {
    const char *s = empty_text(p, t, sizeof t);
    if (s[0]) {
      static const u8 ICON[9] = { I_FOLDER, I_FOLDER, I_IMAGE, I_SONG, I_SEARCH, I_STAR, I_CALENDAR, I_BELL, I_TEXT };
      float cy = y + (bottom - y) * 0.38f;
      if (cy - 60 < y) cy = y + 60;
      d_icon(p->fill == FILL_STICK ? I_SAVE : reading ? I_TEXT : ICON[p->fill], px + pw / 2, cy - 10, 64, FAINT, 1);
      if (d_width(NORMAL, s) < pw - 120) centred(NORMAL, px + pw / 2, cy + 68, s, pw - 100, DIM, 1); else d_lines(NORMAL, px + 60, cy + 68, s, pw - 120, 36, 3, DIM, 1, 1);
    }
  }
  if (reading && usable && any) {
    y += show_text(p, top, y + 4, bottom) + 10;
    if (p->text_cut && doc.done) { d_text(SMALL, px + EDGE, y + 36, T(S_TEXT_CUT), pw - 2 * EDGE, FAINT, 1); y += 60; }
  }
  if (usable) for (int k = 0; k < p->rows; k++) {
    row *r = &p->r[k];
    if (p->fill == FILL_HOME) {
      if (!r->count) continue;
      const char *all = T(S_SEE_ALL);
      int events = r->items[0].kind == K_EVENT;
      d_text(NORMAL, px + EDGE, y + 36, r->title ? T(r->title) : "", pw - 240, INK, 1);
      if (events || r->more[0] || r->items[0].fav) {
        float w = d_width(SMALL, all) + 30, q = hot(H_ALL, k, 0, px + pw - EDGE - w - 20, y - 6, w + 40, 64);
        d_text(SMALL, px + pw - EDGE - w + 6, y + 35, all, 200, q > 0 ? INK : BLUE, 1); d_icon(I_ON, px + pw - EDGE - 10, y + 28, 24, q > 0 ? INK : BLUE, 1);
      }
      y += 56;
      if (r->shape == SHAPE_LIST) { for (int i = 0; i < r->count; i++) y = events ? event_line(&r->items[i], k, i, y) : list_line(p, &r->items[i], k, i, y); y += 24; continue; }
      float w = r->shape == SHAPE_WIDE ? 288 : 160, h = r->shape == SHAPE_WIDE ? 162 : 160, most = (float)r->count * (w + 16) - 16 - (pw - 2 * EDGE);
      if (band_count < ROWS) { bands[band_count].y0 = y < view.y ? view.y : y; bands[band_count].y1 = y + h + 58; bands[band_count].r = r; bands[band_count++].most = most; }
      roll(&r->x, &r->v, most);
      for (int i = 0; i < r->count; i++) card(&r->items[i], r->shape, k, i, px + EDGE + (float)i * (w + 16) - r->x, y);
      y += h + 58 + 26;
      continue;
    }
    if (p->fill == FILL_PHOTOS) y = grid_photos(p, k, y);
    else if (p->fill == FILL_FOLDER && g_set.grid && !choosing) y = grid_cards(p, k, y);
    else {
      u32 day = 0;
      int folders = 0;
      for (int i = 0; i < r->count; i++) {
        const item *it = &r->items[i];
        if (it->kind == K_EVENT) {
          u32 t0 = today(), d = (it->all_day ? it->time : local(it->time)) / 86400;
          if (d < t0) d = t0;                          /* it has begun already */
          if (d != day) { day = d; y += i ? 14 : 0; if (y < view.y + view.h && y + 60 > view.y) {
              const char *name = day_text(d, t, sizeof t);
              float w = d_width(NORMAL, name);
              if (d == t0) { d_box(px + EDGE - 4, y + 8, w + 36, 46, 23, BLUE, 1); d_text(NORMAL, px + EDGE + 14, y + 40, name, pw - 2 * EDGE, BACK, 1); }      /* today is found at a glance */
              else d_text(NORMAL, px + EDGE, y + 40, name, pw - 2 * EDGE, BLUE, 1);
            } y += 58; }
          y = event_line(it, k, i, y);
        } else if (it->kind == K_NOTICE) y = notice_line(it, k, i, y);
        else {
          if (choosing && it->kind != K_FOLDER) continue;
          folders++;
          if (p->fill == FILL_MUSIC && (!i || !same_folder(it->path, r->items[i - 1].path))) {
            if (y < view.y + view.h && y + 60 > view.y) { d_icon(I_FOLDER, px + EDGE + 13, y + 34, 26, BLUE, 1); d_text(SMALL, px + EDGE + 38, y + 41, folder_of(it->path), pw - 2 * EDGE - 40, DIM, 1); }
            y += 58;
          }
          y = list_line(p, it, k, i, y);
        }
      }
      if (choosing && !folders && any && !growing) { d_text(NORMAL, px + EDGE, y + 50, T(S_NO_FOLDERS), pw - 2 * EDGE, DIM, 1); y += 80; }
    }
    more_of(p, r, &y, bottom);
  }
  page_most = y + 20 - start - (bottom - top);
  clip_to(px, top, pw, bottom - top);
  scroll_bar(p->y, page_most, top, bottom);
}
static float choose_bar(float bottom)                  /* which folder it is to be; gives where the page ends */
{
  float h = tile ? 84 : 96, y = bottom - h, w = (pw - 2 * EDGE - 16) / 2;
  clip_to(px, y, pw, h);
  d_box(px, y, pw, h, 0, CARD, 1);
  hot(H_NOTHING, 0, 0, px, y, pw, h);
  button(H_EVERYWHERE, 0, px + EDGE, y + (h - 64) / 2, w, 64, T(S_EVERYWHERE), 0);
  button(H_CHOOSE, 0, px + EDGE + w + 16, y + (h - 64) / 2, w, 64, T(S_CHOOSE), 1);
  return y;
}

/* ---- settings ---- */
static float section(float y, int icon, const char *name) { d_icon(icon, px + EDGE + 13, y + 37, 28, BLUE, 1); d_text(SMALL, px + EDGE + 38, y + 44, name, pw - 2 * EDGE - 38, BLUE, 1); return y + 58; }
#define ROW_H 76.0f
static float setting(int id, int which, float y, const char *name, const char *value, int on)      /* on 0/1: a switch, 2: leads to a choice */
{
  static float knob[8];
  float x = px + EDGE, w = pw - 2 * EDGE, r = x + w;
  float q = hot(id, which, 0, x - 8, y, w + 16, ROW_H);
  if (q > 0) d_box(x - 10, y + 2, w + 20, ROW_H - 5, 14, CARD, q);
  if (on < 2) { knob[which] = to(knob[which], (float)on, 60); switch_at(r, y + ROW_H / 2, knob[which], on); d_text(NORMAL, x, y + 47, name, w - 90, INK, 1); }
  else {
    float n = d_width(NORMAL, name);
    if (n > w * 0.62f) n = w * 0.62f;
    d_text(NORMAL, x, y + 47, name, n + 1, INK, 1);
    right_text(NORMAL, r - 34, y + 47, value, w - n - 60, BLUE, 1);
    d_icon(I_ON, r - 12, y + ROW_H / 2, 28, FAINT, 1);
  }
  d_box(x, y + ROW_H - 1, w, 1, 0, LINE, 1);
  return y + ROW_H;
}
static float remark(float y, const char *s, u32 rgb) { int n = d_lines(SMALL, px + EDGE, y + 32, s, pw - 2 * EDGE, 28, 5, rgb, 1, 1); return y + 18 + 28 * (float)n; }
static float pick_row(int which, float y, const char *name) { static char t[60]; return setting(H_PICK, which, y, name, pick_text(which, pick_now(which), t, sizeof t), 2); }
static void size_text(char *t, int cap, u32 mb) { if (mb >= 10240) fmt(t, cap, "%u GB", mb / 1024); else if (mb >= 1024) fmt(t, cap, "%u%s%u GB", mb / 1024, g_set.lang == LANG_EN ? "." : ",", mb % 1024 * 10 / 1024); else fmt(t, cap, "%u MB", mb); }
static float account_card(float y)
{
  static char t[200], a[24], b[24];
  float x = px + EDGE, w = pw - 2 * EDGE, h = me.known ? 178 : 104;
  float q = hot(H_USERS, 0, 0, x, y, w, h);
  d_box(x, y, w, h, 18, q > 0 ? LIFT : CARD, 1);
  d_box(x + 20, y + 22, 60, 60, 30, BLUE, 1); d_icon(I_USER, x + 50, y + 52, 34, BACK, 1);
  d_text(NORMAL, x + 98, y + 46, me.known && me.name[0] ? me.name : g_set.name, w - 150, INK, 1);
  d_text(SMALL, x + 98, y + 76, me.known && me.server[0] ? me.server : g_set.address, w - 150, DIM, 1);
  d_icon(I_ON, x + w - 26, y + 52, 28, FAINT, 1);
  if (!me.known) return y + h + 8;
  float bw = w - 40;
  d_box(x + 20, y + 106, bw, 8, 4, LIFT, 1);
  size_text(a, sizeof a, me.used_mb);
  if (me.free_known) {
    float all = (float)me.used_mb + (float)me.free_mb, k = all > 0 ? (float)me.used_mb / all : 0;
    if (k < 0.012f) k = 0.012f;
    d_box(x + 20, y + 106, bw * k, 8, 4, k > 0.9f ? RED : BLUE, 1);
    size_text(b, sizeof b, me.used_mb + me.free_mb);
    fmt(t, sizeof t, T(S_USED_OF), a, b);
  } else fmt(t, sizeof t, T(S_USED), a);
  d_text(SMALL, x + 20, y + 148, t, bw - 200, DIM, 1);
  if (me.version[0]) { fmt(t, sizeof t, "Nextcloud %s", me.version); right_text(SMALL, x + w - 20, y + 148, t, 200, DIM, 1); }
  return y + h + 8;
}
static float scrolled(float top, float bottom, float *most, float *start)      /* begins a page that is no `page` */
{
  float in = now - page_since < 180 ? (float)(now - page_since) / 180 : 1;
  if (in < 1) moving = 1;
  clip_to(px, top, pw, bottom - top);
  scroll_y = &set_y; scroll_v = &set_v;
  roll(&set_y, &set_v, *most);
  *start = top - (float)(int)set_y + (float)(int)((1 - in) * 24) + 8;
  return *start;
}
static void scrolled_end(float top, float bottom, float *most, float start, float y) { *most = y + 24 - start - (bottom - top); clip_to(px, top, pw, bottom - top); scroll_bar(set_y, *most, top, bottom); }
static const char *folder_name(const char *path) { int from = 0; if (!path[0] || str_eq(path, "/")) return T(S_EVERYWHERE); for (int i = 0; path[i]; i++) if (path[i] == '/') from = i + 1; return path + from; }
static void show_settings(float top, float bottom)
{
  static float most;
  float start, y = scrolled(top, bottom, &most, &start);
  cloud_me(&me);
  y = account_card(y);
  y = section(y, I_SETTINGS, T(S_GENERAL));
  y = pick_row(P_LANG, y, T(S_LANGUAGE));
  y = setting(H_SET, SET_CHECK, y, T(S_VALIDATE), "", g_set.check);
  if (str_find(g_set.address, "http://") == 0) y = remark(y, T(S_NOT_SECURE), RED); else if (!g_set.check) y = remark(y, T(S_NOT_CHECKED), RED);
  y = setting(H_SET, SET_UPDATE, y, T(S_CHECK_UPDATES), "", g_set.update_check);
  y = section(y, I_LOCK, T(S_PIN_LOCK));
  if (!g_set.pin[0]) y = setting(H_PIN_SET, 0, y, T(S_PIN_SET), "", 2);
  else {
    y = setting(H_PIN_CHANGE, 0, y, T(S_PIN_CHANGE), "", 2);
    y = pick_row(P_LOCK, y, T(S_LOCK_AUTO));
    y = setting(H_PIN_OFF, 0, y, T(S_PIN_OFF), "", 2);
  }
  y = remark(y, T(S_PIN_TEXT), DIM);
  y = section(y, I_FOLDER, T(S_FILES));
  y = pick_row(P_SORT, y, T(S_SORT));
  y = setting(H_SET, SET_GRID, y, T(S_AS_GRID), "", g_set.grid);
  y = setting(H_SET, SET_HIDDEN, y, T(S_HIDDEN), "", g_set.hidden);
  y = setting(H_SET, SET_THUMBS, y, T(S_PREVIEWS), "", g_set.thumbs);
  y = remark(y, T(S_PREVIEWS_TEXT), DIM);
  y = section(y, I_IMAGE, T(S_PHOTOS));
  y = setting(H_SET, SET_PHOTOS, y, T(S_PHOTO_FOLDER), folder_name(g_set.photos), 2);
  y = pick_row(P_SLIDES, y, T(S_SLIDE_TIME));
  y = section(y, I_SONG, T(S_PLAYING));
  y = setting(H_SET, SET_MUSIC, y, T(S_MUSIC_FOLDER), folder_name(g_set.music), 2);
  y = setting(H_SET, SET_SHUFFLE, y, T(S_SHUFFLE), "", g_set.shuffle);
  y = pick_row(P_REPEAT, y, T(S_REPEAT));
  y = setting(H_SET, SET_DISPLAY, y, T(S_DISPLAY), "", g_set.display);
  y = pick_row(P_REVERSE, y, T(S_REVERSE));
  y = pick_row(P_QUALITY, y, T(S_QUALITY));
  y = remark(y, T(S_QUALITY_TEXT), DIM);
  y = section(y, I_CALENDAR, T(S_CALENDAR));
  y = pick_row(P_DAYS, y, T(S_DAYS_AHEAD));
  y = section(y, I_USER, T(S_STATUS));
  y = pick_row(P_STATUS, y, T(S_MY_STATUS));
  y = setting(H_SET, SET_DRIVE, y, T(S_DRIVE_STATUS), "", g_set.drive_status);
  y = remark(y, T(S_DRIVE_TEXT), DIM);
  y += 28;
  button_icon(H_LOGOUT, 0, px + EDGE, y, button_width(T(S_SIGN_OUT), I_SIGN_OUT), 64, I_SIGN_OUT, T(S_SIGN_OUT), 0);
  y += 100;
  d_text(SMALL, px + EDGE, y + 10, "Senscloud " APP_VERSION, 400, FAINT, 1);
  y += 24 + 28 * (float)d_lines(SMALL, px + EDGE, y + 40, T(S_UNOFFICIAL), pw - 2 * EDGE, 28, 3, FAINT, 1, 1);
  scrolled_end(top, bottom, &most, start, y);
}

/* ---- who uses it ---- */
static void show_users(float top, float bottom)
{
  static float most;
  float x = px + EDGE, w = pw - 2 * EDGE, start, y = scrolled(top, bottom, &most, &start);
  for (int i = -1; i < g_other_count; i++) {           /* -1: the one using it now */
    const char *name = i < 0 ? g_set.name : g_others[i].name, *at = i < 0 ? g_set.address : g_others[i].address;
    float q = i < 0 ? 0 : hot(H_USER, i, 0, x - 8, y, w + 16, 92);
    if (q > 0) d_box(x - 10, y + 2, w + 20, 87, 14, CARD, q);
    d_box(x, y + 16, 60, 60, 30, i < 0 ? BLUE : LIFT, 1);
    d_icon(I_USER, x + 30, y + 46, 34, i < 0 ? BACK : INK, 1);
    d_text(NORMAL, x + 80, y + 42, name, w - 140, INK, 1); d_text(SMALL, x + 80, y + 72, at, w - 140, DIM, 1);
    if (i < 0) d_icon(I_CHECK, x + w - 20, y + 46, 32, BLUE, 1); else d_icon(I_ON, x + w - 20, y + 46, 28, FAINT, 1);
    d_box(x + 80, y + 91, w - 80, 1, 0, LINE, 1);
    y += 92;
  }
  if (g_other_count < OTHERS && !tile && !driving) { button_icon(H_ADD_USER, 0, x, y + 24, button_width(T(S_ADD_USER), I_PLUS), 64, I_PLUS, T(S_ADD_USER), 0); y += 100; }
  scrolled_end(top, bottom, &most, start, y);
}

/* ---- the details of one thing ---- */
static float action(int id, float y, int icon, const char *name, u32 ink)
{
  float x = px + EDGE, w = pw - 2 * EDGE, q = hot(id, 0, 0, x - 8, y, w + 16, ROW_H);
  if (q > 0) d_box(x - 10, y + 2, w + 20, ROW_H - 5, 14, CARD, q);
  d_icon(icon, x + 20, y + ROW_H / 2, 32, ink, 1);
  d_text(NORMAL, x + 58, y + 47, name, w - 60, ink == RED ? RED : INK, 1);
  d_box(x + 58, y + ROW_H - 1, w - 58, 1, 0, LINE, 1);
  return y + ROW_H;
}
static void show_details(float top, float bottom)
{
  static float most;
  static char t[460];
  const item *i = &subject;
  int k = kind_of(i), here_ = on_stick(i), large = i->preview && (g_set.thumbs || here_) && !driving && !tile && (k == K_DOC || k == K_VIDEO || k == K_IMAGE || k == K_OTHER), failed = 0;
  float x = px + EDGE, w = pw - 2 * EDGE, start, y = scrolled(top, bottom, &most, &start) + 4, tx = x, tw = w;
  if (large) {                                         /* its first page, or a picture out of it, as it is: nothing cut off */
    u32 since = 0;
    float aspect = 1, h = 300, fade;
    int slot = art_get(i, ART_COVER, now, &since, &aspect, &failed);
    if (slot >= 0 || !failed) {
      d_box(x, y, w, h, 18, CARD, 1);
      if (slot < 0) { d_icon(KIND_ICON[k], x + w / 2, y + h / 2, 90, KIND_INK[k], 0.5f); moving = 1; }
      else {
        float aw = h * aspect, ah = h;
        if (aw > w) { aw = w; ah = w / aspect; }
        fade = now - since < 220 ? (float)(now - since) / 220 : 1;
        if (fade < 1) moving = 1;
        d_art(slot, aspect, x + (w - aw) / 2, y + (h - ah) / 2, aw, ah, 10, fade);
      }
      y += h + 22;
    } else large = 0;
  }
  if (!large) { picture(i, ART_SMALL, x, y, 110, 110, 18, 1); tx = x + 132; tw = w - 132; }
  int n = d_lines(BIG, tx, y + 34, i->name, tw, 44, 3, INK, 1, 1);
  float ty = y + 34 + (float)n * 44 - 8;
  fmt(t, sizeof t, i->sub[0] ? "%s \xC2\xB7 %s" : "%s", T(KIND_NAME[k]), i->sub);
  d_text(SMALL, tx, ty, t, tw, DIM, 1); ty += 30;
  d_icon(here_ ? I_SAVE : I_FOLDER, tx + 10, ty - 7, 20, DIM, 1); d_text(SMALL, tx + 28, ty, folder_of(i->path), tw - 28, DIM, 1); ty += 30;
  if (!large && ty < y + 134) ty = y + 134;
  y = ty + 6;
  int film = k == K_VIDEO, why = film ? film_problem(i) : 0;
  const char *say = why ? T(why) : film && driving ? T(S_FILM_PARK) : (k == K_DOC && !pdf_is(i)) || k == K_OTHER ? T(here_ ? S_CANNOT_OPEN_STICK : S_CANNOT_OPEN) : unplayable(i) ? T(S_SONG_NOTE) : 0;
  if (say) {                                           /* honest about what this app cannot do, and what helps instead */
    int m = d_lines(SMALL, 0, 0, say, w - 80, 28, 6, INK, 1, 0);
    float h = 34 + 28 * (float)m;
    d_box(x, y, w, h, 16, CARD, 1); d_icon(I_INFO, x + 32, y + h / 2, 30, GOLD, 1);
    d_lines(SMALL, x + 62, y + 37, say, w - 80, 28, 6, INK, 1, 1);
    y += h + 12;
  }
  if (film && !why && !driving) { button_icon(H_PLAY_FILM, 0, x, y + 6, button_width(T(S_PLAY), I_PLAY) + 40, 64, I_PLAY, T(S_PLAY), B_STRONG); y += 86; }
  if (film && !why && driving) { button_icon(H_PASSENGER, 0, x, y + 6, button_width(T(S_PASSENGER), I_USER) + 20, 64, I_USER, T(S_PASSENGER), 0); y += 86; }
  if (k == K_FOLDER || ((k == K_TEXT || pdf_is(i)) && !driving)) y = action(H_OPEN, y, k == K_FOLDER ? I_FOLDER : I_TEXT, T(S_OPEN), BLUE);
  if (!here_) {
    y = action(H_FAVE, y, i->fav ? I_STAR_ON : I_STAR, T(i->fav ? S_UNFAVE : S_FAVE), GOLD);
    if (i->can_share && !driving) y = action(H_SHARE, y, I_QR, T(S_SHARE), BLUE);
    if (!str_eq(i->path, "/")) y = action(H_SAVE, y, I_SAVE, T(S_SAVE), BLUE);
    if (i->can_rename && !driving && !tile) y = action(H_RENAME, y, I_RENAME, T(S_RENAME), BLUE);
    if (i->can_delete && !driving) y = action(H_DELETE, y, I_DELETE, T(S_DELETE), RED);
  }
  scrolled_end(top, bottom, &most, start, y);
}

/* ---- the keyboard, and what needs it ---- */
#define KEY_H 66.0f
static void keyboard(float bottom)
{
  float kh = KEY_H, y = bottom - 5 * kh - 8, w = (pw - 16) / (signs ? 11 : 10);      /* as many as the longest row has */
  for (int r = 0; r < 4; r++, y += kh) {
    const char *k = KEYS[signs ? 2 : shift][r];
    int n = (int)strlen(k);
    float x = px + (pw - (float)n * w) / 2;
    for (int i = 0; i < n; i++, x += w) {
      char t[2] = { k[i], 0 };
      int code = (u8)t[0];
      float p = hot(H_KEY, code, r, x, y, w, kh);
      if (finger.drag == 4 && pressed.id == H_KEY && r == pressed.b && (code | 32) == (pressed.a | 32)) { pressed.x = x; pressed.y = y; pressed.w = w; }      /* the keys can move under the finger: the accents follow */
      d_box(x + 3, y + 3, w - 6, kh - 6, 10, p > 0 ? BLUE : LIFT, 1);
      centred(NORMAL, x + w / 2, y + kh / 2 + 9, t, w, p > 0 ? BACK : INK, 1);
    }
  }
  static const struct { int code; float w; int icon; } LAST[4] = { { K_SHIFT, 2, I_SHIFT }, { K_SIGNS, 2, -1 }, { K_SPACE, 4.5f, -1 }, { K_DELETE, 2.5f, I_BACKSPACE } };
  float x = px + 8, letter = w;
  w = (pw - 16) / 11;                                  /* the last row stays as it is with the signs */
  for (int i = 0; i < 4; x += LAST[i++].w * w) {
    float p = hot(H_KEY, LAST[i].code, 9, x, y, LAST[i].w * w, kh), cx = x + LAST[i].w * w / 2;
    int on = p > 0 || (LAST[i].code == K_SHIFT && shift) || (LAST[i].code == K_SIGNS && signs);
    d_box(x + 3, y + 3, LAST[i].w * w - 6, kh - 6, 10, on ? BLUE : CARD, 1);
    if (LAST[i].icon >= 0) d_icon(LAST[i].icon, cx, y + kh / 2, 32, on ? BACK : INK, 1);
    else centred(SMALL, cx, y + kh / 2 + 7, LAST[i].code == K_SIGNS ? "#+=" : T(S_SPACE), 200, on ? BACK : INK, 1);
  }
  w = letter;
  held.open = held.n = 0;
  if (!finger.on || finger.drag != 4 || pressed.id != H_KEY) return;
  for (int i = 0; i < (int)(sizeof ACCENTS / sizeof *ACCENTS); i++)      /* a letter held down: its accents over it, capitals for a capital */
    if (ACCENTS[i].key == (held.key | 32) && held.key < 128) for (int k = 0; k < 8 && ACCENTS[i].alt[k]; k++) { int c = ACCENTS[i].alt[k]; held.alt[held.n++] = held.key & 32 ? c : capital(c); }
  if (!held.n) return;
  if (now - held.t < 450) { moving = 1; return; }      /* drawn again when it is time */
  held.open = 1; held.w = w; held.h = kh; held.y = pressed.y - kh - 6; held.x = pressed.x + pressed.w / 2 - w * (float)held.n / 2;
  if (held.x < px + 8) held.x = px + 8;
  if (held.x + w * (float)held.n > px + pw - 8) held.x = px + pw - 8 - w * (float)held.n;
  d_box(held.x - 8, held.y - 8, w * (float)held.n + 16, kh + 16, 16, 0x3A4558, 1);
  for (int i = 0; i < held.n; i++) {
    char t[3] = { (char)(0xC0 | held.alt[i] >> 6), (char)(0x80 | (held.alt[i] & 63)), 0 };
    x = held.x + (float)i * w;
    d_box(x + 3, held.y + 3, w - 6, kh - 6, 10, i == held.at ? BLUE : LIFT, 1);
    centred(NORMAL, x + w / 2, held.y + kh / 2 + 9, t, w, i == held.at ? BACK : INK, 1);
  }
}
static void text_field(int which, float y, float w, const char *name, const char *text, const char *example)
{
  static char s[100];
  float x = px + EDGE, room = w - 36;
  hot(H_FIELD, which, 0, x, y, w, 100);
  if (name[0]) d_text(SMALL, x, y + 22, name, w, DIM, 1);
  d_box(x, y + 34, w, 66, 14, field == which ? BLUE : LIFT, 1); d_box(x + 2, y + 36, w - 4, 62, 12, CARD, 1);
  if (which == F_PASSWORD) {
    float p = hot(H_SHOW_PASSWORD, 0, 0, x + w - 70, y + 34, 70, 66);
    d_icon(I_EYE, x + w - 36, y + 67, 32, show_password || p > 0 ? BLUE : DIM, 1); room -= 56;
    if (!show_password) { int n = 0; for (const char *c = text; *c && n < 90; c++) if (((u8)*c & 0xC0) != 0x80) s[n++] = '*'; s[n] = 0; text = s; }
  }
  while (d_width(NORMAL, text) > room) { text++; while (((u8)*text & 0xC0) == 0x80) text++; }      /* its end is what is being typed */
  if (*text) d_text(NORMAL, x + 18, y + 76, text, w, INK, 1); else d_text(NORMAL, x + 18, y + 76, example, room, FAINT, 1);
  if (field == which) { if (now / 500 % 2) d_box(x + 20 + d_width(NORMAL, text), y + 50, 2.5f, 34, 1, BLUE, 1); moving = 1; }
}
static void show_entry(void)                           /* a name for a new folder, or another one */
{
  float bottom = py + ph, w = pw - 2 * EDGE, y = py + HEAD;
  const char *title = T(entry_open == 1 ? S_RENAME : S_NEW_FOLDER), *yes = T(entry_open == 1 ? S_RENAME : S_CREATE);
  if (driving || tile) { closed(y, bottom); header(title, 1, 0); return; }
  clip_to(px, py, pw, ph);
  text_field(F_ENTRY, y + 14, w, T(S_NAME), entry, "");
  button(H_ENTER, 0, px + EDGE, y + 140, button_width(yes, -1), 64, yes, 1);
  keyboard(bottom);
  header(title, 1, 0);
}
static void show_search(page *p, float top, float bottom)      /* the field stays where it is; the keyboard is there while it is typed in */
{
  if (driving && !p->about.name[0]) { closed(top, bottom); return; }
  if (driving || tile) { show_page(p, top, bottom); return; }
  int keys = field == F_WORDS;
  float end = keys ? bottom - 5 * KEY_H - 8 : bottom, b = button_width(T(S_SEARCH), -1);
  show_page(p, top + 90, end);
  clip_to(px, top, pw, bottom - top);
  text_field(F_WORDS, top - 26, pw - 2 * EDGE - b - 16, "", words, T(S_SEARCH_WHAT));
  button(H_FIND, 0, px + pw - EDGE - b, top + 8, b, 66, T(S_SEARCH), 1);
  if (keys) keyboard(bottom);
}

/* ---- a QR code ---- */
static float qr_code(const char *s, float x, float y, float room, int draw)      /* dark on white, with the four light modules around it that the standard asks for. Gives its side */
{
  static u8 q[QR_MOST * QR_MOST];
  static char of[400];
  static int n;
  if (!str_eq(of, s)) { str_copy(of, sizeof of, s); n = str_eq(of, s) ? qr_make(of, q) : 0; }
  if (!n) return 0;
  int m = (int)(room / (float)(n + 8));                /* whole points: soft edges are harder to read */
  if (m < 2) m = 2;
  float side = (float)((n + 8) * m), l = (float)(int)x, t = (float)(int)y, k = (float)m;
  if (!draw) return side;
  d_box(l, t, side, side, 14 < 3 * k ? 14 : 3 * k, WHITE, 1);
  for (int r = 0; r < n; r++) for (int c = 0; c < n; ) {
    int e = c;
    while (e < n && q[r * n + e]) e++;
    if (e > c) d_box(l + (float)(c + 4) * k, t + (float)(r + 4) * k, (float)(e - c) * k, k, 0, 0, 1);
    c = e + 1;
  }
  return side;
}

/* ---- the PIN ---- */
static void show_pad(void)
{
  static char t[120];
  float cx = px + pw / 2, bottom = py + ph;
  int again = pad.mode == PAD_AGAIN, unlock = locked, old = pad.mode == PAD_OLD_CHANGE || pad.mode == PAD_OLD_OFF, damaged = (unlock || old) && pin_there() == PIN_DAMAGED;
  u32 wait = unlock || old ? pin_wait(now) : 0;
  clip_to(px, py, pw, ph);
  d_box(px, py, pw, ph, 0, BACK, 1);
  if (tile || driving) {                               /* no room for it, or not now */
    d_box(cx - 48, py + ph / 2 - 150, 96, 96, 48, CARD, 1); d_icon(I_LOCK, cx, py + ph / 2 - 102, 48, BLUE, 1);
    centred(BIG, cx, py + ph / 2, T(unlock ? S_LOCKED : S_PIN_LOCK), pw - 60, INK, 1);
    if (driving) centred(NORMAL, cx, py + ph / 2 + 46, T(unlock ? S_UNLOCK_PARKED : S_MOVING_TEXT_SHORT), pw - 60, DIM, 1);
    if (tile) { float b = button_width(T(S_FULL_SCREEN), I_FULL); button_icon(H_FULL, 0, cx - b / 2, py + ph / 2 + 74, b, 68, I_FULL, T(S_FULL_SCREEN), !driving); }
    else if (!unlock) { float b = button_width(T(S_CANCEL), -1); button(H_PAD_CANCEL, 0, cx - b / 2, py + ph / 2 + 90, b, 64, T(S_CANCEL), 0); }
    return;
  }
  d_icon(I_LOCK, cx, py + 62, 48, BLUE, 1);
  centred(BIG, cx, py + 134, T(unlock ? S_LOCKED : old ? S_PIN_OLD : again ? S_PIN_AGAIN : S_PIN_NEW), pw - 60, INK, 1);
  /* the dots; they shake when it was wrong */
  float dx = 0;
  if (pad.shake) {
    u32 age = now - pad.shake + 1;
    if (age < 420) { static const float WAY[8] = { 0, 1, 0, -1, 0, 1, 0, -1 }; u32 k = age / 35; float f = (float)(age % 35) / 35, a = WAY[k % 8], b = WAY[(k + 1) % 8]; dx = (a + (b - a) * f) * 20 * (1 - (float)age / 420); moving = 1; } else pad.shake = 0;
  }
  int n = pad.n;
  for (int i = 0; i < PIN_DIGITS; i++) {
    float x = cx + ((float)i - 2.5f) * 46 + dx, y = py + 186;
    d_box(x - 11, y - 11, 22, 22, 11, i < n ? BLUE : 0x465064, 1);
    if (i >= n) d_box(x - 8.5f, y - 8.5f, 17, 17, 8.5f, BACK, 1);
  }
  if (pin_state == PIN_WORKING) moving = 1;
  const char *say = damaged ? T(S_PIN_DAMAGED) : pad.say ? T(pad.say) : unlock ? T(S_PIN_ENTER) : pad.mode == PAD_NEW ? T(S_PIN_SIX) : "";
  if (wait) { u32 s = (wait + 999) / 1000; fmt(t, sizeof t, T(S_PIN_WAIT), s / 60, s % 60); say = t; moving = 1; }
  centred_lines(SMALL, cx, py + (d_width(SMALL, say) < pw - 80 ? 238 : 228), say, pw - 80, 26, 2, wait || pad.say || damaged ? RED : DIM);
  float gap = 12, top = py + 270, kh = (ph - 270 - (unlock ? 88 : 24) - 3 * gap) / 4, kw = 188;
  if (kh > 112) kh = 112;
  for (int i = 0; i < 12; i++) {
    int key = i < 9 ? i + 1 : i == 9 ? 11 : i == 10 ? 0 : 10;      /* the way back at the left, taking a digit back at the right, as on phones */
    float x = cx + ((float)(i % 3) - 1.5f) * (kw + gap) + gap / 2, y = top + (float)(i / 3) * (kh + gap);
    if (key == 11) {
      if (unlock) continue;                            /* there is nothing to go back to */
      float p = hot(H_PAD_CANCEL, 0, 0, x, y, kw, kh);
      d_box(x, y, kw, kh, 20, CARD, 1 - 0.3f * p); centred(NORMAL, x + kw / 2, y + kh / 2 + 9, T(S_CANCEL), kw - 16, INK, 1);
      continue;
    }
    float p = hot(H_PIN, key, 0, x, y, kw, kh), a = wait || damaged ? 0.4f : 1;
    d_box(x, y, kw, kh, 20, p > 0 && !wait ? BLUE : key == 10 ? CARD : LIFT, a);
    if (key == 10) d_icon(I_BACKSPACE, x + kw / 2, y + kh / 2, 38, p > 0 ? BACK : INK, a);
    else { char d[2] = { (char)('0' + key), 0 }; centred(BIG, x + kw / 2, y + kh / 2 + 14, d, kw, p > 0 && !wait ? BACK : INK, a); }
  }
  if (unlock) { const char *s = T(S_PIN_FORGOT); float w = d_width(NORMAL, s) + 60, q = hot(H_FORGOT, 0, 0, cx - w / 2, bottom - 72, w, 64); centred(NORMAL, cx, bottom - 31, s, pw - 60, q > 0 ? INK : BLUE, 1); }
}

/* ---- setting up ---- */
static float language_button(float right, float y)      /* to be found before anything has to be read */
{
  const char *s = LANG_NAMES[g_set.lang >= 0 && g_set.lang < LANG_COUNT ? g_set.lang : 0];
  float w = d_width(SMALL, s) + 70, q = hot(H_PICK, P_LANG, 0, right - w, y, w, 64);
  d_box(right - w, y, w, 64, 16, LIFT, 1 - 0.3f * q);
  d_icon(I_LANGUAGE, right - w + 30, y + 32, 28, INK, 1); d_text(SMALL, right - w + 52, y + 39, s, w, INK, 1);
  return right - w - 12;
}
static void set_up(void)
{
  float bottom = py + ph, cx = px + pw / 2, w = pw - 2 * EDGE, y;
  int state = login_state;
  clip_to(px, py, pw, ph);
  if (driving) { closed(py, bottom); if (tile) icon_button(H_FULL, 0, 0, I_FULL, px + pw - 10, py, HEAD, INK); return; }
  if (tile) {
    d_icon(I_CLOUD, cx, py + 80, 90, BLUE, 1);
    centred(BIG, cx, py + 166, "Senscloud", w, INK, 1);
    centred(NORMAL, cx, py + 212, T(S_SET_UP_FULL), w, DIM, 1);
    float b = button_width(T(S_FULL_SCREEN), I_FULL);
    button_icon(H_FULL, 0, cx - b / 2, py + 250, b, 68, I_FULL, T(S_FULL_SCREEN), 1);
    return;
  }
  if (state == LOGIN_LINK) {
    centred(BIG, cx, py + 64, T(S_SCAN), w, INK, 1);
    centred(SMALL, cx, py + 98, login_server[0] ? login_server : g_set.address, w, DIM, 1);
    float side = qr_code(login_url, 0, 0, 510, 0);
    if (side > 0) qr_code(login_url, cx - side / 2, py + 120 + (510 - side) / 2, 510, 1); else d_lines(SMALL, px + EDGE, py + 300, login_url, w, 28, 8, INK, 1, 1);
    centred_lines(NORMAL, cx, py + 664, T(S_SCAN_TEXT), pw - 100, 34, 2, DIM);
    dots(cx, py + 732, 0.8f);
    float b = (w - 16) / 2;
    button(H_OTHER, 0, px + EDGE, bottom - 88, b, 64, T(S_OTHER_SERVER), 0); button_icon(H_USE_PASSWORD, 0, px + EDGE + b + 16, bottom - 88, b, 64, I_KEY, T(S_USE_PASSWORD), 0);
    return;
  }
  float right = px + pw - EDGE;
  if (g_other_count && !g_set.token[0]) { float b = button_width(T(S_CANCEL), -1); button(H_CANCEL_ADD, 0, right - b, py + 12, b, 64, T(S_CANCEL), 0); right -= b + 12; }      /* another one is signed in */
  right = language_button(right, py + 12);
  if (!other_server && typing_login) {
    if (field != F_USER && field != F_PASSWORD) field = F_USER;
    d_text(BIG, px + EDGE, py + 58, T(S_SIGN_IN), right - px - EDGE, INK, 1);
    text_field(F_USER, py + 84, w, T(S_USER_NAME), user, ""); text_field(F_PASSWORD, py + 190, w, T(S_PASSWORD), password, "");
    y = py + 312;
    float a = button_width(T(S_SIGN_IN), -1), b = button_width(T(S_USE_PHONE), I_QR), c = button_width(T(S_SERVER), I_SERVER);
    if (a + b + c + 28 > w) { c = w - a - b - 28; if (c < 170) { c = 170; b = w - a - c - 28; } }
    if (state == LOGIN_WORKING) dots(px + EDGE + a / 2, y + 32, 1); else button(H_LOGIN, 0, px + EDGE, y, a, 64, T(S_SIGN_IN), 1);
    button_icon(H_USE_LINK, 0, px + EDGE + a + 14, y, b, 64, I_QR, T(S_USE_PHONE), 0);
    button_icon(H_OTHER, 0, px + EDGE + a + b + 28, y, c, 64, I_SERVER, T(S_SERVER), 0);
    d_lines(SMALL, px + EDGE, y + 100, state == LOGIN_FAILED ? login_text : T(S_APP_PASSWORD), w, 28, 3, state == LOGIN_FAILED ? RED : DIM, 1, 1);
    keyboard(bottom);
    return;
  }
  field = F_ADDRESS;
  d_text(BIG, px + EDGE, py + 58, "Senscloud", right - px - EDGE, INK, 1);
  text_field(F_ADDRESS, py + 90, w, T(S_ADDRESS), address, "cloud.example.com");
  float b = button_width(T(S_CONNECT), -1), q = hot(H_CHECK, 0, 0, px + EDGE - 8, py + 208, w - b - 20, 68);
  static float knob = 1;
  knob = to(knob, (float)g_set.check, 60);
  if (q > 0) d_box(px + EDGE - 10, py + 208, w - b - 16, 68, 14, CARD, q);
  switch_at(px + EDGE + 68, py + 242, knob, g_set.check);
  d_text(NORMAL, px + EDGE + 88, py + 251, T(S_VALIDATE), w - b - 116, INK, 1);
  if (state == LOGIN_WORKING) dots(px + pw - EDGE - b / 2, py + 242, 1); else button(H_CONNECT, 0, px + pw - EDGE - b, py + 208, b, 68, T(S_CONNECT), 1);
  int bad = state == LOGIN_FAILED, open_line = !str_find(address, "http://"), sign = bad || open_line || !g_set.check;
  const char *say = bad ? login_text : open_line ? T(S_NOT_SECURE) : !g_set.check ? T(S_NOT_CHECKED) : T(S_ADDRESS_HELP);
  if (sign) d_icon(I_ALERT, px + EDGE + 14, py + 314, 28, bad ? RED : GOLD, 1);
  d_lines(SMALL, px + EDGE + (sign ? 42 : 0), py + 321, say, w - (sign ? 42 : 0), 28, 4, bad ? RED : DIM, 1, 1);
  float s = button_width(T(S_STICK), I_SAVE);
  button_icon(H_STICK, 1, px + pw - EDGE - s, bottom - 5 * KEY_H - 90, s, 64, I_SAVE, T(S_STICK), 0);      /* what was saved needs no server */
  d_lines(SMALL, px + EDGE, bottom - 5 * KEY_H - 74, T(S_UNOFFICIAL), w - s - 20, 25, 3, FAINT, 1, 1);
  keyboard(bottom);
}

/* ---- pictures, one at a time ---- */
static void sharpen(float x, float y, float w, float h)      /* a zoomed page, which lies there: the part of it on the screen is drawn anew, as fine as the screen */
{
  u32 since;
  float aspect;
  int failed, slot;
  if (vw.zoom_to <= 1) { vw.part.wide = vw.next.wide = 0; return; }
  float l = x > px ? x : px, t = y > py ? y : py, r = x + w < px + pw ? x + w : px + pw, b = y + h < py + ph ? y + h : py + ph;
  if (r - l < 8 || b - t < 8) return;
  art_piece z = { vw.doc, vw.at, (int)(r - l + 0.5f), (l - x) / w, (t - y) / h, (r - l) / w, (b - t) / h };
  if (finger.on || vw.zoom < vw.zoom_to || vw.zoom > vw.zoom_to || memcmp(&z, &vw.next, sizeof z)) { vw.next = z; vw.still = now; moving = 1; }
  int due = now - vw.still > 160;
  if (!due) moving = 1;
  if (due && memcmp(&vw.next, &vw.part, sizeof z)) {   /* the one before stays until the new one is there */
    if (art_page(&vw.next, 0, now, &since, &aspect, &failed) >= 0 || failed) vw.part = vw.next; else moving = 1;
  }
  if (vw.part.wide && (slot = art_page(&vw.part, 0, now, &since, &aspect, &failed)) >= 0) d_art(slot, vw.part.w * w / (vw.part.h * h), x + vw.part.x * w, y + vw.part.y * h, vw.part.w * w, vw.part.h * h, 0, 1);
}
static void page_bar(float y, float a)                 /* which page it is, and where to go by pulling */
{
  static char t[40];
  int at = bar_at >= 0 && bar_pages ? bar_page(bar_at) : vw.at;
  float x = px + 40, w = pw - 80, k = vw.pages > 1 ? (float)at / (float)(vw.pages - 1) : 0, r = bar_at >= 0 ? 15 : 10;
  fmt(t, sizeof t, "%d / %d", at + 1, vw.pages);
  if (bar_at >= 0 && bar_pages) { float bw = d_width(BIG, t) + 60; d_box(px + pw / 2 - bw / 2, py + ph / 2 - 45, bw, 90, 20, LIFT, 0.95f); centred(BIG, px + pw / 2, py + ph / 2 + 14, t, bw, INK, 1); }
  if (vw.pages < 2) return;
  bar_x = x; bar_w = w; bar_pages = 1;
  hot(H_BAR, 0, 0, x - 20, y - 30, w + 40, 60);
  d_box(x, y - 4, w, 8, 4, INK, 0.3f * a); d_box(x, y - 4, w * k, 8, 4, BLUE, a);
  d_box(x + w * k - r, y - r, 2 * r, 2 * r, r, INK, a);
}
static int draw_picture(const item *i, int at, float dx, float zoom, int here_)      /* 1: it is there, 0: on its way, -1: it cannot be had */
{
  u32 since = 0;
  float aspect = 1, cx = px + pw / 2 + dx, cy = py + ph / 2;
  art_piece whole = { vw.doc, at, 0, 0, 0, 0, 0 };
  int failed, slot = vw.doc ? art_page(&whole, !here_, now, &since, &aspect, &failed) : art_get(i, ART_FULL, now, &since, &aspect, &failed);
  if (slot < 0) {
    if (here_) shown_w = shown_h = 0;
    if (failed && vw.doc) { d_icon(I_TEXT, cx, cy - 30, 80, FAINT, 1); centred(NORMAL, cx, cy + 50, T(S_PDF_PAGE), pw - 80, DIM, 1); return -1; }
    if (failed) { d_icon(I_IMAGE, cx, cy - 30, 80, FAINT, 1); centred(NORMAL, cx, cy + 50, T(S_NO_PREVIEW), pw - 80, DIM, 1); return -1; }
    float a2 = 1;
    int small = vw.doc ? -1 : art_get(i, ART_SMALL, now, &since, &a2, &failed);      /* until then the small one, if it is there already */
    if (small >= 0) d_art(small, a2, cx - 130, cy - 130, 260, 260, 16, 0.5f);
    if (here_) dots(cx, cy, 1);
    return 0;
  }
  float w = pw, h = w / aspect, a = now - since < 180 ? (float)(now - since) / 180 : 1, x = 0.5f, y = 0.5f;
  if (h > ph) { h = ph; w = h * aspect; }
  if (a < 1) moving = 1;
  if (here_) {
    shown_w = w; shown_h = h; x = vw.x; y = vw.y;
    w *= zoom; h *= zoom;
    if (w <= pw) x = 0.5f; else { float m = pw / 2 / w; if (x < m) x = m; if (x > 1 - m) x = 1 - m; }      /* no black beside it as long as it is larger than the screen */
    if (h <= ph) y = 0.5f; else { float m = ph / 2 / h; if (y < m) y = m; if (y > 1 - m) y = 1 - m; }
    if (vw.zoom_to > 1 && vw.zoom >= vw.zoom_to) { vw.x = x; vw.y = y; }
  }
  d_art(slot, aspect, cx - x * w, cy - y * h, w, h, 0, a);
  if (vw.doc && here_) sharpen(cx - x * w, cy - y * h, w, h);
  return 1;
}
static void show_viewer(void)
{
  static float seen;
  page *p = top_page();
  item *i = vw.doc ? &paper : item_at(vw.row, vw.at);
  if (!p || !i || (!vw.doc && i->kind != K_IMAGE)) { viewer_open = 0; moving = 1; return; }
  clip_to(px, py, pw, ph);
  d_box(px, py, pw, ph, 0, 0, 1);
  if (driving) { vw.slides = 0; closed(py + HEAD, py + ph); header(i->name, 1, 0); return; }
  if (vw.doc) {
    const char *why;
    int state = pdf_state(&vw.pages, &why);
    if (vw.at >= vw.pages) vw.at = 0;
    if (vw.pages > 0 && vw.want) { if (vw.want < vw.pages) { show_picture(vw.want, 0); note(T(S_GOES_ON), 0); } vw.want = 0; }
    if (state != PDF_OPEN) {                           /* it is being opened, or it cannot be */
      float cx = px + pw / 2, cy = py + ph / 2;
      if (state == PDF_FAILED) {
        float b = button_width(T(S_AGAIN), -1);
        d_icon(I_TEXT, cx, cy - 110, 80, FAINT, 1); centred_lines(NORMAL, cx, cy - 30, why, pw - 120, 36, 3, INK);
        button(H_PAPER_AGAIN, 0, cx - b / 2, cy + 80, b, 68, T(S_AGAIN), B_PLAIN);
      } else dots(cx, cy, 1);
      header(i->name, 1, 0);
      return;
    }
  }
  if (!(finger.on && finger.drag == 5)) vw.dx = vw.dx > 1 || vw.dx < -1 ? to(vw.dx, 0, 90) : 0;
  vw.zoom = to(vw.zoom, vw.zoom_to, 80);
  u32 s_;
  float a_;
  int f_, there = draw_picture(i, vw.at, vw.dx, vw.zoom, 1), next = next_picture(1, vw.slides), prev = next_picture(-1, 0);
  if (vw.doc) {
    if (there && next >= 0 && vw.zoom_to <= 1) { art_piece z = { vw.doc, next, 0, 0, 0, 0, 0 }; if (vw.dx < 0) draw_picture(i, next, vw.dx + pw, 1, 0); else art_page(&z, 1, now, &s_, &a_, &f_); }
    if (vw.dx > 0 && prev >= 0) draw_picture(i, prev, vw.dx - pw, 1, 0);
  } else if (there && next >= 0) { if (vw.dx < 0) draw_picture(item_at(vw.row, next), next, vw.dx + pw, 1, 0); else art_get(item_at(vw.row, next), ART_FULL, now, &s_, &a_, &f_); }      /* fetched ahead */
  if (!vw.doc && vw.dx > 0 && prev >= 0) draw_picture(item_at(vw.row, prev), prev, vw.dx - pw, 1, 0);
  if (vw.slides) {
    if (next < 0 && !p->busy) vw.slides = 0;
    else if (there && !finger.on && next >= 0 && now - vw.since > (u32)(g_set.slide_secs > 0 ? g_set.slide_secs : 5) * 1000)
      if (art_get(item_at(vw.row, next), ART_FULL, now, &s_, &a_, &f_) >= 0 || f_ || now - vw.since > 60000) step_picture(1, 1);
    moving = 1;
  }
  int stay = now - touched < 3000 || (vw.doc && bar_at >= 0);
  seen = to(seen, stay ? 1 : 0, 90);
  if (stay) moving = 1;                                /* until they go */
  if (seen <= 0.02f) return;
  float a = seen, h = HEAD, y = py + ph - 96;
  clip_to(px, py, pw, ph);
  if (vw.doc) { d_box(px, py, pw, h, 0, BACK, a); float k = vw.pages > 1 ? 150 : 104; d_box(px, py + ph - k, pw, k, 0, BACK, a); }      /* paper is white: nothing could be read over it */
  else shades(h + 40, 140, a);
  if (seen < 0.5f) return;                             /* nearly gone: they cannot be pressed any more */
  back_button(h, py + h / 2, a);
  float right = px + pw - 10;
  if (tile) right = icon_button(H_FULL, 0, 0, I_FULL, right, py, h, INK);
  d_text(NORMAL, px + TITLE_X, py + h / 2 - 1, i->name, right - px - TITLE_X - 10, INK, a); d_text(SMALL, px + TITLE_X, py + h / 2 + 25, i->sub, right - px - TITLE_X - 10, DIM, a);
  float cx = px + pw / 2, cy = y + 48;
  round_button(H_ZOOM_OUT, I_MINUS, cx - 150, cy, 36, 32, vw.zoom_to > 1 ? INK : FAINT, a);
  round_button(H_ZOOM_IN, I_PLUS, cx - 54, cy, 36, 32, INK, a);
  if (vw.doc) {
    static char t[40];
    fmt(t, sizeof t, "%d / %d", vw.at + 1, vw.pages);
    centred(NORMAL, cx + 48, cy + 9, t, 130, INK, a);
    page_bar(y - 24, a);
  } else round_button(H_SLIDES, vw.slides ? I_PAUSE : I_PLAY, cx + 48, cy, 40, 34, vw.slides ? BLUE : INK, a);
  round_button(H_VIEW_DETAILS, I_MORE, cx + 150, cy, 36, 34, INK, a);
}

/* ---- the player ---- */
static void play_bar(float x, float y, float w, float a)      /* the time, and where to go in it */
{
  static char t[24];
  u32 at = bar_at >= 0 ? (u32)(bar_at * (float)pl.length) : pl.at;
  float k = (float)at / (float)pl.length, r = bar_at >= 0 ? 15 : 10;
  bar_x = x; bar_w = w; bar_pages = 0;
  hot(H_BAR, 0, 0, x - 20, y - 34, w + 40, 68);
  if (k > 1) k = 1;
  d_box(x, y - 4, w, 8, 4, INK, 0.22f * a); d_box(x, y - 4, w * k, 8, 4, BLUE, a);
  d_box(x + w * k - r, y - r, 2 * r, 2 * r, r, INK, a);
  clock_text(t, sizeof t, at); d_text(SMALL, x - 20 - d_width(SMALL, t), y + 7, t, 100, INK, a);
  clock_text(t, sizeof t, pl.length); d_text(SMALL, x + w + 20, y + 7, t, 100, DIM, a);
}
static void play_controls(float cx, float cy, float a)
{
  if (pl.show == SHOW_NOTHING) return;
  if (pl.length > 0) {
    round_button(H_EARLIER, I_EARLIER, cx - 118, cy, 42, 62, INK, a); centred(SMALL, cx - 118, cy + 8, "10", 60, INK, a);
    round_button(H_LATER, I_LATER, cx + 118, cy, 42, 62, INK, a); centred(SMALL, cx + 118, cy + 8, "30", 60, INK, a);
  }
  if (!pl.film) { round_button(H_PREV, I_PREV, cx - 226, cy, 42, 34, INK, a); if (pl.next) round_button(H_NEXT, I_NEXT, cx + 226, cy, 42, 34, INK, a); else d_icon(I_NEXT, cx + 226, cy, 34, FAINT, 0.6f * a); }
  if (pl.show == SHOW_BUSY) { d_box(cx - 54, cy - 54, 108, 108, 54, LIFT, 0.85f * a); dots(cx, cy, a); return; }
  float p = hot(H_TOGGLE, 0, 0, cx - 60, cy - 60, 120, 120), k = 54 * (1 - 0.08f * p);
  d_box(cx - k, cy - k, 2 * k, 2 * k, k, BLUE, (p > 0 ? 0.8f : 1) * a);
  d_icon(pl.show == SHOW_PAUSE ? I_PAUSE : I_PLAY, cx + (pl.show == SHOW_PAUSE ? 0 : 2), cy, 50, BACK, a);
}
static void player_text(float y, float a)              /* what is wrong, or what it waits for, above y */
{
  if (!pl.text || !pl.text[0]) return;
  int n = d_lines(NORMAL, 0, 0, pl.text, pw - 140, 34, 4, INK, 1, 0);
  float h = (float)n * 34 + 24;
  d_box(px + 40, y - h, pw - 80, h, 16, LIFT, 0.92f * a);
  d_lines(NORMAL, px + 70, y - h + 38, pl.text, pw - 140, 34, 4, INK, a, 1);
}
static void show_film(rect *film)
{
  static float seen;
  int stay = pl.show != SHOW_PAUSE || now - touched < 3000 || bar_at >= 0 || (finger.on && finger.drag == 3) || dialog.kind;
  float cx = px + pw / 2, cy = py + ph / 2, a = seen = to(seen, stay ? 1 : 0, 90);
  clip_to(px, py, pw, ph);
  if (pl.show == SHOW_PAUSE && stay) moving = 1;       /* until they go */
  if (pl.show != SHOW_NOTHING) { film->x = px; film->y = py; film->w = pw; film->h = ph; }
  if (a <= 0) return;
  shades(136, 150, a);
  back_button(96, py + 46, a);
  float right = px + pw - 10;
  if (tile) right = icon_button(H_FULL, 0, 0, I_FULL, right, py, 92, INK);
  if (pl.show != SHOW_NOTHING) {
    right = icon_button(H_DELAY_OPEN, 0, 0, I_DELAY, right, py, 92, g_set.delay ? BLUE : INK);
    if (pl.now.playable == 2) right = icon_button(H_QUALITY, 0, 0, I_SPEED, right, py, 92, INK);      /* only what the server makes anew comes in several */
  }
  d_text(NORMAL, px + TITLE_X, py + 42, pl.now.name, right - px - TITLE_X - 10, INK, a); d_text(SMALL, px + TITLE_X, py + 70, pl.now.sub, right - px - TITLE_X - 10, DIM, a);
  play_controls(cx, cy, a);
  if (pl.show == SHOW_NOTHING) {                       /* it could not be played: the note, and what helps instead */
    float b = button_width(T(S_DETAILS), I_INFO);
    player_text(cy, a); button_icon(H_FILM_DETAILS, 0, cx - b / 2, cy + 20, b, 64, I_INFO, T(S_DETAILS), 1);
  } else player_text(py + ph - 106, a);
  if (pl.length) play_bar(px + 112, py + ph - 50, pw - 224, a);
}
static void label_toggle(int id, float x, float y, float w, int icon, const char *s, int on)
{
  float q = hot(id, 0, 0, x, y, w, 64), tw = d_width(SMALL, s) + 38, l = x + (w - tw) / 2;
  u32 ink = on || q > 0 ? BLUE : DIM;
  if (l < x) l = x;
  d_icon(icon, l + 13, y + 32, 28, ink, 1); d_text(SMALL, l + 38, y + 39, s, w - 40, ink, 1);
}
static void show_player(void)
{
  static const u8 REP[REPEATS] = { I_REPEAT, I_REPEAT, I_REPEAT_ONE };
  static char by[210];
  float cx = px + pw / 2, right = px + pw - 10, in = now - page_since < 180 ? (float)(now - page_since) / 180 : 1;
  int rep = g_set.repeat >= 0 && g_set.repeat < REPEATS ? g_set.repeat : 0;
  if (in < 1) moving = 1;
  clip_to(px, py, pw, ph);
  const char *name = pl.title[0] ? pl.title : pl.now.name;
  fmt(by, sizeof by, pl.artist[0] && pl.album[0] ? "%s \xC2\xB7 %s" : "%s%s", pl.artist, pl.album);
  if (!by[0]) str_copy(by, sizeof by, folder_of(pl.now.path));
  u32 tint = art_tint(&pl.now);                        /* the cover's own colour behind it all, worked out once when the cover came */
  if (tint) d_shade(px, py, pw, ph, tint & 0xFFFFFF, 1, 0);
  back_button(HEAD, py + HEAD / 2, 1);
  if (tile) right = icon_button(H_FULL, 0, 0, I_FULL, right, py, HEAD, INK);
  if (pl.show != SHOW_NOTHING) right = icon_button(H_STOP, 0, 0, I_STOP, right, py, HEAD, DIM);
  if (tile) {
    right = icon_button(H_REPEAT, 0, 0, REP[rep], right, py, HEAD, rep ? BLUE : DIM);
    icon_button(H_SHUFFLE, 0, 0, I_SHUFFLE, right, py, HEAD, g_set.shuffle ? BLUE : DIM);
    float s = 128, y = py + HEAD + 4;
    picture(&pl.now, ART_COVER, px + EDGE, y, s, s, 14, 1);
    int n = d_lines(NORMAL, px + EDGE + s + 22, y + 38, name, pw - s - 70, 34, 2, INK, 1, 1);
    int say = pl.text && pl.text[0];
    d_text(SMALL, px + EDGE + s + 22, y + 38 + (float)n * 34, say ? pl.text : by, pw - s - 70, say ? GOLD : DIM, 1);
    play_controls(cx, py + ph - 122, 1);
    if (pl.length) play_bar(px + 112, py + ph - 34, pw - 224, 1);
    return;
  }
  int n = d_width(BIG, name) > pw - 80 ? 2 : 1;
  float s = (ph > 800 ? 440 : 340) - (n > 1 ? 40 : 0), y = py + 40 + (float)(int)((1 - in) * 20);      /* between the two buttons at the top */
  picture(&pl.now, ART_COVER, cx - s / 2, y, s, s, 22, 1);
  y += s + 58;
  if (n == 1) centred(BIG, cx, y, name, pw - 80, INK, 1); else n = d_lines(BIG, px + 40, y, name, pw - 80, 44, 2, INK, 1, 1);
  y += (float)(n - 1) * 44;
  if (n == 1) centred(NORMAL, cx, y + 42, by, pw - 80, DIM, 1); else d_text(NORMAL, px + 40, y + 42, by, pw - 80, DIM, 1);
  player_text(py + ph - 262, 1);
  if (pl.length) play_bar(px + 112, py + ph - 226, pw - 224, 1);
  play_controls(cx, py + ph - 138, 1);
  float w = (pw - 2 * EDGE - 16) / 2;
  label_toggle(H_SHUFFLE, px + EDGE, py + ph - 70, w, I_SHUFFLE, T(S_SHUFFLE), g_set.shuffle);
  label_toggle(H_REPEAT, px + EDGE + w + 16, py + ph - 70, w, REP[rep], T(REPEAT_NAMES[rep]), rep);
}
static float small_player(void)                        /* music goes on under the pages; gives where they end */
{
  float h = tile ? 72 : 88, y = py + ph - h, cy = y + h / 2, right = px + pw - 10;
  clip_to(px, y, pw, h);
  float q = hot(H_OPEN_PLAYER, 0, 0, px, y, pw, h);
  d_box(px, y, pw, h, 0, q > 0 ? LIFT : CARD, 1);
  d_box(px, y, pw, 3, 0, LIFT, 1);
  if (pl.length) d_box(px, y, pw * (pl.at < pl.length ? (float)pl.at / (float)pl.length : 1), 3, 0, BLUE, 1);
  picture(&pl.now, ART_SMALL, px + 14, y + 13, h - 26, h - 26, 10, 1);
  if (pl.next) right = icon_button(H_NEXT, 0, 0, I_NEXT, right, y, h, INK);
  if (pl.show == SHOW_BUSY) { hot(H_TOGGLE, 0, 0, right - 68, y, 68, h); dots(right - 36, cy, 1); right -= 68; } else right = icon_button(H_TOGGLE, 0, 0, pl.show == SHOW_PAUSE ? I_PAUSE : I_PLAY, right - 4, y, h, INK);
  d_text(NORMAL, px + h + 4, cy - (tile ? 3 : 4), pl.title[0] ? pl.title : pl.now.name, right - px - h - 20, INK, 1);
  d_text(SMALL, px + h + 4, cy + (tile ? 23 : 25), pl.text && pl.text[0] ? pl.text : pl.artist[0] ? pl.artist : folder_of(pl.now.path), right - px - h - 20, DIM, 1);
  return y;
}

/* ---- questions, choices, codes ---- */
static void ask(const char *title, const char *text, int yes, const char *yes_text, int look)      /* yes: H_ of the answer, 0: only to be read */
{
  float w = pw - 80, x = px + 40, tw = w - 56;
  int m = d_lines(BIG, 0, 0, title, tw, 44, 2, INK, 1, 0), n = d_lines(NORMAL, 0, 0, text, tw, 36, 7, DIM, 1, 0);
  float h = 30 + (float)m * 44 + (float)n * 36 + 124, y = py + (ph - h) / 2;
  hot(H_CLOSE, yes != 0, 0, px, py, pw, ph);
  hot(H_NOTHING, 0, 0, x, y, w, h);
  d_box(x, y, w, h, 24, CARD, 1);
  d_lines(BIG, x + 28, y + 62, title, tw, 44, 2, INK, 1, 1);
  d_lines(NORMAL, x + 28, y + 62 + (float)m * 44, text, tw, 36, 7, DIM, 1, 1);
  const char *no = T(yes ? S_CANCEL : S_OK);
  float b = button_width(no, -1), c = yes ? button_width(yes_text, -1) : 0;
  button(H_CLOSE, yes != 0, x + w - 28 - c - (yes ? 14 : 0) - b, y + h - 88, b, 64, no, yes ? 0 : 1);
  if (yes) button(yes, 0, x + w - 28 - c, y + h - 88, c, 64, yes_text, look);
}
static void show_dialog(void)
{
  static char t[420], u[60];
  static float still_y, still_v;
  float cx = px + pw / 2, in = now - dialog.since < 140 ? (float)(now - dialog.since) / 140 : 1;
  if (in < 1) moving = 1;
  spot_count = band_count = 0;                         /* nothing under it can be pressed or moved */
  scroll_y = &still_y; scroll_v = &still_v; still_y = still_v = 0;
  clip_to(px, py, pw, ph);
  if (dialog.kind == D_DELAY) {                        /* over the film, which goes on: one hears at once what it does */
    float h = tile ? 96 : 176, y = py + ph - h, by = y + h - 80, r = px + pw - EDGE;
    hot(H_CLOSE, 0, 0, px, py, pw, ph); hot(H_NOTHING, 0, 0, px, y, pw, h);
    d_box(px, y, pw, h, 0, CARD, 0.96f);
    if (!tile) { d_text(NORMAL, px + EDGE, y + 38, T(S_DELAY), 300, INK, 1); d_lines(SMALL, px + EDGE, y + 68, T(S_DELAY_TEXT), pw - 2 * EDGE - 80, 26, 1, DIM, 1, 1); icon_button(H_CLOSE, 0, 0, I_CLOSE, px + pw - 8, y + 8, 68, INK); }
    button(H_DELAY, -1, px + EDGE, by, 110, 64, "\xE2\x88\x92", 0); button(H_DELAY, 1, px + EDGE + 290, by, 110, 64, "+", 0);
    fmt(t, sizeof t, g_set.delay > 0 ? "+%d ms" : "%d ms", g_set.delay); centred(NORMAL, px + EDGE + 200, by + 41, t, 170, g_set.delay ? BLUE : INK, 1);
    if (g_set.delay) { float b = button_width("0 ms", -1); button(H_DELAY, 0, r - b - (tile ? 80 : 0), by, b, 64, "0 ms", 0); }
    if (tile) icon_button(H_CLOSE, 0, 0, I_CLOSE, px + pw - 8, by, 64, INK);
    return;
  }
  d_box(px, py, pw, ph, 0, 0, 0.66f * in);
  if (dialog.kind == D_PICK) {
    static const short TITLE[] = { S_LANGUAGE, S_SORT, S_SLIDE_TIME, S_REPEAT, S_DAYS_AHEAD, S_MY_STATUS, S_QUALITY, S_REVERSE, S_LOCK_AUTO };
    int n = pick_count(dialog.what), at = pick_now(dialog.what), two = tile;
    float rh = two ? 66 : 76, w = two ? pw - 40 : 520, h = 88 + rh * (float)(two ? (n + 1) / 2 : n) + 16, x = cx - w / 2, y = py + (ph - h) / 2;
    hot(H_CLOSE, 0, 0, px, py, pw, ph); hot(H_NOTHING, 0, 0, x, y, w, h);
    d_box(x, y, w, h, 24, CARD, 1);
    d_text(NORMAL, x + 30, y + 55, T(TITLE[dialog.what]), w - 110, DIM, 1);
    icon_button(H_CLOSE, 0, 0, I_CLOSE, x + w - 8, y + 12, 68, DIM);
    for (int i = 0; i < n; i++) {
      float cw = two ? w / 2 : w, l = x + (two ? (float)(i % 2) * cw : 0), r = y + 84 + rh * (float)(two ? i / 2 : i), q = hot(H_PICKED, dialog.what, i, l, r, cw, rh);
      if (q > 0) d_box(l + 10, r + 2, cw - 20, rh - 4, 14, LIFT, q);
      d_text(NORMAL, l + 30, r + rh / 2 + 9, pick_text(dialog.what, i, u, sizeof u), cw - 90, i == at ? BLUE : INK, 1);
      if (i == at) d_icon(I_CHECK, l + cw - 42, r + rh / 2, 32, BLUE, 1);
    }
  } else if (dialog.kind == D_DELETE) {
    fmt(t, sizeof t, T(subject.kind == K_FOLDER ? S_DELETE_FOLDER : S_DELETE_FILE), subject.name);
    ask(T(S_DELETE_ASK), t, H_DELETE_SURE, T(S_DELETE), B_RED);
  } else if (dialog.kind == D_LOGOUT) { fmt(t, sizeof t, T(S_SIGN_OUT_TEXT), g_set.name); ask(T(S_SIGN_OUT_ASK), t, H_LOGOUT_SURE, T(S_SIGN_OUT), B_STRONG); }
  else if (dialog.kind == D_FORGOT) ask(T(S_PIN_FORGOT), T(S_FORGOT_TEXT), H_FORGOT_SURE, T(S_SIGN_OUT_ALL), B_RED);
  else if (dialog.kind == D_PASSENGER) ask(T(dialog.title), T(S_PASSENGER_TEXT), H_PASSENGER_SURE, T(S_PASSENGER), B_STRONG);
  else if (dialog.kind == D_SAY) ask(T(dialog.title), T(dialog.say), 0, "", 0);
  else if (dialog.kind == D_DATE) {
    float w = pw - 80, x = px + 40, rh = 58, h = 20 + 64 + 3 * rh + 14 + 64 + 20, y = py + (ph - h) / 2, cw = (w - 40) / 4;
    int yy, mm, dd;
    const page *p = top_page();
    int id = p ? (int)p->about.id : 0;
    day_of(today(), &yy, &mm, &dd);
    if (p && p->rows && p->r[0].count && p->r[0].items[0].time) { int y2, m2, d2; day_of(local(p->r[0].items[0].time) / 86400, &y2, &m2, &d2); if (y2 > yy) yy = y2; }      /* the car's clock may be wrong */
    hot(H_CLOSE, 0, 0, px, py, pw, ph); hot(H_NOTHING, 0, 0, x, y, w, h);
    d_box(x, y, w, h, 24, CARD, 1);
    if (dialog.what > 1971) { float q = hot(H_YEAR, -1, 0, cx - 170, y + 20, 100, 64); d_icon(I_BACK, cx - 120, y + 52, 40, q > 0 ? BLUE : INK, 1); }
    if (dialog.what < yy) { float q = hot(H_YEAR, 1, 0, cx + 70, y + 20, 100, 64); d_icon(I_ON, cx + 120, y + 52, 40, q > 0 ? BLUE : INK, 1); }
    fmt(t, sizeof t, "%d", dialog.what); centred(BIG, cx, y + 66, t, 200, INK, 1);
    for (int i = 0; i < 12; i++) {
      float l = x + 20 + (float)(i % 4) * cw, r = y + 84 + (float)(i / 4) * rh, q = hot(H_DATE, i + 1, 0, l, r, cw, rh);
      if (q > 0) d_box(l + 3, r + 3, cw - 6, rh - 6, 14, LIFT, q);
      centred(SMALL, l + cw / 2, r + rh / 2 + 7, T(S_JANUARY + i), cw - 8, id == dialog.what * 16 + i + 1 ? BLUE : INK, 1);
    }
    float b = button_width(T(S_ANY_DATE), -1), c = button_width(T(S_WHOLE_YEAR), -1);
    button(H_DATE, ANY_DATE, x + 24, y + h - 84, b, 64, T(S_ANY_DATE), 0); button(H_DATE, 0, x + w - 24 - c, y + h - 84, c, 64, T(S_WHOLE_YEAR), 0);
  }
  else if (dialog.kind == D_SAVE) {
    float w = pw - 80, x = px + 40, h = 262, y = py + (ph - h) / 2, k = did.whole ? (float)did.done / (float)did.whole : 0;
    if (k > 1) k = 1;
    hot(H_NOTHING, 0, 0, x, y, w, h);
    d_box(x, y, w, h, 24, CARD, 1);
    d_text(NORMAL, x + 28, y + 54, T(S_SAVING), w - 56, INK, 1); d_text(SMALL, x + 28, y + 88, saving, w - 56, DIM, 1);
    d_box(x + 28, y + 116, w - 56, 10, 5, LIFT, 1); if (did.whole) d_box(x + 28, y + 116, (w - 56) * (k > 0.02f ? k : 0.02f), 10, 5, BLUE, 1);
    if (did.whole) { fmt(t, sizeof t, "%d %%", (int)(k * 100)); d_text(SMALL, x + 28, y + 162, t, 100, DIM, 1); }
    if (did.files) { fmt(t, sizeof t, T(S_FILES_SAVED), did.files); right_text(SMALL, x + w - 28, y + 162, t, 300, DIM, 1); }
    float b = button_width(T(S_CANCEL), -1);
    if (dialog.what) dots(x + w - 28 - b / 2, y + h - 56, 1); else { float c = button_width(T(S_HIDE), -1); button(H_SAVE_STOP, 0, x + w - 28 - b, y + h - 88, b, 64, T(S_CANCEL), 0); button(H_CLOSE, 0, x + w - 28 - b - 14 - c, y + h - 88, c, 64, T(S_HIDE), 0); }
    moving = 1;
  } else if (dialog.kind == D_LINK) {
    float w = tile ? pw - 40 : 620, h = tile ? ph - 24 : 760, x = cx - w / 2, y = py + (ph - h) / 2, room = tile ? h - 32 : 520;
    hot(H_CLOSE, 0, 0, px, py, pw, ph); hot(H_NOTHING, 0, 0, x, y, w, h);
    d_box(x, y, w, h, 24, CARD, 1);
    if (!dialog.link[0]) { dots(cx, y + h / 2, 1); return; }
    float side = qr_code(dialog.link, 0, 0, room, 0), l = tile ? x + side + 44 : x + 40, lw = tile ? w - side - 64 : w - 80;
    qr_code(dialog.link, tile ? x + 16 : cx - side / 2, tile ? y + (h - side) / 2 : y + 88 + (room - side) / 2, room, 1);
    if (!tile) d_text(NORMAL, x + 40, y + 56, subject.name, w - 130, INK, 1);
    icon_button(H_CLOSE, 0, 0, I_CLOSE, x + w - 10, y + 10, 68, DIM);
    float ty = tile ? y + 100 : y + 88 + room + 42;
    int n = d_lines(SMALL, l, ty, T(S_SHARE_TEXT), lw, 28, tile ? 6 : 2, INK, 1, 1);
    d_lines(SMALL, l, ty + (float)n * 28 + 4, dialog.link, lw, 26, 2, DIM, 1, 1);
  }
}
static void show_note(float bottom)
{
  if (!note_text[0]) return;
  u32 age = now - note_since;
  if (age > (note_bad ? 7000u : 3200u) && age < 0x80000000u) { note_text[0] = 0; return; }
  moving = 1;
  float a = age < 160 ? (float)age / 160 : 1, w = pw - 64, x = px + 32;
  int n = d_lines(NORMAL, 0, 0, note_text, w - 90, 34, 4, INK, 1, 0);
  float h = 32 + (float)n * 34, y = bottom - 20 - h + (float)(int)((1 - a) * 20);
  clip_to(px, py, pw, ph);
  d_box(x - 2, y - 2, w + 4, h + 4, 20, 0x3A4558, a); d_box(x, y, w, h, 18, LIFT, a);
  d_icon(note_bad ? I_ALERT : I_CHECK, x + 36, y + h / 2, 32, note_bad ? RED : GREEN, a);
  d_lines(NORMAL, x + 68, y + 42, note_text, w - 90, 34, 4, INK, a, 1);
}

/* ---- a frame ---- */
static int drawn_login = -1;
static const char *page_title(const page *p)
{
  static const short TITLE[9] = { S_FILES, S_FILES, S_PHOTOS, S_MUSIC, S_SEARCH, S_FAVES, S_CALENDAR, S_NOTICES, S_FILES };
  if (p->fill == FILL_STICK) return p->about.path[0] ? p->about.name : T(S_STICK);
  if (choosing && (!p->about.name[0] || depth == choose_base + 1)) return T(choosing == 1 ? S_MUSIC_FOLDER : S_PHOTO_FOLDER);
  if (p->fill == FILL_HOME) return tile && banner >= 60 ? "" : "Senscloud";      /* it stands above already */
  if ((p->fill == FILL_FOLDER || p->fill == FILL_TEXT || p->fill == FILL_STICK_TEXT) && p->about.path[0] && !str_eq(p->about.path, "/")) return p->about.name[0] ? p->about.name : folder_name(p->about.path);
  return T(p->fill < 9 ? TITLE[p->fill] : S_FILES);
}
static void look_what_came(void) { cloud_did(&did); if (did.count != did_seen) { did_seen = did.count; it_did(); } }
static void show_pages(void)
{
  float bottom = py + ph, top = py + HEAD;
  page *p = top_page();
  if (viewer_open && !details_open && !entry_open) { show_viewer(); show_note(bottom); return; }
  int typing = p && p->fill == FILL_SEARCH && field == F_WORDS && !tile && !driving && !settings_open && !details_open && !users_open;
  if (pl.show != SHOW_NOTHING && !pl.film && !entry_open && !typing) bottom = small_player();
  if (entry_open) show_entry();
  else if (details_open) { show_details(top, bottom); header(T(S_DETAILS), 1, 0); }
  else if (users_open) { show_users(top, bottom); header(T(S_USERS), 1, 0); }
  else if (settings_open) { show_settings(top, bottom); header(T(S_SETTINGS), 1, 0); }
  else if (p) {
    if (choosing) bottom = choose_bar(bottom);
    if (p->fill == FILL_SEARCH) show_search(p, top, bottom); else show_page(p, top, bottom);
    header(page_title(p), depth > 1 || offline(), choosing || p->fill == FILL_SEARCH || offline() ? 0 : 1);
  }
  show_note(bottom);
}
static void show_banner(void)                          /* what the unit leaves free above the small place: whose it is */
{
  if (!tile || banner < 60) return;
  float side = banner - 44 < 96 ? banner - 44 : 96, cy = py - banner / 2 + 6;
  clip_to(px, py - banner, pw, banner);
  d_box(px, py - banner, pw, banner, 0, BACK, 1);
  d_box(px + EDGE, cy - side / 2, side, side, side * 0.24f, CARD, 1); d_icon(I_CLOUD, px + EDGE + side / 2, cy, side * 0.62f, BLUE, 1);
  d_text(BIG, px + EDGE + side + 22, cy + 14, "Senscloud", pw - side - 2 * EDGE - 30, INK, 1);
}
int ui_frame(u32 ticks, rect *film)
{
  memset(film, 0, sizeof *film);
  os_lock(LOCK_UI);
  gone = ticks - now;
  if (gone > 100) gone = 16;                           /* nothing was drawn for a while: begin gently */
  now = ticks;
  moving = 0; art_news = 0;                            /* before anything is read: a change from now on sets it again */
  for (int i = 0; i < (int)(sizeof trash / sizeof *trash); i++) if (trash[i] && !trash[i]->busy) { page_free(trash[i]); trash[i] = 0; }
  if (pw <= 0 || ph <= 0) { spot_count = band_count = 0; os_unlock(LOCK_UI); return 0; }
  show_banner();
  auto_lock();
  pin_answer();
  if (!locked && pressed.id == H_CARD && finger.on && !finger.drag && !dialog.kind) { if (now - finger.t0 > HOLD && now - finger.t0 < 5000) hold_card(); else moving = 1; }
  spot_count = band_count = 0;
  press = pressed.id ? to(press, 1, 40) : 0;
  int state = drawn_login = login_state;
  update_drawn = update_ready;
  look_what_came();
  if (!viewer_open || !vw.doc) pdf_close();            /* however it was left */
  if (did.busy && !(is_saving() && dialog.kind != D_SAVE)) moving = 1;      /* saving a folder takes long: hidden, only its number is drawn */
  take_renewed();
  if (locked || pad.open) show_pad();                  /* and nothing else: neither pages nor names, pictures or notes */
  else if (player_open) { if (pl.film || pl.now.kind == K_VIDEO) show_film(film); else show_player(); show_note(py + ph - 110); }
  else if (login_switching) { clip_to(px, py, pw, ph); dots(px + pw / 2, py + ph / 2, 1); }      /* before the setup: Connect would sign out the one who is coming back */
  else if (state != LOGIN_IN && !offline()) { if (depth && state != LOGIN_WORKING) { close_pages(); settings_open = 0; } users_open = 0; if (dialog.kind != D_PICK && dialog.kind != D_SAY) dialog.kind = D_NONE; set_up(); show_note(py + ph - 5 * KEY_H - 8); }
  else {
    if (state == LOGIN_IN && depth && stack[0]->fill == FILL_STICK) close_pages();      /* signed in meanwhile */
    if (!depth) { typing_login = other_server = 0; open_page(FILL_HOME, 0); }
    if (depth == 1 && state == LOGIN_IN && now - born[0] > 900000 && now - born[0] < 0x80000000u && !driving) refresh(0);      /* what is coming up changes with the time */
    for (int d = 0; d < depth; d++) if (stack[d]->busy || renew[d]) moving = 1;      /* what comes has to be drawn, also when nothing else moves by then */
    show_pages();
  }
  if (dialog.kind && (!locked || dialog.kind == D_FORGOT)) show_dialog();
  os_unlock(LOCK_UI);
  return 1;
}
int ui_moving(void)
{
  static cloud_result r;
  if (moving || art_news || login_state != drawn_login || update_ready != update_drawn || (pin_state != PIN_IDLE && pin_state != PIN_WORKING)) return 1;
  cloud_did(&r);
  return r.count != did_seen || r.busy != did.busy || (r.busy && r.what == DO_SAVE && saved_part(&r) != saved_part(&did));
}

void ui_banner(int h) { os_lock(LOCK_UI); banner = h > 0 ? (float)h : 0; moving = 1; os_unlock(LOCK_UI); }
void ui_place(int x, int y, int w, int h, int small) { os_lock(LOCK_UI); px = (float)x; py = (float)y; pw = (float)w; ph = (float)h; tile = small; touched = now; moving = 1; os_unlock(LOCK_UI); }
void ui_moving_car(int on)
{
  if (!on == !driving) return;
  os_lock(LOCK_UI);
  driving = on != 0; moving = 1; vw.slides = 0; touched = now;
  if (driving) {
    if (dialog.kind == D_DELETE || dialog.kind == D_LINK || dialog.kind == D_FORGOT || dialog.kind == D_DATE) dialog.kind = D_NONE;
    if (!ui_passenger && player_open && !locked && (pl.film || pl.now.kind == K_VIDEO || (ui_count == 1 && ui_queue[0].kind == K_VIDEO))) {
      rider_film = ui_queue[0]; player_open = 0;
      open_dialog(D_PASSENGER, 0); dialog.title = S_FILM_STOPPED;
    }
    if (finger.drag == 4) { memset(&finger, 0, sizeof finger); pressed.id = H_NONE; }
    if (pin_state != PIN_WORKING) { pin_wipe(pad.digits, PIN_DIGITS); pin_wipe(pad.first, PIN_DIGITS); pad.n = 0; if (pad.mode == PAD_AGAIN) pad.mode = PAD_NEW; }
  }
  auto_lock();
  os_unlock(LOCK_UI);
}
void ui_shown(int shown)
{
  os_lock(LOCK_UI);
  if (!shown) { ui_passenger = 0; places_save(1); }
  if (!shown && !hidden) { hidden = 1; hidden_at = os_ticks(); memset(&finger, 0, sizeof finger); pressed.id = H_NONE; }
  auto_lock();                                         /* with the time it was away, before it is seen again */
  if (shown) hidden = 0;
  moving = 1;
  os_unlock(LOCK_UI);
}
int ui_locked(void)
{
  os_lock(LOCK_UI);
  auto_lock();
  int r = locked;
  os_unlock(LOCK_UI);
  return r;
}

static void keep_places(const ui_player *p)            /* pl is what it was a moment ago */
{
  static int doc_at = -1;
  int other = pl.now.id != p->now.id || !str_eq(pl.now.path, p->now.path), over = pl.active && (!p->active || other || p->show == SHOW_PAUSE);
  static u32 kept;
  if (pl.active && pl.length && (over || now - kept > 5000)) {
    kept = now;
    if (pl.now.kind == K_VIDEO || pl.length >= LONG_SONG) place_keep(&pl.now, pl.at, pl.length);
    last_at(&pl.now, pl.at);
  }
  if (viewer_open && vw.doc && vw.pages > 0) { if (vw.at != doc_at) { doc_at = vw.at; place_keep(&paper, (u32)vw.at, (u32)vw.pages); } } else doc_at = -1;
  places_save(over && !other);
  if (pl.now.kind == K_VIDEO && pl.show != SHOW_NOTHING && p->show == SHOW_NOTHING) ui_passenger = 0;      /* the film is over; a song that makes room for it is not meant */
}
void ui_playing(const ui_player *p)
{
  os_lock(LOCK_UI);
  int was = pl.show;
  keep_places(p);
  if (p->show != pl.show || p->text != pl.text || p->next != pl.next || p->at / 500 != pl.at / 500 || p->length != pl.length || p->now.id != pl.now.id || !str_eq(p->title, pl.title)) moving = 1;
  if (p->show != pl.show && p->show == SHOW_PAUSE) touched = now;
  pl = *p;
  update_wait = pl.active;
  if (was != SHOW_NOTHING && pl.show == SHOW_NOTHING && !(p->text && p->text[0])) player_open = 0;
  os_unlock(LOCK_UI);
}
void ui_start(void)
{
  str_copy(address, sizeof address, g_set.address); str_copy(user, sizeof user, g_set.login);
  places_load();
  pin_start();
  locked = pin_there() != PIN_NONE;                    /* always at the start */
  pad_begin(PAD_UNLOCK);
}
