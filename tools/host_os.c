/* host_os.c - core/os.h on a Mac, for tools/preview.py and the tests. The app's files are in the folder told to host_folders, the USB stick is $STICK. */
#include "../core/os.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t locks[LOCKS] = { [0 ... LOCKS - 1] = PTHREAD_MUTEX_INITIALIZER };
static const char *root, *data;
void host_folders(const char *project, const char *d) { root = strdup(project); data = strdup(d); signal(SIGPIPE, SIG_IGN); }
u32 os_ticks(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u32)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
void os_sleep(u32 ms) { usleep(ms * 1000); }
void *os_alloc(size_t n) { return calloc(1, n); }
void os_free(void *p) { free(p); }
void os_log(const char *f, ...) { char t[1000]; va_list ap; va_start(ap, f); fmt_v(t, sizeof t, f, ap); va_end(ap); fprintf(stderr, "%s\n", t); }
typedef struct { void (*fn)(void *); void *arg; } job;
static void *run(void *p) { job j = *(job *)p; free(p); j.fn(j.arg); return 0; }
void os_thread(const char *name, void (*fn)(void *), void *arg) { pthread_t t; job *j = malloc(sizeof *j); (void)name; j->fn = fn; j->arg = arg; pthread_create(&t, 0, run, j); pthread_detach(t); }
void os_thread_deep(const char *name, void (*fn)(void *), void *arg) { pthread_t t; pthread_attr_t a; job *j = malloc(sizeof *j); (void)name; j->fn = fn; j->arg = arg; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 8 << 20); pthread_create(&t, &a, run, j); pthread_attr_destroy(&a); pthread_detach(t); }
void os_stack(void) { }
void os_lock(int l) { pthread_mutex_lock(&locks[l]); }
void os_unlock(int l) { pthread_mutex_unlock(&locks[l]); }
void os_random(u8 *p, u32 n) { arc4random_buf(p, n); }
void os_date(u32 *days, u32 *secs) { time_t t = time(0); *days = (u32)(t / 86400 + 719528); *secs = (u32)(t % 86400); }
int os_offset(void) { time_t t = time(0); struct tm l; localtime_r(&t, &l); return (int)(l.tm_gmtoff / 60); }
static void where(char *to, size_t cap, const char *name) { snprintf(to, cap, "%s/%s", strncmp(name, "content/", 8) ? data : root, name); }
u8 *os_load(const char *name, u32 *n)
{
  char p[1000];
  where(p, sizeof p, name);
  FILE *f = fopen(p, "rb");
  *n = 0;
  if (!f) return 0;
  fseek(f, 0, SEEK_END);
  long size = ftell(f);
  rewind(f);
  u8 *b = calloc(1, (size_t)size + 1);
  *n = (u32)fread(b, 1, (size_t)size, f);
  fclose(f);
  return b;
}
int os_save(const char *name, const void *b, u32 n)    /* beside it and then in its place, as src/os.c */
{
  char p[1000], fresh[1010];
  where(p, sizeof p, name);
  snprintf(fresh, sizeof fresh, "%s.new", p);
  FILE *f = fopen(fresh, "wb");
  if (!f) return 0;
  int ok = fwrite(b, 1, n, f) == n;
  return !fclose(f) && ok && !rename(fresh, p);
}

struct os_file { int f, writes; char last[1200], part[1210]; };
static int stick(char *to, size_t cap) { const char *s = getenv("STICK"); struct stat t; if (!s || stat(s, &t)) return 0; snprintf(to, cap, "%s/Senscloud", s); return 1; }
int os_stick(void) { char p[1000]; return stick(p, sizeof p); }
static int below(char *to, size_t cap, const char *name, int safe, int make)
{
  if (!stick(to, cap)) return 0;
  while (*name) {
    char part[400]; int k = (int)strcspn(name, "/");
    if (!k || k >= (int)sizeof part) return 0;
    memcpy(part, name, (size_t)k); part[k] = 0;
    if (!safe && (!strcmp(part, ".") || !strcmp(part, ".."))) return 0;
    if (safe) { for (char *c = part; *c; c++) if ((u8)*c < 32 || strchr("<>:\"\\|?*", *c)) *c = '_'; if (part[0] == '.') part[0] = '_'; }
    if (make) mkdir(to, 0755);
    if (strlen(to) + (size_t)k > 700) return 0;
    strcat(to, "/"); strcat(to, part);
    name += k; if (*name) name++;
  }
  return 1;
}
u32 os_stick_room(void) { const char *r = getenv("STICK_KB"); return os_stick() ? r ? (u32)atoi(r) : 100u << 20 : 0; }      /* as if the stick had 100 GB */
int os_stick_there(const char *name, os_entry *e)
{
  char p[1000]; struct stat t;
  if (!below(p, sizeof p, name, 1, 0) || stat(p, &t)) return 0;
  memset(e, 0, sizeof *e); e->folder = S_ISDIR(t.st_mode); e->bytes = t.st_size >> 32 ? 0xFFFFFFFFu : (u32)t.st_size; e->time = (u32)t.st_mtime;
  return 1;
}
os_file *os_stick_create(const char *name, u32 kb)
{
  char p[1000], end[200] = "";
  struct stat t;
  if (kb + 256 > os_stick_room() || !below(p, sizeof p, name, 1, 1)) return 0;
  char *first = strrchr(p, '/') + 1, *dot = strrchr(first, '.');
  if (dot && dot > first) { str_copy(end, sizeof end, dot); *dot = 0; }
  os_file *f = calloc(1, sizeof *f);
  for (int k = 1; k < 1000; k++) { if (k == 1) snprintf(f->last, sizeof f->last, "%s%s", p, end); else snprintf(f->last, sizeof f->last, "%s (%d)%s", p, k, end); if (stat(f->last, &t)) break; }
  snprintf(f->part, sizeof f->part, "%s.part", f->last);
  f->writes = 1;
  if ((f->f = open(f->part, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0) { free(f); return 0; }
  return f;
}
int os_stick_write(os_file *f, const u8 *p, u32 n) { return write(f->f, p, n) == (ssize_t)n; }
int os_stick_close(os_file *f, int keep)
{
  int ok = !close(f->f);
  if (f->writes) { if (keep && ok) ok = !rename(f->part, f->last); if (!keep || !ok) unlink(f->part); }
  free(f);
  return ok;
}
int os_stick_list(const char *sub, os_entry *to, int most)
{
  char folder[1000], p[1300];
  struct dirent **all;
  struct stat t;
  int n = 0;
  if (!os_stick()) return -1;
  if (!below(folder, sizeof folder, sub, 0, 0)) return 0;
  int count = scandir(folder, &all, 0, alphasort);
  for (int turn = 1; turn >= 0; turn--) for (int i = 0; i < count; i++) {      /* folders first */
    const char *name = all[i]->d_name;
    size_t k = strlen(name);
    snprintf(p, sizeof p, "%s/%s", folder, name);
    if (n < most && name[0] != '.' && k < sizeof to[n].name && !(k > 5 && !strcmp(name + k - 5, ".part")) && !stat(p, &t) && (turn ? S_ISDIR(t.st_mode) : S_ISREG(t.st_mode))) {
      memset(&to[n], 0, sizeof to[n]);
      str_copy(to[n].name, sizeof to[n].name, name); to[n].bytes = t.st_size >> 32 ? 0xFFFFFFFFu : (u32)t.st_size; to[n].time = (u32)t.st_mtime; if ((to[n].folder = turn)) to[n].bytes = 0; n++;
    }
    if (!turn) free(all[i]);
  }
  if (count >= 0) free(all);
  return n;
}
os_file *os_stick_open(const char *name)
{
  char folder[1000];
  if (!below(folder, sizeof folder, name, 0, 0)) return 0;
  os_file *f = calloc(1, sizeof *f);
  str_copy(f->last, sizeof f->last, folder);
  if ((f->f = open(f->last, O_RDONLY)) < 0) { free(f); return 0; }
  return f;
}
int os_stick_read(os_file *f, u32 at, u8 *p, u32 n) { return (int)pread(f->f, p, n, at); }

int os_connect(const char *host, int port, const char *url, const volatile int *stop, char *why, int cap)
{
  struct addrinfo want = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM }, *a;
  char p[8];
  (void)url; (void)stop;
  snprintf(p, sizeof p, "%d", port);
  if (getaddrinfo(host, p, &want, &a)) { str_copy(why, cap, "The server's name is not known."); return -1; }
  int s = socket(AF_INET, SOCK_STREAM, 0), e = connect(s, a->ai_addr, a->ai_addrlen);
  freeaddrinfo(a);
  if (e) { close(s); str_copy(why, cap, "The server cannot be reached."); return -1; }
  return s;
}
int os_send(int s, const u8 *p, u32 n) { while (n) { ssize_t r = send(s, p, n, 0); if (r <= 0) return -1; p += r; n -= (u32)r; } return 0; }
int os_recv(int s, u8 *p, u32 n, u32 ms)
{
  struct pollfd f = { s, POLLIN, 0 };
  int r = poll(&f, 1, (int)ms);
  if (r == 0) return -2;
  if (r < 0) return errno == EINTR ? -2 : -1;
  ssize_t k = recv(s, p, n, 0);
  return k < 0 ? -1 : (int)k;
}
void os_close(int s) { close(s); }
