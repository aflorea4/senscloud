/* os.c - core/os.h on the unit: memory, threads, files, and the way to the internet.
 *
 * The unit lets no app online by itself. When the user connects to a server: a rule in its firewall for exactly the port needed (firewall.c), and
 * the server's address registered with its network framework (permit.cpp), given back when there has been no connection for a while.
 * What the connection itself needs was found out by aaayd (Android Auto+, Homebrew): a socket that is bound to nothing. */
#include "unit.h"
#include "../core/os.h"
#include "../core/audio.h"
#include "../core/cloud.h"

extern wchar_t g_base[260];

u32 os_ticks(void) { return GetTickCount(); }
void os_sleep(u32 ms) { Sleep(ms); }
void *os_alloc(size_t n) { return ihu_alloc(n); }
void os_free(void *p) { ihu_free(p); }
void os_log(const char *f, ...)
{
  char t[600];
  va_list ap;
  va_start(ap, f);
  fmt_v(t, sizeof t, f, ap);
  va_end(ap);
  LOG("%s", t);
}
static lock locks[LOCKS];
void os_start(void) { for (int i = 0; i < LOCKS; i++) lock_init(&locks[i]); }
void os_lock(int l) { lock_in(&locks[l]); }
void os_unlock(int l) { lock_out(&locks[l]); }

typedef struct { void (*fn)(void *); void *arg; } job;
static DWORD run(void *p)
{
  job j = *(job *)p;
  ihu_free(p);
  touch_stack(20);                                     /* BearSSL's arithmetic has large frames */
  j.fn(j.arg);
  return 0;
}
void os_thread(const char *name, void (*fn)(void *), void *arg)
{
  job *j = ihu_alloc(sizeof *j);
  if (!j) return;
  j->fn = fn; j->arg = arg;
  thread_start(name, run, j, 256 * 1024, 251);
}
void os_thread_deep(const char *name, void (*fn)(void *), void *arg)
{
  job *j = ihu_alloc(sizeof *j);
  if (!j) return;
  j->fn = fn; j->arg = arg;
  thread_start(name, run, j, 1024 * 1024, 251);        /* only what is used of it takes memory */
}
void os_stack(void) { touch_stack(20); }

void os_random(u8 *p, u32 n)
{
  static u32 more;
  if (CeGenRandom(n, p)) return;
  LOGE("[os] the unit has no random numbers to give");
  for (u32 i = 0; i < n; i++) { more = more * 1103515245u + GetTickCount() + 12345; p[i] = (u8)(more >> 16); }
}
void os_date(u32 *days, u32 *secs)
{
  WORD t[8] = { 0 };
  GetSystemTime(t);                                    /* year, month, day of the week, day, hour, minute, second */
  u32 y = t[0], m = t[1], d = t[3];
  if (m <= 2) { y--; m += 12; }
  *days = 365 * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + d - 1 + 60;      /* as days since the year 0 */
  *secs = t[4] * 3600u + t[5] * 60u + t[6];
}

int os_offset(void)                                    /* the unit's own two clocks tell it: summer time is in it too */
{
  WORD a[8] = { 0 }, b[8] = { 0 };
  GetSystemTime(a); GetLocalTime(b);
  int d = ((int)b[4] - a[4]) * 3600 + ((int)b[5] - a[5]) * 60 + (int)b[6] - a[6];
  if (b[3] != a[3]) d += b[3] == a[3] + 1 || (b[3] == 1 && a[3] > 27) ? 86400 : -86400;
  return (d + 86400 * 2 + 30) / 60 - 2880;             /* to the nearest minute: a second may have gone by between the two */
}

static void place_of(wchar_t *w, const char *name)
{
  wchar_t n[80];
  int i = 0;
  for (; name[i] && i < 79; i++) n[i] = name[i] == '/' ? L'\\' : (wchar_t)name[i];
  n[i] = 0;
  if (!str_find(name, "content/")) wsprintfW(w, L"%sapp\\%s", g_base, n); else wsprintfW(w, L"%s%s", g_data, n);
}
u8 *os_load(const char *name, u32 *n)
{
  wchar_t w[360];
  DWORD size = 0;
  place_of(w, name);
  u8 *p = ihu_read_file(w, &size);
  *n = p ? size : 0;
  return p;
}
int os_save(const char *name, const void *p, u32 n)    /* first beside it, so that a car that is switched off does not leave half a file */
{
  wchar_t w[360], fresh[370];
  DWORD put = 0;
  place_of(w, name);
  wsprintfW(fresh, L"%s.new", w);
  HANDLE f = CreateFileW(fresh, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
  if (f == INVALID_HANDLE_VALUE) return 0;
  int ok = WriteFile(f, p, n, &put, 0) && put == n;
  FlushFileBuffers(f);
  CloseHandle(f);
  if (!ok) return 0;
  DeleteFileW(w);                                      /* MoveFileW does not replace. Between the two only the .new one is there: settings_load knows of it */
  return MoveFileW(fresh, w) != 0;
}

/* ---- the USB stick: \UH*, the first there is ---- */
struct os_file { HANDLE f; u32 at; int writes; wchar_t last[330], part[336]; };
static int to_16(wchar_t *w, int cap, const char *s)   /* UTF-8, damaged letters left out */
{
  int n = 0;
  for (const u8 *p = (const u8 *)s; *p; ) {
    u32 c = *p++, more = c < 0x80 ? 0 : c >> 5 == 6 ? 1 : c >> 4 == 14 ? 2 : c >> 3 == 30 ? 3 : 9;
    if (more == 9) continue;
    if (more) c &= 0x3Fu >> more;
    for (; more && (*p & 0xC0) == 0x80; more--) c = c << 6 | (*p++ & 0x3F);
    if (more) continue;
    if (n + 2 >= cap) break;
    if (c >= 0x10000) { w[n++] = (wchar_t)(0xD800 + ((c - 0x10000) >> 10)); c = 0xDC00 + ((c - 0x10000) & 0x3FF); }
    w[n++] = (wchar_t)c;
  }
  w[n] = 0;
  return n;
}
static int to_8(char *s, int cap, const wchar_t *w)    /* 0: it does not fit */
{
  int n = 0;
  for (; *w; w++) {
    u32 c = *w;
    if (c >> 10 == 0x36 && w[1] >> 10 == 0x37) { c = 0x10000 + ((c & 0x3FF) << 10) + (w[1] & 0x3FF); w++; }
    int k = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    if (n + k >= cap) return 0;
    if (k == 1) s[n++] = (char)c;
    else { s[n++] = (char)((k == 2 ? 0xC0 : k == 3 ? 0xE0 : 0xF0) | c >> 6 * (k - 1)); while (--k) s[n++] = (char)(0x80 | (c >> 6 * (k - 1) & 0x3F)); }
  }
  s[n] = 0;
  return 1;
}
static int stick(wchar_t *w)                           /* its folder of ours, "\\UHP1\\Senscloud"; w: 300 */
{
  WIN32_FIND_DATAW s;
  int any = 0;
  HANDLE h = FindFirstFileW(L"\\UH*", &s);
  if (h == INVALID_HANDLE_VALUE) return 0;
  do if (s.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { wsprintfW(w, L"\\%s\\" APP_FOLDER, s.cFileName); any = 1; } while (!any && FindNextFileW(h, &s));
  FindClose(h);
  return any;
}
int os_stick(void) { wchar_t w[300]; return stick(w); }
static void safe(wchar_t *w)                           /* what FAT and a PC accept: none of these signs, no dot at either end, no name of a device */
{
  static const char *const DEVICES[] = { "CON", "PRN", "AUX", "NUL", "COM", "LPT" };
  int n = 0, i;
  for (; w[n]; n++) if (w[n] < 32 || w[n] == 127 || w[n] == '<' || w[n] == '>' || w[n] == ':' || w[n] == '"' || w[n] == '/' || w[n] == '\\' || w[n] == '|' || w[n] == '?' || w[n] == '*') w[n] = '_';
  while (n && (w[n - 1] == '.' || w[n - 1] == ' ')) w[--n] = 0;
  if (w[0] == '.' || w[0] == ' ') w[0] = '_';
  if (!n) { w[0] = '_'; w[1] = 0; }
  for (int k = 0; k < 6; k++) {
    for (i = 0; i < 3 && (w[i] & ~32) == DEVICES[k][i]; i++) {}
    if (i < 3) continue;
    if (k >= 4) { if (w[3] >= '0' && w[3] <= '9') i++; else continue; }
    if (!w[i] || w[i] == '.') w[0] = '_';
  }
}
enum { AS_IT_IS, SAFE, SAFE_MADE };
static int below(wchar_t *to, const char *name, int how)      /* "a/b.jpg" in our folder; to: 330. SAFE: as os_stick_create names it, SAFE_MADE: and the folders above it are made */
{
  wchar_t w[204];
  char part[400];
  if (!stick(to)) return 0;
  for (;;) {
    int k = 0, n = ihu_wcslen(to);
    while (name[k] && name[k] != '/') k++;
    if (!k || k >= (int)sizeof part) return 0;
    memcpy(part, name, (size_t)k); part[k] = 0;
    if (how == AS_IT_IS && (str_eq(part, ".") || str_eq(part, "..") || str_find(part, "\\") >= 0)) return 0;
    if (how == SAFE_MADE) CreateDirectoryW(to, 0);
    to_16(w, how == AS_IT_IS ? 200 : 120, part);
    if (how != AS_IT_IS) safe(w);
    if (n + ihu_wcslen(w) > 240) return 0;             /* Windows ends at 260 */
    wsprintfW(to + n, L"\\%s", w);
    name += k;
    if (!*name) return 1;
    name++;
  }
}
u32 os_stick_room(void)
{
  wchar_t w[300];
  u64 room = 0, all = 0, free_all = 0;
  int root = 1;                                        /* the stick itself: our folder may not be there yet */
  if (!stick(w)) return 0;
  while (w[root] && w[root] != '\\') root++;
  w[root] = 0;
  if (!GetDiskFreeSpaceExW(w, &room, &all, &free_all)) return 0;
  return room >> 42 ? 0xFFFFFFFFu : (u32)(room >> 10);
}
static void entry_of(os_entry *e, const WIN32_FIND_DATAW *s)
{
  e->folder = (s->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
  e->bytes = e->folder ? 0 : s->nFileSizeHigh ? 0xFFFFFFFFu : s->nFileSizeLow;
  u64 t = divide_64((u64)s->ftLastWriteTime.hi << 32 | s->ftLastWriteTime.lo, 10000000);
  e->time = t > 11644473600ull ? (u32)(t - 11644473600ull) : 0;
}
int os_stick_there(const char *name, os_entry *e)
{
  wchar_t w[330];
  WIN32_FIND_DATAW s;
  if (!below(w, name, SAFE)) return 0;
  HANDLE h = FindFirstFileW(w, &s);
  if (h == INVALID_HANDLE_VALUE) return 0;
  FindClose(h);
  memset(e, 0, sizeof *e);
  entry_of(e, &s);
  return 1;
}
os_file *os_stick_create(const char *name, u32 kb)
{
  wchar_t w[330], end[16];
  if (!os_stick()) return 0;
  u32 room = os_stick_room();                          /* before a folder is made */
  if (room < 256 || room - 256 < kb) { LOG("[stick] %u kB are wanted, %u kB are free", kb, room); return 0; }
  os_file *f = ihu_alloc(sizeof *f);
  if (!f) return 0;
  if (!below(w, name, SAFE_MADE)) { LOG("[stick] a name is too long"); ihu_free(f); return 0; }
  int n = ihu_wcslen(w), dot = n, first = n;
  while (w[first - 1] != '\\') first--;
  while (dot > first && w[dot] != '.') dot--;
  if (dot <= first || n - dot > 12) dot = n;
  memcpy(end, w + dot, (size_t)(n - dot + 1) * 2);
  w[dot] = 0;
  for (int k = 1; k < 1000; k++) {
    if (k == 1) wsprintfW(f->last, L"%s%s", w, end); else wsprintfW(f->last, L"%s (%d)%s", w, k, end);
    if (!ihu_file_exists(f->last)) break;
  }
  wsprintfW(f->part, L"%s.part", f->last);
  f->f = ihu_file_exists(f->last) ? INVALID_HANDLE_VALUE : CreateFileW(f->part, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
  f->writes = 1;
  if (f->f == INVALID_HANDLE_VALUE) { LOGE("[stick] a file cannot be made: %u", GetLastError()); ihu_free(f); return 0; }
  return f;
}
int os_stick_write(os_file *f, const u8 *p, u32 n) { DWORD put = 0; return WriteFile(f->f, p, n, &put, 0) && put == n; }
int os_stick_close(os_file *f, int keep)
{
  int ok = 1;
  if (f->writes && keep) ok = FlushFileBuffers(f->f) != 0;
  if (!CloseHandle(f->f) && f->writes) ok = 0;
  if (f->writes) { if (keep && ok) ok = MoveFileW(f->part, f->last) != 0; if (!keep || !ok) DeleteFileW(f->part); }
  ihu_free(f);
  return ok;
}
static int same_end(const wchar_t *w, const char *end) { int n = ihu_wcslen(w), k = (int)strlen(end); if (n < k) return 0; for (int i = 0; i < k; i++) if (w[n - k + i] != (wchar_t)end[i]) return 0; return 1; }
static int before(const char *a, const char *b)
{
  for (;; a++, b++) { int x = *(const u8 *)a, y = *(const u8 *)b; if (x >= 'A' && x <= 'Z') x |= 32; if (y >= 'A' && y <= 'Z') y |= 32; if (x != y || !x) return x < y; }
}
static int comes(const os_entry *a, const os_entry *b) { return a->folder != b->folder ? a->folder : before(a->name, b->name); }
int os_stick_list(const char *folder, os_entry *to, int most)
{
  wchar_t w[340];
  WIN32_FIND_DATAW s;
  int n = 0;
  if (!stick(w)) return -1;
  if (folder[0] && !below(w, folder, AS_IT_IS)) return 0;
  wsprintfW(w + ihu_wcslen(w), L"\\*");
  HANDLE h = FindFirstFileW(w, &s);
  if (h == INVALID_HANDLE_VALUE) return 0;
  do {
    os_entry e;
    memset(&e, 0, sizeof e);
    if (s.cFileName[0] == '.' || same_end(s.cFileName, ".part") || !to_8(e.name, sizeof e.name, s.cFileName)) continue;
    entry_of(&e, &s);
    int at = n;
    while (at > 0 && comes(&e, &to[at - 1])) at--;
    if (at >= most) continue;
    for (int i = n < most ? n : most - 1; i > at; i--) to[i] = to[i - 1];
    to[at] = e;
    if (n < most) n++;
  } while (FindNextFileW(h, &s));
  FindClose(h);
  return n;
}
os_file *os_stick_open(const char *name)
{
  os_file *f = ihu_alloc(sizeof *f);
  if (!f) return 0;
  if (!below(f->last, name, AS_IT_IS)) { ihu_free(f); return 0; }
  f->f = CreateFileW(f->last, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
  if (f->f == INVALID_HANDLE_VALUE) { ihu_free(f); return 0; }
  return f;
}
int os_stick_read(os_file *f, u32 at, u8 *p, u32 n)
{
  DWORD got = 0;
  LONG high = 0;
  if (at != f->at || !at) { if (SetFilePointer(f->f, (LONG)at, &high, FILE_BEGIN) == 0xFFFFFFFFu && at != 0xFFFFFFFFu) return -1; f->at = at; }
  if (!ReadFile(f->f, p, n, &got, 0)) return -1;
  f->at += got;
  return (int)got;
}

/* ---- the network ---- */
#define NONE 0xFFFFFFFFu
#define FIONBIO 0x8004667Eu
typedef struct { u32 count, s[64]; } set;
typedef struct { WORD family, port; u32 ip; u32 zero[2]; } address;
typedef struct { char *name, **aliases; short type, length; char **list; } host_entry;
static struct {
  int ok;
  int (*startup)(WORD, void *), (*error)(void);
  u32 (*socket)(int, int, int);
  int (*connect)(u32, const void *, int), (*send)(u32, const void *, int, int), (*recv)(u32, void *, int, int), (*close)(u32);
  int (*select)(int, set *, set *, set *, const long *), (*ioctl)(u32, long, u32 *), (*get_option)(u32, int, int, void *, int *);
  host_entry *(*lookup)(const char *);
} n;
static int load(void)
{
  static u8 data[1024];
  static volatile int state;
  int none = 0;
  if (!__atomic_compare_exchange_n(&state, &none, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) { while (state != 2) Sleep(20); return n.ok; }
  HANDLE w = dll_load("ws2.dll");
  n.startup = dll_function(w, "WSAStartup"); n.error = dll_function(w, "WSAGetLastError"); n.socket = dll_function(w, "socket"); n.connect = dll_function(w, "connect");
  n.send = dll_function(w, "send"); n.recv = dll_function(w, "recv"); n.close = dll_function(w, "closesocket"); n.select = dll_function(w, "select");
  n.ioctl = dll_function(w, "ioctlsocket"); n.get_option = dll_function(w, "getsockopt"); n.lookup = dll_function(w, "gethostbyname");
  if (n.startup && n.error && n.socket && n.connect && n.send && n.recv && n.close && n.select && n.ioctl && n.get_option && n.lookup) {
    int e = n.startup(0x0202, data);
    LOG("[net] the network is ready: %d (0 is good)", e);
    n.ok = !e;
  }
  __atomic_store_n(&state, 2, __ATOMIC_RELEASE);
  return n.ok;
}
static int words(int e)                                /* a text's id */
{
  return e == 10013 ? N_BLOCKED : e == 10060 || e == -2 ? N_TIMEOUT : e == 10061 ? N_REFUSED : e == 10050 || e == 10051 || e == 10065 ? N_OFFLINE : e == 11001 || e == 11002 || e == 11004 ? N_NO_NAME : N_FAILED;
}

static int number_address(const char *t, u32 *ip)      /* "1.2.3.4", in the order of the network */
{
  u32 out = 0;
  for (int i = 0; i < 4; i++) {
    u32 v = 0; int d = 0;
    for (; *t >= '0' && *t <= '9' && d < 4; t++, d++) v = v * 10 + (u32)(*t - '0');
    if (!d || d > 3 || v > 255 || *t != (i < 3 ? '.' : 0)) return 0;
    if (i < 3) t++;
    out |= v << 8 * i;
  }
  *ip = out;
  return 1;
}
/* a name is looked up on a thread of its own: without a connection the unit may take minutes over it. Whoever is last frees the memory */
typedef struct { char host[128]; u32 ip[6]; int count, e; volatile int left; } lookup;
static void look(void *p)
{
  lookup *l = p;
  host_entry *h = n.lookup(l->host);
  if (!h || h->length != 4 || !h->list) { l->e = n.error(); if (!l->e) l->e = 11001; }
  else while (l->count < 6 && h->list[l->count]) { memcpy(&l->ip[l->count], h->list[l->count], 4); l->count++; }
  if (__atomic_add_fetch(&l->left, 1, __ATOMIC_ACQ_REL) == 2) ihu_free(l);
}
static int find(const char *host, u32 *ip, const volatile int *stop, int *e)
{
  int count = 0;
  *e = -2;
  if (number_address(host, ip)) return 1;
  lookup *l = ihu_alloc(sizeof *l);
  if (!l) return 0;
  str_copy(l->host, sizeof l->host, host);
  os_thread("name", look, l);
  for (u32 t = GetTickCount(); GetTickCount() - t < 15000 && !(stop && *stop); Sleep(20))
    if (__atomic_load_n(&l->left, __ATOMIC_ACQUIRE)) { count = l->count; *e = l->e; memcpy(ip, l->ip, sizeof l->ip); break; }
  if (__atomic_add_fetch(&l->left, 1, __ATOMIC_ACQ_REL) == 2) ihu_free(l);
  return count;
}

/* ---- leave to go there ---- */
static volatile int users;
static volatile u32 quiet;
static char leave_for[180];
static lock leave_lock;
static void ask_leave(const char *url, int port)
{
  lock_in(&leave_lock);
  firewall_permit(17, 53);                             /* names */
  firewall_permit(6, port);
  if (!str_eq(leave_for, url)) { if (permit_ask(url)) str_copy(leave_for, sizeof leave_for, url); }      /* refused: tried all the same, the firewall's rule may be enough */
  lock_out(&leave_lock);
}
void net_start(void) { lock_init(&leave_lock); }
static void leave_later(void *unused)                  /* the framework serves one at a time: it is not kept while nothing uses it */
{
  (void)unused;
  for (;;) {
    Sleep(1000);
    if (users || !leave_for[0] || GetTickCount() - quiet < 8000) continue;
    lock_in(&leave_lock);
    if (!users && leave_for[0]) { permit_ask(""); leave_for[0] = 0; }
    lock_out(&leave_lock);
  }
}

static int wait_for(u32 s, int write, u32 ms)          /* 1 ready, 0 nothing yet, -1 broken */
{
  set a = { 1, { s } }, bad = { 1, { s } };
  long t[2] = { (long)(ms / 1000), (long)(ms % 1000 * 1000) };
  int r = n.select(0, write ? 0 : &a, write ? &a : 0, &bad, t);
  if (r <= 0) return r;
  return a.count ? 1 : -1;
}
int os_connect(const char *host, int port, const char *url, const volatile int *stop, char *why, int cap)
{
  static volatile int once;
  u32 ip[6];
  int e = 0;
  if (!load()) { str_copy(why, cap, T(N_NO_NETWORK)); return -1; }
  if (!__atomic_exchange_n(&once, 1, __ATOMIC_ACQ_REL)) os_thread("leave", leave_later, 0);
  __atomic_add_fetch(&users, 1, __ATOMIC_ACQ_REL);
  ask_leave(url, port);
  int count = find(host, ip, stop, &e);
  for (int i = 0; i < count && !(stop && *stop); i++) {
    address a = { 2, (WORD)((port & 255) << 8 | port >> 8), ip[i], { 0, 0 } };
    u32 s = n.socket(2, 1, 6), on = 1, off = 0;
    if (s == NONE) { e = n.error(); continue; }
    n.ioctl(s, (long)FIONBIO, &on);
    e = n.connect(s, &a, sizeof a) ? n.error() : 0;
    if (e == 10035) {
      int r = 0;
      for (u32 t = GetTickCount(); !r && GetTickCount() - t < 12000 && !(stop && *stop); ) r = wait_for(s, 1, 200);
      e = r > 0 ? 0 : -2;
      if (r < 0) { int size = sizeof e; if (n.get_option(s, 0xFFFF, 0x1007, &e, &size) || !e) e = 10061; }
    }
    if (!e) { n.ioctl(s, (long)FIONBIO, &off); LOG("[net] connected, port %d", port); return (int)s; }
    n.close(s);
    LOG("[net] address %d of %d: error %d", i + 1, count, e);
  }
  if (!count) LOG("[net] the name is not found: error %d", e);
  quiet = GetTickCount();
  __atomic_sub_fetch(&users, 1, __ATOMIC_ACQ_REL);
  str_copy(why, cap, T(words(e)));
  return -1;
}
int os_send(int s, const u8 *p, u32 left)
{
  while (left) { int r = n.send((u32)s, p, (int)(left > 16384 ? 16384 : left), 0); if (r <= 0) return -1; p += r; left -= (u32)r; }
  return 0;
}
int os_recv(int s, u8 *p, u32 most, u32 ms)
{
  int r = wait_for((u32)s, 0, ms);
  if (!r) return -2;
  if (r < 0) return -1;
  r = n.recv((u32)s, p, (int)most, 0);
  return r < 0 ? -1 : r;
}
void os_close(int s) { n.close((u32)s); quiet = GetTickCount(); __atomic_sub_fetch(&users, 1, __ATOMIC_ACQ_REL); }
