/* ui_test.c - the screens without a screen: time is made up, touches go in as in the car, what can be pressed is looked up in browse.c and
 * what is written is caught on its way to draw.c. OpenGL is a stand-in that takes everything. Run by ui_test.py, against tests/mock_nextcloud.py.
 *   story                            what a user does, step by step
 *   pin new|again|damaged|forgot     the lock; each is a start of its own
 *   offline                          no server, but a USB stick
 *   texts                            every text in every language
 *   monkey <seed>, locked <seed>     touches anywhere, for memory errors and broken rules; locked: one that must not get past the PIN */
#define os_ticks test_ticks                            /* browse.c and pin.c live in the time made up here (ui_test.py builds pin.c with the same) */
#include "../core/draw.h"
static float see_text(int size, float x, float y, const char *s, float most, u32 rgb, float a);
static int see_lines(int size, float x, float y, const char *s, float most, float step, int lines, u32 rgb, float a, int draw);
static void see_slice(int size, float x, float y, const char *s, int n, u32 rgb, float a);
#define d_text see_text
#define d_lines see_lines
#define d_slice see_slice
#include "../core/browse.c"
#undef d_text
#undef d_lines
#undef d_slice
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void host_folders(const char *project, const char *data);
static int fails;
static void check(const char *what, int ok) { printf("%s %s\n", ok ? "ok   " : "FAIL ", what); fflush(stdout); fails += !ok; }

/* ---- what is written on the screen, in the last frame ---- */
static char seen_text[90000];
static int seen_n;
static void see(const char *s, int n) { if (n < 0) n = (int)strlen(s); if (seen_n + n + 2 < (int)sizeof seen_text) { memcpy(seen_text + seen_n, s, (size_t)n); seen_n += n; seen_text[seen_n++] = '\n'; seen_text[seen_n] = 0; } }
static float see_text(int size, float x, float y, const char *s, float most, u32 rgb, float a) { see(s, -1); return d_text(size, x, y, s, most, rgb, a); }
static int see_lines(int size, float x, float y, const char *s, float most, float step, int lines, u32 rgb, float a, int draw) { if (draw) see(s, -1); return d_lines(size, x, y, s, most, step, lines, rgb, a, draw); }
static void see_slice(int size, float x, float y, const char *s, int n, u32 rgb, float a) { see(s, n); d_slice(size, x, y, s, n, rgb, a); }
static int sees(const char *s) { return strstr(seen_text, s) != 0; }

/* ---- the stand-in for OpenGL ---- */
static int gl_any(void) { return 0; }
static int gl_one(void) { return 1; }
static void gl_status(unsigned a, unsigned b, int *v) { (void)a; (void)b; *v = 1; }
static void gl_get(unsigned a, int *v) { (void)a; *v = 0; }
static void *find(const char *n)
{
  if (!strcmp(n, "glGetShaderiv") || !strcmp(n, "glGetProgramiv") || !strcmp(n, "glGetVertexAttribiv")) return (void *)gl_status;
  if (!strcmp(n, "glGetIntegerv")) return (void *)gl_get;
  if (!strcmp(n, "glCreateShader") || !strcmp(n, "glCreateProgram")) return (void *)gl_one;
  return (void *)gl_any;
}

/* ---- time, the player that only pretends, and the finger ---- */
static u32 real(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u32)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
static volatile u32 t0 = 50000;
u32 test_ticks(void) { return t0; }
static ui_player fake;
static int started, frames;
static void frame(void)
{
  static u32 last;
  u32 r = real();
  if (last) t0 += r - last;
  last = r;
  if (ui_locked() && fake.film) memset(&fake, 0, sizeof fake);      /* as the shell does */
  ui_playing(&fake);
  if (ui_moving()) { seen_n = 0; seen_text[0] = 0; draw_all(0, 0, 0, 0, 0, t0, 0); frames++; }
}
static void run_ms(int ms) { for (int i = 0; i < ms; i += 16) { t0 += 16; frame(); } }
static void begin(void)
{
  memset(&fake, 0, sizeof fake);
  fake.now = ui_queue[ui_at]; fake.show = SHOW_PAUSE; fake.active = 1; fake.at = ui_from; fake.length = 200000; fake.next = ui_at + 1 < ui_count; fake.film = fake.now.kind == K_VIDEO; fake.text = "";
  if (!fake.film) str_copy(fake.title, sizeof fake.title, "A made-up title");
  started++;
}
static int does(int what)
{
  if (what == UI_START) begin();
  if (what == UI_STOP) memset(&fake, 0, sizeof fake);
  if (what == UI_FULL) ui_place(10, 56, 748, 856, 0);
  if (what == UI_TOGGLE && fake.show) fake.show = fake.show == SHOW_PAUSE ? SHOW_PLAY : SHOW_PAUSE;
  if (what == UI_SEEK) fake.at = ui_from;
  if (what == UI_NEXT && ui_at + 1 < ui_count) { ui_at++; ui_from = 0; begin(); }
  if (what == UI_PREV) { if (ui_at) ui_at--; ui_from = 0; begin(); }
  return what;
}
static int down(float x, float y) { return does(ui_touch(0, (int)x, (int)y, t0)); }
static int move(float x, float y) { return does(ui_touch(2, (int)x, (int)y, t0)); }
static int up(float x, float y) { return does(ui_touch(1, (int)x, (int)y, t0)); }
static spot *find_spot(int id, int a, int b) { for (int i = 0; i < spot_count; i++) if (spots[i].id == id && (a == -1 || spots[i].a == a) && (b == -1 || spots[i].b == b)) return &spots[i]; return 0; }
static spot copy_of(int id, int a) { spot none = { 0 }, *s = find_spot(id, a, -1); if (!s) { printf("      not there: %d %d\n", id, a); fails++; } return s ? *s : none; }
static int tap_at(float x, float y) { int r = down(x, y); run_ms(60); int s = up(x, y); run_ms(60); return r ? r : s; }
static int tap_cancel(void);
static int tap(int id, int a, int b)
{
  if (id == H_CLOSE) return tap_cancel();              /* the first one is all of the screen, and its middle is under the dialog */
  spot *s = find_spot(id, a, b);
  if (!s) { printf("      cannot be pressed: %d %d %d\n", id, a, b); fails++; return -1; }
  return tap_at(s->x + s->w / 2, s->y + s->h / 2);
}
static int tap_cancel(void)                            /* the button of a question, not all of the screen around it */
{
  for (int i = 0; i < spot_count; i++) if (spots[i].id == H_CLOSE && spots[i].w < 400) return tap_at(spots[i].x + spots[i].w / 2, spots[i].y + spots[i].h / 2);
  printf("      there is no Cancel\n"); fails++; return -1;
}
static void swipe(float x0, float y0, float x1, float y1) { down(x0, y0); for (int i = 1; i <= 8; i++) { run_ms(16); move(x0 + (x1 - x0) * (float)i / 8, y0 + (y1 - y0) * (float)i / 8); } up(x1, y1); }
static int until(int (*f)(void), int ms) { for (int i = 0; i < ms / 10; i++) { frame(); if (f()) return 1; os_sleep(10); } return f(); }
static int is_in(void) { return login_state == LOGIN_IN && !login_switching; }
static int refused(void) { return login_state == LOGIN_FAILED; }
static int has_code(void) { return login_state == LOGIN_LINK; }
static int filled(void) { return depth && !stack[depth - 1]->busy && !renew[depth - 1]; }
static int settled(void) { return !login_switching && (login_state == LOGIN_IN || login_state == LOGIN_NONE); }
static int done(void) { cloud_result r; cloud_did(&r); return !r.busy && r.count == did_seen; }
static int answered(void) { return pin_state == PIN_IDLE; }
static page *top(void) { return stack[depth - 1]; }
static void came(void) { until(filled, 20000); run_ms(300); }
static void did_it(void) { run_ms(20); until(done, 20000); run_ms(100); }
static void full(void) { ui_place(10, 56, 748, 856, 0); run_ms(60); }
static void small(void) { ui_banner(179); ui_place(8, 499, 748, 397, 1); run_ms(60); }
static void drive(int on) { ui_moving_car(on); run_ms(60); }
static void home(void) { for (int i = 0; i < 30 && (depth > 1 || player_open || settings_open || users_open || details_open || viewer_open || entry_open); i++) { dialog.kind = D_NONE; moving = 1; run_ms(20); if (!find_spot(H_BACK, -1, -1)) break; tap(H_BACK, -1, -1); run_ms(60); } came(); }
static void scroll_to(int id, int a) { for (int i = 0; i < 25 && !(find_spot(id, a, -1) && find_spot(id, a, -1)->h >= 60); i++) { swipe(380, 640, 380, 440); run_ms(1500); } }
static void to_top(void) { for (int i = 0; i < 40 && top()->y > 0; i++) { swipe(380, 440, 380, 740); run_ms(1200); } }
static void open_at(int tile_) { home(); tap(H_TILE, tile_, -1); came(); }
static int card_at(const char *name)                   /* scrolls to it and gives its place in the first row, -1: it is not there */
{
  page *p = top();
  for (int k = 0; p->rows && k < p->r[0].count; k++) if (str_eq(p->r[0].items[k].name, name)) { for (int i = 0; i < 40 && !(find_spot(H_CARD, 0, k) && find_spot(H_CARD, 0, k)->h > 60); i++) { swipe(380, 640, 380, 480); run_ms(1200); } return find_spot(H_CARD, 0, k) ? k : -1; }
  printf("      not there: %s\n", name);
  return -1;
}
static int open_card(const char *name) { int k = card_at(name); if (k < 0) { fails++; return 0; } tap(H_CARD, 0, k); came(); return 1; }
static int open_folder(const char *a, const char *b, const char *c) { open_at(0); return open_card(a) && (!b || open_card(b)) && (!c || open_card(c)); }
static void word(const char *s)
{
  for (; *s; s++) {
    int upper = *s >= 'A' && *s <= 'Z', sign = !strchr("abcdefghijklmnopqrstuvwxyz1234567890.-/ ", *s | (upper ? 32 : 0));
    if (upper) tap(H_KEY, K_SHIFT, -1);
    if (sign) tap(H_KEY, K_SIGNS, -1);
    tap(H_KEY, *s == ' ' ? K_SPACE : *s, -1);
    if (sign) tap(H_KEY, K_SIGNS, -1);
  }
}
static void empty(void) { int cap; for (int i = 0; i < 500 && field_text(&cap)[0]; i++) if (tap(H_KEY, K_DELETE, -1) < 0) return; }
static void digits(const char *s) { for (; *s; s++) tap(H_PIN, *s - '0', -1); until(answered, 20000); run_ms(100); }
static int big_back(void)                              /* wide enough for a thumb, and over nothing else that can be pressed */
{
  spot *b = find_spot(H_BACK, -1, -1);
  if (!b || b->w < 160 || b->h < 64) { printf("      %d x %d\n", b ? (int)b->w : 0, b ? (int)b->h : 0); return 0; }
  for (spot *s = spots; s < spots + spot_count; s++) if (s != b && s->id != H_NOTHING && s->x < b->x + b->w && b->x < s->x + s->w && s->y < b->y + b->h && b->y < s->y + s->h) { printf("      over %d\n", s->id); return 0; }
  return 1;
}
static int accent(int key, int want)                   /* the letter held down, and the finger slid onto one of its accents */
{
  int cap, at = -1;
  spot *k = find_spot(H_KEY, key, -1);
  if (!k) return 0;
  float x = k->x + k->w / 2, y = k->y + k->h / 2;
  down(x, y); run_ms(500);
  for (int i = 0; i < held.n; i++) if (held.alt[i] == want) at = i;
  if (at >= 0) { x = held.x + held.w * ((float)at + 0.5f); y = held.y + held.h / 2; move(x, y); run_ms(30); }
  up(x, y); run_ms(30);
  const u8 *t = (const u8 *)field_text(&cap);
  int ok = at >= 0 && (int)((t[0] & 31) << 6 | (t[1] & 63)) == want && !t[2];
  empty();
  return ok;
}
static int kept(const char *line) { u32 n; char *f = (char *)os_load("settings.txt", &n); int ok = f && strstr(f, line); os_free(f); return ok; }
static int large_targets(void)                         /* nothing is too small for a finger. A row half scrolled out is not counted */
{
  int bad = 0;
  for (spot *s = spots; s < spots + spot_count; s++) {
    if (s->id == H_KEY || s->id == H_NOTHING || (s->w >= 64 && s->h >= 64)) continue;
    if (!on_down(s) && (s->y <= view.y + 1 || s->y + s->h >= py + ph - 100 || s->y <= py + 90)) continue;
    printf("      %d is %d x %d\n", s->id, (int)s->w, (int)s->h); bad++;
  }
  return !bad;
}

/* ---- the story ---- */
static void typing(void)
{
  int cap;
  empty();
  spot k = copy_of(H_KEY, 'q'), e = copy_of(H_KEY, 'e'); float x = k.x + k.w / 2, y = k.y + k.h / 2;
  down(x, y); check("a key types as soon as it is touched", str_eq(field_text(&cap), "q")); move(x + 200, y + 100); up(x + 200, y + 100); run_ms(30);
  check("and once only, wherever the finger goes", str_eq(field_text(&cap), "q")); empty();
  down(e.x + 20, e.y + 20); run_ms(60); check("a short press shows no accents", !held.open); up(e.x + 20, e.y + 20); run_ms(30);
  down(e.x + 20, e.y + 20); run_ms(500); check("a long one does", held.open && held.n > 3); up(e.x + 20, e.y + 20); run_ms(30); check("let go on the key itself, it stays the letter", str_eq(field_text(&cap), "ee")); empty();
  check("the five Romanian letters can be typed", accent('a', 0x103) && accent('a', 0xE2) && accent('i', 0xEE) && accent('s', 0x219) && accent('t', 0x21B));
  check("and those of the other languages", accent('a', 0xE5) && accent('o', 0xF6) && accent('u', 0xFC) && accent('s', 0xDF) && accent('n', 0xF1) && accent('c', 0xE7) && accent('e', 0xE9));
  tap(H_KEY, K_SHIFT, -1); check("capitals, too", accent('S', 0x218)); if (shift) tap(H_KEY, K_SHIFT, -1);
}
static void approve(void) { char c[400]; snprintf(c, sizeof c, "curl -s -o /dev/null '%s'", getenv("CLOUD_APPROVE")); if (system(c)) fails++; }
static void sign_in(void)
{
  server h;
  small(); check("in the small place there is only the way to the full screen", spot_count == 1 && spots[0].id == H_FULL);
  spot f = spots[0];
  check("full screen waits for the finger to be lifted", down(f.x + 30, f.y + 30) == UI_NOTHING); run_ms(40); check("then it comes", up(f.x + 30, f.y + 30) == UI_FULL); run_ms(60);
  check("the setup asks for the server, and shows the way to the stick", find_spot(H_CONNECT, -1, -1) && find_spot(H_STICK, 1, -1) && !find_spot(H_BACK, -1, -1));
  typing();
  word("https:/cloud.example.com"); check("an address with a slash too few is understood", server_parse(&h, address) && h.tls && str_eq(h.host, "cloud.example.com")); empty();
  word(getenv("CLOUD")); check("an address is typed", str_eq(address, getenv("CLOUD")));
  tap(H_CHECK, -1, -1); check("the certificate's check can be turned off", !g_set.check); tap(H_CHECK, -1, -1);
  tap(H_CONNECT, -1, -1); check("it connects, and a code comes", until(has_code, 20000)); run_ms(100);
  check("the code is drawn, not the link in letters", sees(T(S_SCAN)) && !sees("/login/v2/"));
  tap(H_USE_PASSWORD, -1, -1); check("a password can be typed instead", find_spot(H_LOGIN, -1, -1) != 0); check("nothing is too small for a finger", large_targets());
  tap(H_FIELD, F_USER, -1); empty(); word(getenv("CLOUD_USER")); tap(H_FIELD, F_PASSWORD, -1); word("wrong"); tap(H_LOGIN, -1, -1); until(refused, 20000); run_ms(100);
  check("a wrong one does not get in, and is gone", login_state == LOGIN_FAILED && !password[0] && sees(login_text));
  tap(H_FIELD, F_PASSWORD, -1); word(getenv("CLOUD_PASSWORD")); check("it is not shown", !sees(getenv("CLOUD_PASSWORD"))); tap(H_SHOW_PASSWORD, -1, -1); check("unless one wants to", sees(getenv("CLOUD_PASSWORD")));
  tap(H_USE_LINK, -1, -1); check("back to the code", until(has_code, 20000)); run_ms(100); approve();
  check("allowed on the phone, it goes on by itself", until(is_in, 20000)); frame(); check("home comes", until(filled, 20000) && top()->fill == FILL_HOME && !top()->error[0]); run_ms(400);
}
static int no_waits(void) { return !art_waits(); }
static int read_yet(void) { int n; const char *why; return pdf_state(&n, &why) != PDF_OPENING; }
static int shut(void) { int n; const char *why; return pdf_state(&n, &why) == PDF_CLOSED; }
static void leafed(void) { until(read_yet, 20000); run_ms(500); until(no_waits, 20000); run_ms(60); }
static int page_there(int k) { u32 s; float a; int f; art_piece z = { vw.doc, k, 0, 0, 0, 0, 0 }; return art_page(&z, 1, t0, &s, &a, &f) >= 0; }
static int second_there(void) { return page_there(1); }
static void controls(void) { if (!find_spot(H_ZOOM_IN, -1, -1)) { run_ms(500); tap_at(380, 480); run_ms(400); } }
static void papers(void)                               /* the PDFs in Documents */
{
  open_card("Tyre book.pdf"); leafed(); controls();
  check("a PDF opens", viewer_open && vw.doc && !details_open && vw.pages == 12 && page_there(0) && sees("Tyre book.pdf") && sees("1 / 12")); check("back is large there, too", big_back()); check("nothing is too small for a finger", large_targets()); check("no slideshow in it", !find_spot(H_SLIDES, -1, -1));
  check("the next page is there before it is asked for", until(second_there, 20000) && vw.at == 0);
  swipe(600, 500, 200, 500); run_ms(500); check("a swipe leafs on", vw.at == 1); swipe(200, 500, 600, 500); run_ms(500); check("and back", vw.at == 0); swipe(200, 500, 600, 500); run_ms(500); check("before the first there is none", vw.at == 0 && viewer_open);
  leafed(); controls();
  { spot b = copy_of(H_BAR, -1); down(b.x + 30, b.y + 30); run_ms(30); move(b.x + b.w / 2, b.y + 30); run_ms(30); char t[20]; fmt(t, sizeof t, "%d / 12", bar_page(bar_at) + 1); int says = sees(t) && bar_page(bar_at) >= 5 && bar_page(bar_at) <= 6; int r = up(b.x + b.w / 2, b.y + 30); run_ms(60);
    check("pulling the bar says to which page, and goes there", says && r == UI_NOTHING && vw.at >= 5 && vw.at <= 6 && !player_open); leafed(); controls(); b = copy_of(H_BAR, -1); down(b.x + 30, b.y + 30); run_ms(30); move(b.x + b.w + 80, b.y + 30); run_ms(30); up(b.x + b.w + 80, b.y + 30); run_ms(60); check("to the last one at its end", vw.at == 11); }
  leafed(); controls(); tap(H_ZOOM_IN, -1, -1); tap(H_ZOOM_IN, -1, -1); run_ms(700); leafed(); check("larger, it is drawn anew as fine as the screen", vw.zoom > 2 && vw.part.wide > 700 && vw.part.w < 0.6f && !memcmp(&vw.part, &vw.next, sizeof vw.part));
  art_piece was = vw.part; swipe(300, 300, 420, 500); run_ms(500); leafed(); check("and again where it is moved to", vw.at == 11 && memcmp(&was, &vw.part, sizeof was) && !memcmp(&vw.part, &vw.next, sizeof was));
  drive(1); check("not while the car moves", sees(T(S_MOVING)) && !find_spot(H_ZOOM_IN, -1, -1) && !find_spot(H_BAR, -1, -1)); drive(0); check("parked again, it is still at its page", viewer_open && vw.at == 11);
  small(); run_ms(200); full(); controls(); tap(H_VIEW_DETAILS, -1, -1); check("its details", details_open && str_eq(subject.name, "Tyre book.pdf")); int doc_ = vw.doc; tap(H_OPEN, -1, -1); check("and from there back into it, as it was", !details_open && viewer_open && vw.doc == doc_ && vw.at == 11);
  tap(H_BACK, -1, -1); run_ms(100); check("back is the folder, and the document is closed", !viewer_open && shut() && sees("Budget.xlsx"));
  open_card("Tyre book.pdf"); leafed(); check("at its last page it begins anew", vw.at == 0); swipe(600, 500, 200, 500); run_ms(500); leafed(); swipe(600, 500, 200, 500); run_ms(500); check("on the third", vw.at == 2); tap_at(380, 480); run_ms(200); controls(); tap(H_BACK, -1, -1); run_ms(100); open_card("Tyre book.pdf"); leafed(); check("opened again, it is where one stopped", vw.at == 2); controls(); tap(H_BACK, -1, -1); run_ms(100);
  open_card("Shut.pdf"); leafed(); check("one with a password says so", viewer_open && sees("password") && find_spot(H_PAPER_AGAIN, -1, -1)); doc_ = vw.doc; tap(H_PAPER_AGAIN, -1, -1); leafed(); check("trying again asks anew", vw.doc != doc_ && sees("password")); tap(H_BACK, -1, -1); run_ms(100);
}
static void files(void)
{
  char t[60];
  open_at(0); check("Files", top()->fill == FILL_FOLDER && sees("Documents") && sees("Photos") && !sees(".hidden")); check("back is large, and free", big_back()); check("nothing is too small for a finger", large_targets());
  fmt(t, sizeof t, T(S_ITEMS), top()->r[0].total); check("how many there are", top()->r[0].total > 8 && sees(t));
  int before = depth;
  { spot s = copy_of(H_CARD, 0); check("a card does nothing yet when it is touched", down(s.x + 90, s.y + 40) == UI_NOTHING && depth == before); run_ms(40); up(s.x + 90, s.y + 40); check("but when the finger is lifted", depth == before + 1); }
  came();
  { spot b = copy_of(H_BACK, -1); down(b.x + 150, b.y + 40); check("back acts as soon as it is touched, also at its right end", depth == before);
    run_ms(200); move(b.x + 60, b.y + 60); run_ms(400); up(b.x + 60, b.y + 60); run_ms(60); check("one press is one step back", depth == before); }
  { spot *c = find_spot(H_CARD, 0, 3), s = { 0 }; check("there is a fourth card", c != 0); if (c) s = *c; down(s.x + 90, s.y + 40); for (int i = 1; i < 6; i++) { run_ms(16); move(s.x + 90, s.y + 40 - (float)i * 20); } up(s.x + 90, s.y - 60); run_ms(1500); check("a finger that scrolls opens nothing", depth == before); }
  open_card("Many files"); int had = top()->r[0].count; check("a long folder comes in parts", top()->r[0].total == 700 && had < 700);
  for (int i = 0; i < 150 && top()->r[0].count == had; i++) { swipe(380, 760, 380, 160); run_ms(60); until(filled, 5000); }
  check("scrolling down brings the next part", top()->r[0].count > had); run_ms(4000); tap(H_BACK, -1, -1); run_ms(200); to_top();
  tap(H_GRID, -1, -1); run_ms(200); check("as tiles", g_set.grid && kept("grid=1") && sees("Documents")); tap(H_GRID, -1, -1);
  tap(H_SORT, -1, -1); check("the order can be chosen", dialog.kind == D_PICK && sees(T(S_SORT_SIZE))); tap(H_PICKED, P_SORT, SORT_NEWEST); came(); check("and is kept", g_set.sort == SORT_NEWEST && kept("sort=1") && !dialog.kind);
  tap(H_SORT, -1, -1); tap(H_PICKED, P_SORT, SORT_NAME); came();
  /* a text, a document, a new folder, another name, deleting */
  open_card("Readme.md"); check("a text is shown, with its accents", top()->fill == FILL_TEXT && sees("Welcome") && sees("București")); check("Markdown's stars are not", !sees("**made-up**")); tap(H_BACK, -1, -1); run_ms(100);
  open_card("Documents"); check("a folder says where one is, and how many there are", sees("Files \xE2\x80\xBA Documents") && sees("Items: "));
  open_card("Budget.xlsx"); check("a document of another kind says that it cannot be opened here", details_open && sees(T(S_CANNOT_OPEN)) && !find_spot(H_OPEN, -1, -1) && find_spot(H_SHARE, -1, -1) && find_spot(H_SAVE, -1, -1)); tap(H_BACK, -1, -1); run_ms(100);
  papers();
  tap(H_DETAILS, 0, card_at("Service receipt.pdf")); check("the details of a PDF offer to open it", details_open && !sees(T(S_CANNOT_OPEN)) && find_spot(H_OPEN, -1, -1) && find_spot(H_SHARE, -1, -1));
  tap(H_SHARE, -1, -1); check("a link to share, as a code", dialog.kind == D_LINK); did_it(); check("with the link under it", strstr(dialog.link, "/s/") && sees("/s/")); tap(H_CLOSE, -1, -1);
  tap(H_FAVE, -1, -1); did_it(); check("a favourite", subject.fav && sees(T(S_FAVE_ADDED))); tap(H_FAVE, -1, -1); did_it(); check("and none again", !subject.fav);
  tap(H_SAVE, -1, -1); did_it(); check("saved onto the stick", !dialog.kind && sees(T(S_SAVED)));
  tap(H_RENAME, -1, -1); check("its name can be typed anew", entry_open == 1 && str_eq(entry, "Service receipt.pdf")); empty(); word("Bill 1.pdf"); tap(H_ENTER, -1, -1); did_it(); came();
  check("the folder has the new name", !entry_open && !details_open && sees("Bill 1.pdf") && !sees("Service receipt.pdf"));
  drive(1); tap(H_DETAILS, 0, card_at("Bill 1.pdf")); check("no opening while the car moves", details_open && !find_spot(H_OPEN, -1, -1)); drive(0); tap(H_BACK, -1, -1); run_ms(60);
  tap(H_DETAILS, 0, card_at("Bill 1.pdf")); tap(H_DELETE, -1, -1); check("deleting asks first", dialog.kind == D_DELETE);
  { cloud_result r; spot y = copy_of(H_DELETE_SURE, -1); down(y.x + 20, y.y + 20); run_ms(40); cloud_did(&r); check("a touch alone deletes nothing", !r.busy && dialog.kind == D_DELETE); move(y.x - 300, y.y - 300); up(y.x - 300, y.y - 300); run_ms(60);
    cloud_did(&r); check("nor does a finger that slides away", !r.busy && dialog.kind == D_DELETE); }
  tap_cancel(); check("Cancel is Cancel", !dialog.kind && details_open);
  tap(H_DELETE, -1, -1); tap(H_DELETE_SURE, -1, -1); did_it(); came(); check("lifted on it, it is gone", !details_open && !sees("Bill 1.pdf"));
  to_top(); tap(H_NEW_FOLDER, -1, -1); tap(H_KEY, 'T', -1); word("rip");      /* it begins with a capital by itself */
  tap(H_ENTER, -1, -1); did_it(); came(); check("a new folder", sees("Trip"));
}
static void pictures(void)
{
  open_at(1); check("Photos", top()->fill == FILL_PHOTOS && top()->r[0].count > 5);
  { int all = top()->r[0].count; u32 newest = top()->r[0].items[0].time; check("all of them, the newest first", sees(T(S_ANY_DATE)) && sees(T(S_SORT_NEWEST)));
    tap(H_PHOTO_SORT, -1, -1); came(); check("the oldest first", sees(T(S_OLDEST)) && top()->r[0].items[0].time < newest && kept("photo_sort=1")); tap(H_PHOTO_SORT, -1, -1); came(); check("and back", top()->r[0].items[0].time == newest);
    int y, m, d; day_of(local(newest) / 86400, &y, &m, &d); tap(H_PHOTO_DATE, -1, -1); check("a date can be chosen", dialog.kind == D_DATE && sees(T(S_JANUARY)) && sees(T(S_JANUARY + 11))); small(); check("in the small place, too", find_spot(H_DATE, 12, -1) && find_spot(H_DATE, 0, -1) && find_spot(H_DATE, 0, -1)->y + 64 <= 896); full();
    while (dialog.what > y) tap(H_YEAR, -1, -1); while (dialog.what < y) tap(H_YEAR, 1, -1); tap(H_DATE, m + 1, -1); came(); char t[60]; fmt(t, sizeof t, "%s %d", T(S_JANUARY + m), y); int only = top()->r[0].count > 0; for (int i = 0; i < top()->r[0].count; i++) { int y2, m2; day_of(local(top()->r[0].items[i].time) / 86400, &y2, &m2, &d); only &= y2 == y && m2 == m; } check("only that month", only && top()->r[0].count < all && sees(t));
    tap(H_PHOTO_DATE, -1, -1); tap(H_YEAR, -1, -1); for (int i = 0; i < 30; i++) tap(H_YEAR, -1, -1); tap(H_DATE, 0, -1); came(); check("a year without any says so", sees(T(S_NO_PHOTOS_THEN))); tap(H_PHOTO_DATE, -1, -1); drive(1); check("not on the road", !dialog.kind && !find_spot(H_PHOTO_DATE, -1, -1)); drive(0);
    tap(H_PHOTO_DATE, -1, -1); tap(H_DATE, ANY_DATE, -1); came(); check("all dates again", top()->r[0].count == all); }
  { spot s = { 0 }; for (int i = 0; i < spot_count && !s.id; i++) if (spots[i].id == H_CARD && item_at(spots[i].a, spots[i].b)->kind == K_IMAGE) s = spots[i]; tap_at(s.x + s.w / 2, s.y + s.h / 2); run_ms(300); }
  check("a picture fills the screen", viewer_open && find_spot(H_ZOOM_IN, -1, -1)); check("back is large there, too", big_back());
  int at = vw.at; swipe(600, 500, 200, 500); run_ms(500); check("a swipe brings the next one", vw.at > at); swipe(200, 500, 600, 500); run_ms(500); check("and the one before", vw.at == at);
  run_ms(500); if (!find_spot(H_ZOOM_IN, -1, -1)) { tap_at(380, 480); run_ms(500); }
  tap(H_ZOOM_IN, -1, -1); run_ms(300); check("larger", vw.zoom > 1.3f); tap(H_ZOOM_OUT, -1, -1); run_ms(300);
  tap(H_SLIDES, -1, -1); at = vw.at; for (int i = 0; i < 3000 && vw.at == at; i++) { run_ms(16); os_sleep(5); } check("the slideshow goes on by itself", vw.at != at);
  drive(1); check("not while the car moves", !vw.slides && !viewer_on() && !find_spot(H_ZOOM_IN, -1, -1)); drive(0); check("parked again, the picture is still there", viewer_open); home();
}
static void videos(void)
{
  ui_video = 0; open_folder("Films", 0, 0); int s0 = started; open_card("Moov first.mp4"); check("without the unit's decoder a video says so", started == s0 && details_open && sees(T(S_FILM_UNIT))); tap(H_BACK, -1, -1); run_ms(100);
  ui_video = 1; open_card("Moov first.mp4"); check("with it, it plays", started == s0 + 1 && player_open && ui_count == 1 && ui_queue[0].playable == 1 && !ui_from);
  check("one that plays as it is has no quality to choose", find_spot(H_DELAY_OPEN, -1, -1) && !find_spot(H_QUALITY, -1, -1)); check("back is large", big_back());
  tap(H_DELAY_OPEN, -1, -1); check("the sound's delay", dialog.kind == D_DELAY);
  { spot p = copy_of(H_DELAY, 1), m = { 0 };
    down(p.x + 40, p.y + 30); check("25 ms a press, at once", g_set.delay == 25); up(p.x + 40, p.y + 30); run_ms(40);
    for (int i = 0; i < 25; i++) tap(H_DELAY, 1, -1);
    check("up to 500", g_set.delay == 500 && kept("delay=500")); tap(H_DELAY, 0, -1); check("back to 0", g_set.delay == 0);
    for (int i = 0; i < spot_count; i++) if (spots[i].id == H_DELAY && spots[i].a == -1) m = spots[i];
    for (int i = 0; i < 16; i++) tap_at(m.x + 40, m.y + 30);
    check("down to -300", g_set.delay == -300 && kept("delay=-300")); g_set.delay = 100; settings_load(); check("and read again at the start", g_set.delay == -300); }
  tap(H_DELAY, 0, -1); tap(H_CLOSE, 0, -1); check("it still plays", player_open && fake.show == SHOW_PAUSE);
  { spot g = copy_of(H_TOGGLE, -1); int r = down(g.x + 60, g.y + 60); check("pause acts as soon as it is touched", r == UI_TOGGLE && fake.show == SHOW_PLAY); check("and once", up(g.x + 60, g.y + 60) == UI_NOTHING); run_ms(60); }
  fake.at = 50000; run_ms(40); check("back and forward say how far", sees("10\n") && sees("30\n")); check("30 s on", tap(H_LATER, -1, -1) == UI_SEEK && ui_from == 80000); check("10 s back", tap(H_EARLIER, -1, -1) == UI_SEEK && ui_from == 70000);
  { spot b = copy_of(H_BAR, -1); down(b.x + 60, b.y + 30); run_ms(30); move(b.x + b.w / 2, b.y + 30); run_ms(30); check("pulling the bar", up(b.x + b.w / 2, b.y + 30) == UI_SEEK && ui_from > 90000 && ui_from < 110000); }
  tap(H_TOGGLE, -1, -1); drive(1); check("the car moves: it closes and says why", !player_open && dialog.kind == D_PASSENGER && sees(T(S_FILM_STOPPED)) && !ui_passenger); does(UI_STOP); run_ms(60);
  { int s3 = started; check("a passenger may go on with it, from the same place", tap(H_PASSENGER_SURE, -1, -1) == UI_START && started == s3 + 1 && ui_passenger && player_open && ui_from > 90000 && ui_from < 110000); run_ms(100); check("and it stays open while driving", player_open && fake.film);
    check("closed, that is over", tap(H_BACK, -1, -1) == UI_STOP && (run_ms(60), !ui_passenger)); open_card("Moov first.mp4"); check("the next time it is asked again", details_open && !player_open && find_spot(H_PASSENGER, -1, -1) && !find_spot(H_PLAY_FILM, -1, -1));
    tap(H_PASSENGER, -1, -1); check("with a warning", dialog.kind == D_PASSENGER && sees(T(S_PASSENGER_TEXT))); tap_cancel(); check("no is no", !ui_passenger && !player_open && started == s3 + 1);
    tap(H_PASSENGER, -1, -1); tap(H_PASSENGER_SURE, -1, -1); check("yes is yes", ui_passenger && player_open); run_ms(60); ui_shown(0); ui_shown(1); check("leaving the app ends it", !ui_passenger); does(UI_STOP); player_open = 0; run_ms(60); dialog.kind = D_NONE; drive(0); run_ms(60);
    open_card("Moov first.mp4"); check("parked it goes on where it was, without a question", player_open && ui_from > 90000 && ui_from < 110000 && !ui_passenger); run_ms(60); does(UI_STOP); player_open = 0; run_ms(60);
    drive(1); }
  { int s1 = started; open_card("Moov last.mp4"); check("and none begins then", started == s1 && !player_open); drive(0); if (details_open) tap(H_BACK, -1, -1); run_ms(100); }
  int s2 = started; open_card("Film.mkv"); check("one for the server's transcoder", started == s2 + 1 && ui_queue[0].playable == 2 && find_spot(H_QUALITY, -1, -1));
  fake.at = 5000; fake.length = 8000; run_ms(60); tap(H_QUALITY, -1, -1); check("offers its quality", dialog.kind == D_PICK && dialog.what == P_QUALITY);
  check("another one begins the same video again, where it was", tap(H_PICKED, P_QUALITY, QUALITY_480) == UI_START && started == s2 + 2 && ui_from >= 5000 && ui_from < 5200 && str_eq(ui_queue[0].name, "Film.mkv") && player_open && kept("quality=1"));
  tap(H_QUALITY, -1, -1); check("the same one does not", tap(H_PICKED, P_QUALITY, QUALITY_480) == UI_NOTHING && started == s2 + 2);
  check("back stops it", tap(H_BACK, -1, -1) == UI_STOP); home();
}
static void music(void)
{
  open_at(2); check("Music finds the songs, wherever they are", top()->fill == FILL_MUSIC && top()->r[0].count >= 4);
  open_folder("Music", "Zoë & the Bees", "100% Honey"); int s0 = started; open_card("02 Uphill.mp3"); check("a song begins, with those around it", started == s0 + 1 && ui_count == 3 && ui_at == 1 && player_open && sees("A made-up title"));
  check("nothing is too small for a finger", large_targets() && big_back());
  tap(H_NEXT, -1, -1); check("the next", ui_at == 2 && started == s0 + 2); tap(H_PREV, -1, -1); check("the one before", ui_at == 1);
  tap(H_REPEAT, -1, -1); check("repeat", g_set.repeat == REPEAT_ALL && kept("repeat=1")); tap(H_BACK, -1, -1); run_ms(200);
  check("it plays on, small, under the list", !player_open && fake.show && find_spot(H_OPEN_PLAYER, -1, -1) && find_spot(H_NEXT, -1, -1));
  drive(1); check("music and lists stay while the car moves", sees("Uphill") && find_spot(H_CARD, -1, -1) && find_spot(H_TOGGLE, -1, -1) && !find_spot(H_SEARCH, -1, -1));
  small(); check("also in the small place", sees("A made-up title") && find_spot(H_OPEN_PLAYER, -1, -1)); full(); drive(0);
  tap(H_OPEN_PLAYER, -1, -1); check("and stops", tap(H_STOP, -1, -1) == UI_STOP); run_ms(100); home();
}
static void others(void)
{
  open_at(3); check("Calendar", top()->fill == FILL_EVENTS && !top()->error[0] && sees("Car service") && !sees("Called off"));
  open_at(4); check("Favourites", top()->fill == FILL_FAVES && sees("Documents"));
  open_at(5); check("Notifications", top()->fill == FILL_NOTICES && sees("Update available")); int n = top()->r[0].count; tap(H_DISMISS, 0, 0); did_it(); check("one can be put away", top()->r[0].count == n - 1);
  home(); tap(H_SEARCH, -1, -1); check("search is ready to type", top()->fill == FILL_SEARCH && find_spot(H_KEY, 'k', -1)); word("uphill"); tap(H_FIND, -1, -1); came();
  check("and finds, and the keys go away", top()->r[0].count == 1 && !find_spot(H_KEY, -1, -1)); drive(1); { spot *f = find_spot(H_FIELD, -1, -1); if (f) tap_at(f->x + 40, f->y + 40); } check("no typing while the car moves", !find_spot(H_KEY, -1, -1)); drive(0); home();
  /* the update */
  str_copy(update_version, sizeof update_version, "9.8.7"); update_ready = 1; run_ms(100); check("a newer version is said at home", sees("9.8.7") && find_spot(H_UPDATE_OK, -1, -1));
  tap(H_UPDATE_OK, -1, -1); run_ms(50); check("Later: gone until the next start", !sees("9.8.7") && !g_set.skip_update[0]); update_seen = 0; moving = 1; run_ms(50); check("where it comes again", sees("9.8.7"));
  tap(H_UPDATE_SKIP, -1, -1); update_seen = 0; moving = 1; run_ms(50); check("Skip this version: never again", !sees("9.8.7") && kept("skip_update=9.8.7")); str_copy(update_version, sizeof update_version, "9.8.8"); moving = 1; run_ms(50); check("but the one after it", sees("9.8.8")); update_ready = 0; moving = 1; run_ms(50);
  /* the stick */
  scroll_to(H_STICK, -1); tap(H_STICK, 0, -1); came(); check("On the USB stick is what was saved", top()->fill == FILL_STICK && sees("Service receipt.pdf"));
  home(); open_at(0); { int k = card_at("Documents"); tap(H_DETAILS, 0, k); check("a folder can be saved", details_open && find_spot(H_SAVE, -1, -1)); tap(H_SAVE, -1, -1); if (is_saving()) { check("the dialog can be hidden", dialog.kind == D_SAVE); tap(H_CLOSE, -1, -1); } did_it(); check("all of it is saved, but for one that the server refuses", did.ok && did.files > 3 && did.text[0] && sees(did.text)); tap(H_BACK, -1, -1); run_ms(100); }
  home(); scroll_to(H_STICK, -1); tap(H_STICK, 0, -1); came(); check("the folder comes first on the stick", item_at(0, 0) && item_at(0, 0)->kind == K_FOLDER && sees("Documents")); open_card("Documents"); came(); check("and can be opened", depth == 3 && top()->fill == FILL_STICK && top()->r[0].count > 1 && sees("Documents") && str_find(item_at(0, 0)->path, "usb:Documents/") == 0); open_card("Budget.xlsx"); check("what is in it has its details", details_open && !find_spot(H_SAVE, -1, -1)); tap(H_BACK, -1, -1); run_ms(100); tap(H_BACK, -1, -1); run_ms(200);
  { int s0 = started; open_card("From the stick.mp3"); check("a song from there plays", started == s0 + 1 && str_eq(ui_queue[ui_at].path, "usb:From the stick.mp3")); does(UI_STOP); run_ms(60); }
  home();
}
static void setting_page(void)
{
  tap(H_SETTINGS, -1, -1); check("Settings", settings_open && sees(getenv("CLOUD") + 7)); check("nothing is too small for a finger", large_targets()); did_it(); check("the server's version and the space", sees("Nextcloud 35.0.4"));
  { int all = 1; for (int i = 0; i < LANG_COUNT; i++) { tap(H_PICK, P_LANG, -1); tap(H_PICKED, P_LANG, i); run_ms(60); all &= g_set.lang == i && sees(T(S_SETTINGS)); } check("all eight languages, at once", all); } g_set.lang = LANG_EN; settings_save(); came();
  scroll_to(H_SET, SET_HIDDEN); tap(H_SET, SET_HIDDEN, -1); check("hidden files", g_set.hidden && kept("hidden=1")); tap(H_SET, SET_HIDDEN, -1);
  scroll_to(H_SET, SET_MUSIC); tap(H_SET, SET_MUSIC, -1); came(); check("a folder for the music is chosen by going there", choosing && find_spot(H_CHOOSE, -1, -1));
  open_card("Music"); tap(H_CHOOSE, -1, -1); run_ms(100); check("and kept", str_eq(g_set.music, "/Music") && settings_open && !choosing && kept("music=/Music")); home();
}
static void people(void)
{
  tap(H_USERS, 1, -1); check("the name at the top leads to the users", users_open && find_spot(H_ADD_USER, -1, -1)); tap(H_ADD_USER, -1, -1); until(settled, 5000); run_ms(100);
  check("another one can sign in, or not", login_state == LOGIN_NONE && g_other_count == 1 && find_spot(H_CANCEL_ADD, -1, -1));
  spot off = copy_of(H_CANCEL_ADD, -1), con = copy_of(H_CONNECT, -1);
  login_switching = 1; ui_touch(0, (int)con.x + 20, (int)con.y + 20, t0); ui_touch(1, (int)con.x + 20, (int)con.y + 20, t0); check("a touch while the users change does nothing, though the button is still seen", login_state == LOGIN_NONE && pressed.id == H_NONE); login_switching = 0; moving = 1; run_ms(60);
  tap_at(off.x + 20, off.y + 20); until(is_in, 20000); came(); check("Cancel: the first one again", login_state == LOGIN_IN && !g_other_count && top()->fill == FILL_HOME && !top()->error[0]);
  tap(H_SETTINGS, -1, -1); scroll_to(H_LOGOUT, -1); run_ms(300); tap(H_LOGOUT, -1, -1); check("signing out asks first", dialog.kind == D_LOGOUT);
  { spot y = copy_of(H_LOGOUT_SURE, -1); down(y.x + 20, y.y + 20); run_ms(40); check("a touch alone does not sign out", g_set.token[0]); up(y.x + 20, y.y + 20); }
  until(settled, 20000); run_ms(100); check("then the login is gone", login_state == LOGIN_NONE && !g_set.token[0] && !depth && kept("token=\r\n"));
}
static void places(void)                               /* where one stopped, over a new start of the app */
{
  item a, b, d; memset(&a, 0, sizeof a); str_copy(a.path, sizeof a.path, "/Books/One.mp3"); str_copy(a.name, sizeof a.name, "One.mp3"); a.kind = K_SONG; a.id = 501; a.playable = 1; b = a; str_copy(b.path, sizeof b.path, "/Films/Two.mp4"); b.kind = K_VIDEO; b.id = 502; d = a; str_copy(d.path, sizeof d.path, "/Three.pdf"); d.kind = K_DOC; d.id = 503;
  place_keep(&a, 3000, 900000); check("the very beginning is not kept", !place_of(&a)); place_keep(&a, 400000, 900000); place_keep(&b, 60000, 100000); place_keep(&d, 4, 9); check("each has its place", place_of(&a) == 400000 && place_of(&b) == 60000 && place_of(&d) == 4);
  place_keep(&b, 80000, 100000); place_keep(&d, 8, 9); check("at the end it is forgotten", !place_of(&b) && !place_of(&d)); place_keep(&b, 60000, 100000);
  item q[60]; for (int i = 0; i < 60; i++) { q[i] = a; q[i].id = 600 + (u32)i; fmt(q[i].path, sizeof q[i].path, "/Q/%d.mp3", i); } last_keep(q, 60, 50); last_at(&q[51], 77000); places_save(1);
  { char *t = 0; u32 n; t = (char *)os_load("places.txt", &n); check("no name is in that file", t && str_find(t, "One") < 0 && str_find(t, "Films") < 0); os_free(t); }
  places_load(); moving = 1; check("and after a new start they are there", place_of(&a) == 400000 && place_of(&b) == 60000);
  int at; u32 ms; int n = last_queue(ui_queue, QUEUE_MOST, &at, &ms); check("what played last, too: the song, its place and those around it", n == 40 && ui_queue[at].id == 651 && ms == 77000 && ui_queue[n - 1].id == 659 && ui_queue[at].who == cloud_who());
  home(); to_top(); run_ms(400); check("the first page offers it", find_spot(H_CONTINUE, -1, -1) && sees("One.mp3")); { int s0 = started; check("and it goes on", tap(H_CONTINUE, -1, -1) == UI_START && started == s0 + 1 && ui_from == 77000 && ui_queue[ui_at].id == 651); } run_ms(60); does(UI_STOP); player_open = 0; run_ms(60);
  char keep_[80]; str_copy(keep_, sizeof keep_, g_set.user); str_copy(g_set.user, sizeof g_set.user, "somebody"); item i; check("another user does not see it", !last_there(&i) && !place_of(&a)); str_copy(g_set.user, sizeof g_set.user, keep_);
  os_save("places.txt", "1 2 3\r\nla", 9); os_save("last.bin", "damaged", 7); places_load(); check("damaged files are nothing", !place_of(&a)); for (int k = 0; k < 500; k++) { a.id = (u32)k; fmt(a.path, sizeof a.path, "/n%d", k); place_keep(&a, 20000 + (u32)k, 900000); } check("the oldest make room", place_of(&a) == 20499); places_forget(); check("signing out forgets all", !place_of(&a) && !last_there(&i)); home();
}
static void story(void) { sign_in(); files(); pictures(); videos(); music(); places(); others(); setting_page(); people(); }

/* ---- the lock ---- */
#define PIN_A "730462"
#define PIN_B "159048"
static int nothing_leaks(void)
{
  static const u8 ONLY[] = { H_PIN, H_FORGOT, H_FULL, H_CLOSE, H_FORGOT_SURE, H_NOTHING };
  for (int i = 0; i < spot_count; i++) if (!memchr(ONLY, spots[i].id, sizeof ONLY)) { printf("      %d can be pressed\n", spots[i].id); return 0; }
  static const char *const NAMES[] = { "Documents", "Photos", "Readme", "Uphill", "Moov", "Anna", "Öberg", "made-up", "Car service", "127.0.0.1" };
  for (int i = 0; i < (int)(sizeof NAMES / sizeof *NAMES); i++) if (sees(NAMES[i])) { printf("      %s can be read\n", NAMES[i]); return 0; }
  return 1;
}
static void to_pin(int id) { home(); tap(H_SETTINGS, -1, -1); scroll_to(id, -1); run_ms(300); tap(id, -1, -1); }
static int waits(u32 secs) { u32 w = pin_wait(t0); return w > secs * 1000 - 3000 && w <= secs * 1000; }
static void leave(u32 ms) { ui_shown(0); t0 += ms; ui_shown(1); }
static void pin_new(void)
{
  until(is_in, 20000); came(); check("without a PIN there is no lock, and no padlock", !locked && !find_spot(H_LOCK, -1, -1));
  to_pin(H_PIN_SET); check("the keypad: ten digits, one back, Cancel", pad.open && spot_count == 12);
  { int ok = 1; for (int i = 0; i <= 10; i++) { spot *s = find_spot(H_PIN, i, -1); ok &= s && s->w >= 96 && s->h >= 96; } check("its keys are at least 96 px", ok); }
  { spot nine = copy_of(H_PIN, 9), del = copy_of(H_PIN, 10), seven = copy_of(H_PIN, 7), no = copy_of(H_PAD_CANCEL, -1); check("taking one back is at the bottom right, Cancel at the left", del.x == nine.x && del.y > nine.y && no.x == seven.x && no.y == del.y); }
  { spot k = copy_of(H_PIN, 7); down(k.x + 30, k.y + 30); check("a digit counts as soon as it is touched", pad.n == 1); up(k.x + 30, k.y + 30); run_ms(30); check("once", pad.n == 1); tap(H_PIN, 10, -1); check("and can be taken back", !pad.n); }
  digits(PIN_A); check("again, to be sure", pad.mode == PAD_AGAIN && sees(T(S_PIN_AGAIN))); digits(PIN_B); check("two different ones are none", pad.mode == PAD_NEW && !g_set.pin[0] && sees(T(S_PIN_DIFFERENT)));
  digits(PIN_A); digits(PIN_A); check("twice the same sets it", g_set.pin[0] && !pad.open && sees(T(S_PIN_IS_SET)) && kept("pin=1 ")); check("only its hash is kept", !kept(PIN_A));
  home(); check("a padlock at home", find_spot(H_LOCK, -1, -1) != 0);
  /* music goes on, and one is where one was */
  open_folder("Music", "Zoë & the Bees", "100% Honey"); open_card("02 Uphill.mp3"); tap(H_BACK, -1, -1); run_ms(100); int deep = depth, s0 = started; lock_now(); run_ms(60);
  check("locked: nothing of the pages is seen or can be pressed", locked && ui_locked() && nothing_leaks()); check("the music goes on", fake.show == SHOW_PAUSE && started == s0);
  small(); check("the small place says Locked, and leads to the full screen", sees(T(S_LOCKED)) && spot_count == 1 && spots[0].id == H_FULL && nothing_leaks()); full();
  drive(1); check("no keypad while the car moves", !find_spot(H_PIN, -1, -1) && sees(T(S_UNLOCK_PARKED)) && nothing_leaks()); drive(0);
  for (int i = 0; i < 40; i++) swipe((float)(20 + i * 17), (float)(80 + i * 20), (float)(700 - i * 9), (float)(900 - i * 15));
  until(answered, 20000); check("swipes lead nowhere", locked && depth == deep && nothing_leaks()); dialog.kind = D_NONE; while (pad.n) { pad_key(10); } g_set.pin_tries = 0; t0 += 900001; pin_wait(t0); moving = 1; run_ms(100);
  digits("111111"); check("a wrong one is said, and counted", locked && sees(T(S_PIN_WRONG)) && g_set.pin_tries == 1 && kept("pin_tries=1")); digits(PIN_A); check("the right one opens it, where one was", !locked && depth == deep && sees("Uphill") && !g_set.pin_tries && kept("pin_tries=0"));
  /* what was open closes */
  tap(H_DETAILS, 0, 0); check("details", details_open); lock_now(); run_ms(60); check("details and questions close", !details_open && nothing_leaks()); digits(PIN_A); check("and stay closed", !locked && !details_open);
  { spot x = copy_of(H_CARD, 0); int s1 = started; lock_now(); down(x.x + 40, x.y + 30); up(x.x + 40, x.y + 30); check("a touch on what was still on the screen does nothing", started == s1 && locked); run_ms(60); digits(PIN_A); }
  ui_video = 1; open_folder("Films", 0, 0); open_card("Moov first.mp4"); check("a video", player_open && fake.film); lock_now(); run_ms(60); check("it ends", !fake.film && !player_open && nothing_leaks()); digits(PIN_A);
  /* by itself */
  home(); g_set.pin_auto = 0; ui_shown(0); run_ms(60); check("left: locked at once", locked); ui_shown(1); run_ms(60); check("and nothing is seen when it is back", nothing_leaks()); digits(PIN_A);
  g_set.pin_auto = 1; leave(50000); run_ms(60); check("after a minute: not before", !locked); leave(61000); check("but then, before anything is drawn", locked); run_ms(60); digits(PIN_A);
  g_set.pin_auto = 2; leave(290000); run_ms(60); check("five minutes", !locked); leave(301000); check("are five", locked); run_ms(60); digits(PIN_A);
  g_set.pin_auto = 3; leave(890000); run_ms(60); check("fifteen", !locked); leave(901000); check("are fifteen", locked); run_ms(60); digits(PIN_A);
  g_set.pin_auto = 4; leave(9000000); run_ms(60); check("only at the start: never by itself", !locked);
  came(); g_set.pin_auto = 0; drive(1); leave(1000); run_ms(60); check("never by itself while the car moves", !locked && sees("Senscloud")); check("the padlock is there then", find_spot(H_LOCK, -1, -1) != 0); drive(0); check("once the car stands, it locks", locked); run_ms(60); digits(PIN_A);
  drive(1); tap(H_LOCK, -1, -1); check("the padlock locks also on the road", locked); drive(0); digits(PIN_A); check("open again", !locked);
  /* change, off */
  to_pin(H_PIN_CHANGE); check("changing asks for the old one", sees(T(S_PIN_OLD))); digits(PIN_B); check("a wrong one does not do", pad.mode == PAD_OLD_CHANGE); digits(PIN_A); digits(PIN_B); digits(PIN_B); check("changed", !pad.open && sees(T(S_PIN_IS_SET)));
  lock_now(); run_ms(60); digits(PIN_A); check("the old one is no good any more", locked); digits(PIN_B); check("the new one is", !locked);
  to_pin(H_PIN_OFF); digits(PIN_B); check("turned off", !g_set.pin[0] && !pad.open && kept("pin=\r\n")); to_pin(H_PIN_SET); digits(PIN_A); digits(PIN_A);
  /* too many wrong ones */
  lock_now(); run_ms(60); for (int i = 0; i < 4; i++) digits("000000"); check("four wrong ones: no wait yet", locked && !pin_wait(t0)); digits("000000"); check("the fifth: half a minute", waits(30) && sees("0:")); tap(H_PIN, 1, -1); check("the keys are dead then", !pad.n);
  static const u32 NEXT[5] = { 30, 60, 300, 900, 900 }; static const char *const SAY[4] = { "then one minute", "five", "fifteen", "and not more" };
  for (int i = 0; i < 4; i++) { t0 += NEXT[i] * 1000; run_ms(100); digits("000000"); check(SAY[i], waits(NEXT[i + 1])); }
  t0 += 895000; run_ms(100); check("five seconds are left when the power goes", locked && pin_wait(t0) > 0 && kept("pin_tries=9"));
}
static void pin_again(void)                            /* a new start, in the middle of the wait */
{
  check("locked from the first frame on", locked && ui_locked()); run_ms(100); check("nothing is seen", nothing_leaks()); check("the wait begins again, in full", waits(900)); tap(H_PIN, 1, -1); check("and nothing can be tried", !pad.n);
  t0 += 900000; run_ms(100); digits(PIN_A); check("then the right one opens it", !locked && !g_set.pin_tries); until(is_in, 20000); came(); check("home", sees("Senscloud") && top()->fill == FILL_HOME);
  lock_now(); run_ms(50); for (const char *s = "000000"; *s; s++) tap(H_PIN, 0, -1);
  for (int i = 0; i < 1000 && !kept("pin_tries=1") && pin_state == PIN_WORKING; i++) os_sleep(1);
  check("the try is saved before it is answered", kept("pin_tries=1") && pin_state == PIN_WORKING);
}
static void pin_damaged(void)
{
  check("a PIN that cannot be read is a lock", locked && pin_there() == PIN_DAMAGED); run_ms(100); t0 += 900001; run_ms(100); check("that says so, and shows nothing", sees(T(S_PIN_DAMAGED)) && nothing_leaks());
  static const char *const TRY[] = { PIN_A, "000000", "123456" }; for (int i = 0; i < 3; i++) { for (const char *s = TRY[i]; *s; s++) if (find_spot(H_PIN, *s - '0', -1)) tap(H_PIN, *s - '0', -1); until(answered, 20000); t0 += 900001; run_ms(60); } check("no PIN opens it", locked);
  check("Forgot PIN is there", find_spot(H_FORGOT, -1, -1) != 0);
}
static void pin_forgot(void)
{
  run_ms(100); tap(H_FORGOT, -1, -1); check("it asks first", locked && dialog.kind == D_FORGOT && sees(T(S_FORGOT_TEXT)));
  tap_cancel(); check("Cancel: as it was", locked && !dialog.kind && g_set.pin[0] && g_set.token[0]);
  tap(H_FORGOT, -1, -1); { spot y = copy_of(H_FORGOT_SURE, -1); down(y.x + 20, y.y + 20); run_ms(40); check("a touch alone does nothing", g_set.token[0] && locked); up(y.x + 20, y.y + 20); }
  until(settled, 20000); run_ms(100); check("then PIN and login are gone, and the setup comes", !locked && !g_set.pin[0] && !g_set.token[0] && !g_other_count && find_spot(H_CONNECT, -1, -1) && kept("pin=\r\n") && kept("token=\r\n"));
}

/* ---- without a server ---- */
static void offline_(void)
{
  run_ms(100); tap(H_STICK, 1, -1); came(); check("the stick from the setup, without a login", top()->fill == FILL_STICK && sees("From the stick.mp3") && sees("Notes.txt")); check("nothing there leads to the server", !find_spot(H_SEARCH, -1, -1) && !find_spot(H_USERS, -1, -1));
  open_card("Notes.txt"); check("its texts", sees("On the stick")); tap(H_BACK, -1, -1); run_ms(200); int s0 = started; open_card("From the stick.mp3"); check("and its music", started == s0 + 1); tap(H_STOP, -1, -1); run_ms(100);
  tap(H_DETAILS, 0, card_at("Notes.txt")); check("no sharing or deleting of what is there", details_open && !find_spot(H_SHARE, -1, -1) && !find_spot(H_DELETE, -1, -1) && !find_spot(H_FAVE, -1, -1)); tap(H_BACK, -1, -1); run_ms(100);
  tap(H_BACK, -1, -1); run_ms(100); check("back leads to the setup", !depth && find_spot(H_CONNECT, -1, -1));
  pin_make(PIN_A); until(answered, 20000); run_ms(60); lock_now(); run_ms(60); check("behind the PIN the stick cannot be reached either", locked && !find_spot(H_STICK, -1, -1) && nothing_leaks());
}

/* ---- the texts ---- */
static void formats(const char *s, char *out) { int n = 0; for (; *s; s++) if (*s == '%') { if (s[1] == '%') { s++; continue; } while (*s && !strchr("dusxc", *s) && n < 38) out[n++] = *s++; if (!*s) break; out[n++] = *s; } out[n] = 0; }
static const char *const IDS[] = {
#define S(id, ...) #id,
#include "../core/strings_ui.def"
#include "../core/strings_cloud.def"
#include "../core/strings_player.def"
#undef S
};
static void texts_(void)
{
  static const char *const FILM[] = { "film", "Film", "filme", "pelíc", "Pelíc" };
  int none = 0, wrong = 0, missing = 0, letters = 0, same = 0, films = 0;
  for (int id = 0; id < S_COUNT; id++) {
    char want[40], has[40]; const char *en;
    g_set.lang = LANG_EN; en = T(id); formats(en, want);
    for (int l = 0; l < LANG_COUNT; l++) {
      g_set.lang = l; const char *s = T(id);
      if (!s[0] && strcmp(IDS[id], "S_NONE")) { printf("      %s, %s: empty\n", IDS[id], LANG_NAMES[l]); none++; }
      formats(s, has); if (strcmp(want, has)) { printf("      %s, %s: \"%s\" for \"%s\"\n", IDS[id], LANG_NAMES[l], has, want); wrong++; }
      if (l && strlen(en) > 25 && !strcmp(s, en)) { printf("      %s, %s: still English\n", IDS[id], LANG_NAMES[l]); same++; }
      for (int i = 0; i < 5; i++) if (strstr(s, FILM[i])) { printf("      %s, %s: a film\n", IDS[id], LANG_NAMES[l]); films++; break; }
      for (const u8 *c = (const u8 *)s; *c; letters++) {
        u32 code = *c < 0x80 ? *c : *c < 0xE0 ? (u32)(c[0] & 31) << 6 | (c[1] & 63) : *c < 0xF0 ? (u32)(c[0] & 15) << 12 | (u32)(c[1] & 63) << 6 | (c[2] & 63) : 0;
        c += *c < 0x80 ? 1 : *c < 0xE0 ? 2 : *c < 0xF0 ? 3 : 4;
        if (code != '\n') for (int z = SMALL; z <= NORMAL; z++) if (!d_has(z, code)) { printf("      %s, %s: no letter %04X\n", IDS[id], LANG_NAMES[l], code); missing++; }
      }
    }
  }
  for (int i = 0; i < (int)(sizeof ACCENTS / sizeof *ACCENTS); i++) for (int k = 0; k < 8 && ACCENTS[i].alt[k]; k++) if (!d_has(NORMAL, ACCENTS[i].alt[k]) || !d_has(NORMAL, (u32)capital(ACCENTS[i].alt[k]))) { printf("      no key %04X\n", ACCENTS[i].alt[k]); missing++; }
  printf("      %d texts, %d letters\n", S_COUNT, letters);
  check("every text is there in every language", !none); check("with the same places for numbers and names", !wrong); check("every letter of them, and of the keys, is in the font", !missing); check("none was left in English", !same); check("a video is a video, not a film", !films);
}

/* ---- the monkeys ---- */
static int never_down(int id) { return id == H_FULL || id == H_CARD || id == H_DELETE || id == H_DELETE_SURE || id == H_LOGOUT || id == H_LOGOUT_SURE || id == H_FORGOT || id == H_FORGOT_SURE || id == H_SAVE_STOP || id == H_TILE || id == H_SET || id == H_ADD_USER || id == H_USER; }
static int always_down(int id) { return id == H_BACK || id == H_PIN || id == H_KEY || id == H_TOGGLE || id == H_NEXT || id == H_PREV || id == H_SETTINGS || id == H_STOP || id == H_LOCK || id == H_SEARCH; }
static int broken;
static void broke(const char *what, int id) { if (broken++ < 5) printf("      %s: %d\n", what, id); }
static void press_one(spot s, int hold)                /* what fixed things do on the way down they do not do again on the way up, and the other way round */
{
  float x = s.x + s.w / 2, y = s.y + s.h / 2;
  int state = opened(), deep = depth, begun = started, r = down(x, y);
  if (never_down(s.id) && pressed.id == s.id && (r || state != opened() || deep != depth || begun != started)) broke("acted before the finger was lifted", s.id);
  state = opened(); deep = depth;
  if (always_down(s.id) && pressed.id == s.id && !hold) { r = up(x, y); if (r || state != opened() || deep != depth) broke("acted twice", s.id); run_ms(30); return; }
  run_ms(hold ? 700 : 40);
  up(x, y); run_ms(40);
}
static void monkey(unsigned seed, int lock)
{
  int touches = 0, deepest = 0, locks = 0, tries = 0;
  srand(seed);
  ui_video = seed & 1; full(); until(lock ? answered : is_in, 20000); if (!lock) came();
  int deep = depth, begun = started;
  u32 end = real() + 25000;
  while ((int)(end - real()) > 0) {
    float x = (float)(rand() % 768), y = (float)(rand() % 1024); int k = rand() % 100;
    if (k < 60) {
      spot s = { 0 }; if (spot_count) s = spots[rand() % spot_count];
      if (s.id && s.id != H_LOGOUT_SURE && s.id != H_FORGOT_SURE && s.id != H_ADD_USER) press_one(s, k < 4);
    }
    else if (k < 64) { int sure = 0; for (int i = 0; i < spot_count; i++) sure |= spots[i].id == H_FORGOT_SURE || spots[i].id == H_LOGOUT_SURE || spots[i].id == H_ADD_USER; if (!sure) tap_at(x, y); }
    else if (k < 85) swipe(x, y, (float)(rand() % 768), (float)(rand() % 1024));
    else if (k < 87) small();
    else if (k < 91) full();
    else if (k < 93) { if (fake.active) fake.show = 1 + rand() % 3; }
    else if (k < 94) does(ui_touch(rand() % 3, -1000, 5000, t0));
    else if (k < 95) drive(!driving);
    else if (k < 96) { ui_shown(0); t0 += (u32)(rand() % 200000); run_ms(30); ui_shown(1); }
    else if (k < 98) os_sleep(60);                     /* lets the pages come */
    else run_ms(rand() % 400);
    if (driving && !(rand() % 6)) drive(0);
    touches++; if (depth > deepest) deepest = depth;
    if (lock) {
      if (!locked) { broke("got in", touches); break; }
      if (depth != deep || started != begun || settings_open || details_open || viewer_open || entry_open || player_open) { broke("something opened behind the lock", 0); break; }
      run_ms(20); if (!nothing_leaks()) broke("something leaks", 0);
      if (g_set.pin_tries != tries) { tries = g_set.pin_tries; locks++; }
      if (pin_wait(t0)) t0 += pin_wait(t0);            /* nobody is this patient */
    } else {
      if (!g_set.pin[0] && !locked && pin_state == PIN_IDLE && k == 99) pin_make(PIN_A);
      if (locked) {                                    /* and in again, wherever it was */
        locks++; drive(0); full(); until(answered, 5000); dialog.kind = D_NONE; moving = 1; run_ms(30); if (!nothing_leaks()) broke("something leaks", 0);
        t0 += pin_wait(t0); run_ms(30); while (pad.n) tap(H_PIN, 10, -1);
        digits(PIN_A); if (locked) { broke("the PIN does not open it", g_set.pin_tries); break; }
      }
      if (driving) { run_ms(20); static const u8 NOT[] = { H_KEY, H_PIN, H_DELETE, H_DELETE_SURE, H_PLAY_FILM, H_ZOOM_IN, H_SLIDES, H_SHARE, H_RENAME, H_SEARCH }; for (int i = 0; i < spot_count; i++) if (memchr(NOT, spots[i].id, sizeof NOT)) broke("not while the car moves", spots[i].id); }
    }
  }
  printf("      %d touches, %d frames, up to %d pages deep, %d times something played, %d %s\n", touches, frames, deepest, started, locks, lock ? "tries" : "locks");
  check("nothing broke, and no rule", !broken); if (lock) check("it tried, and never got past", locked && locks > 3); else check("it got about", deepest > 2 && started > 2 && locks > 2);
}

int main(int argc, char **argv)
{
  u32 n;
  const char *what = argc > 1 ? argv[1] : "", *more = argc > 2 ? argv[2] : "";
  host_folders(getenv("PROJECT"), getenv("DATA"));
  u8 *font = os_load("content/font.bin", &n);
  if (!draw_font(font, n) || !draw_load(find)) { printf("FAIL  the font\n"); return 1; }
  if (!strcmp(what, "texts")) { check("a font that is cut off is none", !draw_font(font, n - 1)); draw_font(font, n); texts_(); }
  else {
    settings_load();
    if (!strcmp(what, "locked")) { pin_make(PIN_A); while (pin_state == PIN_WORKING) os_sleep(20); pin_seen(); }
    cloud_start(); art_start(); ui_start(); ui_place(10, 56, 748, 856, 0);
    if (!strcmp(what, "story")) story();
    else if (!strcmp(what, "pin")) { if (!strcmp(more, "new")) pin_new(); else if (!strcmp(more, "again")) pin_again(); else if (!strcmp(more, "damaged")) pin_damaged(); else pin_forgot(); }
    else if (!strcmp(what, "offline")) offline_();
    else monkey((unsigned)atoi(more), !strcmp(what, "locked"));
  }
  printf("%s\n", fails ? "FAILED" : "all ok"); fflush(stdout); _Exit(fails != 0);
}
