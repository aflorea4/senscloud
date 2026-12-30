/* pdf_test.c - core/pdf.c and the pages in core/art.c, run by pdf_test.py against the mock server and a folder as the USB stick.
 * Each line of the input is a file ("/..." on the server, "usb:..." on the stick), its size and what to do; each answer is a line. */
#include "../core/pdf.h"
#include "../core/art.h"
#include "../core/text.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
void host_folders(const char *project, const char *data);
static item it;
static int doc;
static int opened(char *to, size_t n)                  /* waits; "12 pages", or why not */
{
  int pages = 0, state = 0;
  const char *why = "";
  for (int i = 0; i < 3000 && (state = pdf_state(&pages, &why)) == PDF_OPENING; i++) os_sleep(10);
  snprintf(to, n, state == PDF_OPEN ? "%d pages" : state == PDF_FAILED ? "%d%s" : "%d state", state == PDF_FAILED ? 0 : pages, why);
  return state == PDF_OPEN ? pages : 0;
}
static void take(void) { int slot, w, h; while (art_ready(&slot, &w, &h)) art_taken(slot); }
static const u8 *points(const art_piece *z, int *w, int *h, int *failed)      /* its points as they came, before OpenGL has them; valid until the next call */
{
  static u8 *last;
  float aspect;
  u32 since;
  free(last); last = 0;
  for (int i = 0; i < 3000; i++) {
    int slot;
    art_page(z, 0, os_ticks(), &since, &aspect, failed);
    if (*failed) return 0;
    u8 *rgb = art_ready(&slot, w, h);
    if (rgb) { size_t n = (size_t)(*w * *h) * 3; last = malloc(n); memcpy(last, rgb, n); art_taken(slot); return last; }
    os_sleep(5);
  }
  *failed = 2;
  return 0;
}
int main(void)
{
  char line[900], path[400], what[300], t[400];
  unsigned size;
  host_folders(getenv("PROJECT"), getenv("DATA"));
  settings_load(); g_set.lang = 0;
  while (fgets(line, sizeof line, stdin)) {
    if (sscanf(line, "%399[^\t]\t%u\t%299[^\n]", path, &size, what) != 3) continue;
    memset(&it, 0, sizeof it);
    str_copy(it.path, sizeof it.path, path); str_copy(it.name, sizeof it.name, "x.pdf"); it.kind = K_DOC; it.size = size; it.id = 7; it.who = 0;
    int w = 0, h = 0, failed = 0;
    if (!strcmp(what, "leave")) { for (int i = 0; i < 40; i++) { doc = pdf_open(&it); os_sleep((u32)(i * 7 % 60)); if (i % 3) pdf_close(); } pdf_close(); os_sleep(300); printf("left\n"); fflush(stdout); continue; }      /* opened and closed at every moment */
    doc = pdf_open(&it);
    int pages = opened(t, sizeof t);
    if (!strcmp(what, "all")) {                        /* the colour in the middle of each page, and its size */
      printf("%s", t);
      for (int k = 0; k < pages; k++) { art_piece z = { doc, k, 0, 0, 0, 0, 0 }; const u8 *p = points(&z, &w, &h, &failed); if (p) { const u8 *q = p + (h / 2 * w + w / 2) * 3; printf(" %dx%d:%02x%02x%02x", w, h, q[0], q[1], q[2]); } else printf(" failed%d", failed); }
      printf("\n");
    } else if (pages) {                                /* one page, or a part of it, into a file */
      art_piece z = { doc, 0, 0, 0, 0, 0, 0 };
      char to[200];
      sscanf(what, "%199s %d %d %f %f %f %f", to, &z.page, &z.wide, &z.x, &z.y, &z.w, &z.h);
      const u8 *p = points(&z, &w, &h, &failed);
      if (p) { FILE *f = fopen(to, "wb"); fprintf(f, "P6 %d %d 255\n", w, h); fwrite(p, 3, (size_t)(w * h), f); fclose(f); }
      int again; const char *why; int state = pdf_state(&again, &why);
      printf("%s, %s%s\n", t, p ? "drawn" : failed == 2 ? "never came" : "failed", state == PDF_FAILED ? why : "");
    } else printf("%s\n", t);
    fflush(stdout); take();
  }
  pdf_close(); os_sleep(200); take();
  return 0;
}
