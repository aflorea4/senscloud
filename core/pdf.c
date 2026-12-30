/* pdf.c - see pdf.h. MuPDF does the drawing; it is compiled with tools/mupdf.py's flags, as this file is. */
#include "pdf.h"
#include "art.h"
#include "http.h"
#include "text.h"
#include <setjmp.h>
#include "mupdf/fitz.h"

#define BLOCK (128u << 10)                             /* the file comes in such pieces, and the last ones used are kept */
#define BLOCKS 28
#define RUN 4                                          /* that many at once when it is read on and on */
#define MOST (22u << 20)                               /* bytes for one document with all that MuPDF makes of it: the app has some 40 MB. A page that needs more is not shown */
#define SIDE 1024                                      /* a whole page is drawn this large */

typedef struct mem { struct mem *prev, *next; size_t n; size_t pad; } mem;      /* before each piece of memory that MuPDF has: it is counted, and none is lost if MuPDF gives up. 16 bytes on the unit */
typedef struct {
  item of;
  int gen, lost, page_no;                              /* lost: a text's id, why the file cannot be read on */
  size_t full;                                         /* not 0: there was not enough memory for so much, and it was not had later either */
  volatile int stop;
  mem *all;
  size_t used;
  jmp_buf out;
  http *h;
  os_file *stick;
  u32 size, last, run;
  struct { u32 at, n, used; u8 *p; } block[BLOCKS];    /* at: which one + 1 */
  u32 clock;
  fz_context *ctx;
  fz_document *pdf;
  fz_page *page;
  fz_cookie cookie;
  char path[1500], head[900];
} doc;
static doc *here;                                      /* the reader's; there is never a second reader at work */
static doc *current;                                   /* with these LOCK_ART */
static volatile int reading;
static struct { int gen, state, pages, why; } st;

/* ---- memory ---- */
static void *mem_new(void *u, size_t n)
{
  doc *d = u;
  if (n > MOST || d->used + n > MOST) { d->full = n; return 0; }
  mem *m = os_alloc(sizeof *m + n);
  if (!m) { d->full = n; return 0; }
  if (n >= d->full) d->full = 0;                       /* MuPDF has thrown something away and asked again */
  m->n = n; m->next = d->all; m->prev = 0;
  if (d->all) d->all->prev = m;
  d->all = m; d->used += n;
  return m + 1;
}
static void mem_free(void *u, void *p)
{
  doc *d = u;
  mem *m = p;
  if (!m) return;
  m--;
  if (m->prev) m->prev->next = m->next; else d->all = m->next;
  if (m->next) m->next->prev = m->prev;
  d->used -= m->n;
  os_free(m);
}
static void *mem_more(void *u, void *p, size_t n)
{
  if (!p) return mem_new(u, n);
  if (!n) { mem_free(u, p); return 0; }
  size_t old = ((mem *)p - 1)->n;
  void *q = mem_new(u, n);
  if (!q) return 0;
  memcpy(q, p, old < n ? old : n);
  mem_free(u, p);
  return q;
}
__attribute__((noreturn)) void pdf_abort(void);        /* MuPDF's abort() and exit() */
__attribute__((noreturn)) void pdf_exit(int code);
void pdf_abort(void) { longjmp(here->out, 1); }
void pdf_exit(int code) { (void)code; pdf_abort(); }
int fz_is_directory(fz_context *ctx, const char *path) { (void)ctx; (void)path; return 0; }
fz_archive *fz_open_directory(fz_context *ctx, const char *path) { (void)path; fz_throw(ctx, FZ_ERROR_UNSUPPORTED, "no folders"); }

/* ---- the file ---- */
static int ask_for(doc *d, u32 at, u8 *p, u32 n)       /* from the server: 1, 0 broken off, -1 it is of no use to try again */
{
  server s;
  u32 from = 0, whole = 0, got = 0;
  int len, r = 0, status;
  if (!cloud_file_path(d->path, sizeof d->path, &d->of) || !cloud_login(&s, d->head, sizeof d->head)) { d->lost = S_C_GONE; return -1; }
  len = (int)strlen(d->head);
  fmt(d->head + len, (int)sizeof d->head - len, "Range: bytes=%u-%u\r\n", at, at + n - 1);
  status = http_ask(d->h, &s, "GET", d->path, d->head, 0);
  if (status == 206 ? !http_range(d->h, &from, &whole) || from != at || whole != d->size : status == 200 ? at || http_length(d->h) != d->size : 1) {
    http_close(d->h);
    if (status < 0 || status == 429 || status >= 500) return 0;
    d->lost = status == 401 || status == 403 || status == 404 || status == 206 || status == 200 ? S_C_GONE : S_N_LOST;      /* deleted or renamed, or another file by now */
    return -1;
  }
  while (got < n && (r = http_read(d->h, p + got, n - got, 20000)) > 0) got += (u32)r;
  if (got < n) { http_close(d->h); return 0; }
  if (status == 200 && at + n < d->size) http_close(d->h); else http_done(d->h);
  return 1;
}
static int get_part(doc *d, u32 at, u8 *p, u32 n)
{
  if (d->of.path[0] == 'u') {
    u32 got = 0;
    if (!d->stick) d->stick = os_stick_open(d->of.path + 4);
    while (d->stick && got < n && !d->stop) { int r = os_stick_read(d->stick, at + got, p + got, n - got); if (r <= 0) break; got += (u32)r; }
    if (got < n) d->lost = S_PDF_STICK;
    return got == n;
  }
  for (int k = 0; k < 5 && !d->stop && !d->lost; k++) {      /* on the road a connection breaks */
    int r = ask_for(d, at, p, n);
    if (r) return r > 0;
    for (int w = 0; w < k * 8 && !d->stop; w++) os_sleep(100);
  }
  if (!d->lost) d->lost = S_N_LOST;
  return 0;
}
static int find_block(doc *d, u32 b) { for (int i = 0; i < BLOCKS; i++) if (d->block[i].at == b + 1) return i; return -1; }
static int need_block(doc *d, u32 b)                   /* which of d->block has it, or -1 */
{
  int k = find_block(d, b);
  d->clock++;
  if (k >= 0) { d->block[k].used = d->clock; return k; }
  if (d->lost || d->stop) return -1;
  os_stack();                                          /* MuPDF is some way down the stack already, and TLS has large frames */
  d->run = b == d->last + 1 ? (d->run < RUN ? d->run * 2 : RUN) : 1;
  u32 blocks = (d->size + BLOCK - 1) / BLOCK, n = 1;
  while (n < d->run && b + n < blocks && find_block(d, b + n) < 0) n++;
  static u8 *whole;                                    /* only the reader's, and given back below */
  u32 bytes = b + n == blocks ? d->size - b * BLOCK : n * BLOCK;
  whole = os_alloc(bytes);
  if (!whole) { d->full = 1; d->lost = S_C_MEMORY; return -1; }
  if (!get_part(d, b * BLOCK, whole, bytes)) { os_free(whole); whole = 0; return -1; }
  for (u32 i = n; i-- > 0; ) {                         /* the one that is asked for last: nothing pushes it out */
    k = 0;
    for (int j = 1; j < BLOCKS; j++) if (d->block[k].at && (!d->block[j].at || d->block[j].used < d->block[k].used)) k = j;
    if (!d->block[k].p && !(d->block[k].p = os_alloc(BLOCK))) { os_free(whole); whole = 0; d->full = 1; d->lost = S_C_MEMORY; return -1; }
    d->block[k].at = b + i + 1; d->block[k].used = d->clock; d->block[k].n = i == n - 1 ? bytes - i * BLOCK : BLOCK;
    memcpy(d->block[k].p, whole + i * BLOCK, d->block[k].n);
  }
  os_free(whole); whole = 0;
  d->last = b + n - 1;
  return k;
}
static int pull(fz_context *ctx, fz_stream *f, size_t most)
{
  doc *d = f->state;
  (void)most;
  if (f->pos < 0 || f->pos >= (int64_t)d->size) return EOF;
  u32 at = (u32)f->pos;
  int k = need_block(d, at / BLOCK);
  if (k < 0) fz_throw(ctx, FZ_ERROR_SYSTEM, "the file cannot be read on");
  f->rp = d->block[k].p + at % BLOCK; f->wp = d->block[k].p + d->block[k].n;
  f->pos += f->wp - f->rp;
  return *f->rp++;
}
static void go_to(fz_context *ctx, fz_stream *f, int64_t to, int whence)
{
  doc *d = f->state;
  (void)ctx;
  if (whence == SEEK_END) to += d->size;
  f->pos = to < 0 ? 0 : to > (int64_t)d->size ? (int64_t)d->size : to;
  f->rp = f->wp = 0;
}
static void quiet(void *u, const char *s) { (void)u; (void)s; }      /* they quote the file */

/* ---- its pages ---- */
static u8 *draw_page(doc *d, const art_piece *z, int *w, int *h)
{
  fz_context *ctx = d->ctx;
  fz_pixmap *pix = 0;
  fz_device *dev = 0;
  u8 *rgb = 0;
  int ok = 0;
  fz_var(pix); fz_var(dev); fz_var(rgb); fz_var(ok);
  memset(&d->cookie, 0, sizeof d->cookie);
  if (d->stop) return 0;                               /* and if it is told to stop from here on, that is seen in the cookie */
  fz_try(ctx) {
    if (d->page_no != z->page || !d->page) {
      fz_drop_page(ctx, d->page); d->page = 0;
      d->page = fz_load_page(ctx, d->pdf, z->page);
      d->page_no = z->page;
    }
    fz_rect r = fz_bound_page(ctx, d->page);
    float pw = r.x1 - r.x0, ph = r.y1 - r.y0, s;
    if (!(pw > 0.01f && ph > 0.01f && pw < 1e6f && ph < 1e6f)) fz_throw(ctx, FZ_ERROR_FORMAT, "a page of no size");
    if (z->w <= 0) { s = SIDE / (pw > ph ? pw : ph); *w = (int)(pw * s + 0.5f); *h = (int)(ph * s + 0.5f); }
    else { r.x0 += z->x * pw; r.y0 += z->y * ph; *w = z->wide; s = (float)*w / (z->w * pw); *h = (int)(z->h * ph * s + 0.5f); }
    if (*w < 1) *w = 1;
    if (*h < 1) *h = 1;
    if (*w > 2048 || *h > 2048 || *w * *h > 1300 * 1024) fz_throw(ctx, FZ_ERROR_LIMIT, "too large");
    if (!(rgb = os_alloc((size_t)*w * (size_t)*h * 3))) { d->full = 1; fz_throw(ctx, FZ_ERROR_SYSTEM, "no memory"); }
    pix = fz_new_pixmap_with_data(ctx, fz_device_rgb(ctx), *w, *h, 0, 0, *w * 3, rgb);
    fz_clear_pixmap_with_value(ctx, pix, 255);
    dev = fz_new_draw_device(ctx, fz_concat(fz_translate(-r.x0, -r.y0), fz_scale(s, s)), pix);
    fz_run_page(ctx, d->page, dev, fz_identity, &d->cookie);
    fz_close_device(ctx, dev);
    ok = !d->cookie.abort && !d->lost && !d->full;      /* full: a picture is missing or cut off, and an empty page would not say so */
  }
  fz_always(ctx) { fz_drop_device(ctx, dev); fz_drop_pixmap(ctx, pix); }
  fz_catch(ctx) { fz_ignore_error(ctx); ok = 0; }
  if (!ok) { os_free(rgb); rgb = 0; }
  return rgb;
}
static void tell(doc *d, int state, int pages, int why)
{
  os_lock(LOCK_ART);
  if (st.gen == d->gen) { st.state = state; st.pages = pages; st.why = why; }
  os_unlock(LOCK_ART);
  art_news = 1;
}
static int begin(doc *d)                               /* how many pages, or 0 and d->lost */
{
  extern fz_document_handler pdf_document_handler;
  fz_alloc_context a = { d, mem_new, mem_more, mem_free };
  fz_stream *f = 0;
  int pages = 0, locked = 0;
  if (d->of.size_high) { d->lost = S_C_MEMORY; return 0; }
  if (d->of.path[0] != 'u' && !(d->h = http_new(&d->stop))) { d->lost = S_C_MEMORY; return 0; }
  if (!(d->ctx = fz_new_context(&a, 0, 4u << 20))) { d->lost = S_C_MEMORY; return 0; }
  fz_context *ctx = d->ctx;
  fz_set_warning_callback(ctx, quiet, 0); fz_set_error_callback(ctx, quiet, 0);
  fz_var(f); fz_var(pages); fz_var(locked);
  fz_try(ctx) {
    fz_register_document_handler(ctx, &pdf_document_handler);
    f = fz_new_stream(ctx, d, pull, 0);
    f->seek = go_to;
    d->pdf = fz_open_document_with_stream(ctx, "application/pdf", f);
    if (fz_needs_password(ctx, d->pdf)) locked = 1; else pages = fz_count_pages(ctx, d->pdf);
  }
  fz_always(ctx) fz_drop_stream(ctx, f);
  fz_catch(ctx) { fz_ignore_error(ctx); pages = 0; }
  if (d->lost) return 0;
  if (pages < 1) d->lost = locked ? S_PDF_LOCKED : d->full ? S_C_MEMORY : S_PDF_BROKEN;
  return pages > 0 ? pages : 0;
}
static void read_on(doc *d)
{
  int pages = begin(d), idle = 0;
  if (!d->stop) os_log("[pdf] %s: %d pages, %u kB", pages ? "opened" : "cannot be opened", pages, d->size >> 10);
  if (pages) tell(d, PDF_OPEN, pages, 0);
  while (pages && !d->stop && !d->lost) {
    art_piece z;
    int w = 0, h = 0, slot = art_page_wanted(d->gen, &z);
    if (slot < 0) { if (++idle == 250 && d->h) http_close(d->h); os_sleep(30); continue; }
    idle = 0; d->full = 0;
    u32 t = os_ticks();
    u8 *rgb = z.page < pages ? draw_page(d, &z, &w, &h) : 0;
    if (!d->stop) os_log("[pdf] a page: %s, %u ms, %u kB in use%s", rgb ? "drawn" : "failed", os_ticks() - t, (u32)(d->used >> 10), d->full ? ", not enough memory" : "");
    art_page_come(slot, rgb, w, h);
  }
}
static void reader(void *arg)
{
  doc *d = arg;
  while (__atomic_exchange_n(&reading, 1, __ATOMIC_ACQ_REL)) os_sleep(15);      /* the one before is still on its way out */
  here = d;
  if (!setjmp(d->out)) {
    if (!d->stop) read_on(d);
    if (d->ctx) { fz_drop_page(d->ctx, d->page); fz_drop_document(d->ctx, d->pdf); fz_drop_context(d->ctx); }
  } else { d->lost = d->lost ? d->lost : S_PDF_BROKEN; os_log("[pdf] given up"); }
  art_page_end(d->gen);
  while (d->all) mem_free(d, d->all + 1);
  for (int i = 0; i < BLOCKS; i++) os_free(d->block[i].p);
  if (d->stick) os_stick_close(d->stick, 1);
  http_free(d->h);
  if (d->lost && !d->stop) tell(d, PDF_FAILED, 0, d->lost);
  os_lock(LOCK_ART);
  if (current == d) current = 0;
  os_unlock(LOCK_ART);
  os_free(d);
  __atomic_store_n(&reading, 0, __ATOMIC_RELEASE);
}

/* ---- for browse.c ---- */
int pdf_is(const item *i) { int n = (int)strlen(i->name); return i->kind == K_DOC && n > 4 && str_find(i->name + n - 4, ".pdf") == 0; }
static void leave(void) { if (current) { current->stop = 1; current->cookie.abort = 1; current = 0; } }
int pdf_open(const item *i)
{
  doc *d = os_alloc(sizeof *d);
  os_lock(LOCK_ART);
  leave();
  int gen = ++st.gen;
  st.pages = 0; st.state = d ? PDF_OPENING : PDF_FAILED; st.why = d ? 0 : S_C_MEMORY;
  if (d) { d->of = *i; d->size = i->size; d->gen = gen; d->page_no = -1; d->last = 0xFFFFFFF0u; current = d; }
  os_unlock(LOCK_ART);
  if (d) os_thread_deep("pdf", reader, d);
  return gen;
}
void pdf_close(void)
{
  if (st.state == PDF_CLOSED) return;
  os_lock(LOCK_ART);
  leave();
  st.gen++; st.state = PDF_CLOSED; st.pages = 0; st.why = 0;
  os_unlock(LOCK_ART);
}
int pdf_state(int *pages, const char **why)
{
  os_lock(LOCK_ART);
  int r = st.state;
  *pages = st.pages; *why = st.why ? T(st.why) : "";
  os_unlock(LOCK_ART);
  return r;
}
