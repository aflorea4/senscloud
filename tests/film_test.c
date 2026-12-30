/* film_test.c - core/mp4.c, aac.c, ts.c and hls.c for tests/film_test.py:
 *   show FILE          what is in it, then a line for every sample        go FILE MS      where playing from MS begins
 *   pictures FILE TO   the H.264 as it goes to the decoder                sound FILE TO   the samples of its AAC
 *   ts FILE V A        what ts.c takes out                                 list FILE       hls.c
 *   parts FILE         a file with an init part and fragments, box by box  fuzz FILE SEED N    damaged copies, for AddressSanitizer */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/mp4.h"
#include "../core/media.h"
#include "../core/decode.h"
#include "../core/audio.h"
void *os_alloc(size_t n) { return calloc(1, n ? n : 1); }
void os_free(void *p) { free(p); }

static u8 *load(const char *name, u32 *n) { FILE *f = fopen(name, "rb"); if (!f) exit(3); fseek(f, 0, SEEK_END); *n = (u32)ftell(f); rewind(f); u8 *b = malloc(*n ? *n : 1); if (fread(b, 1, *n, f) != *n) exit(3); fclose(f); return b; }
static int find_moov(mp4 *m, const u8 *b, u32 n, u32 *after)
{
  char type[5]; u32 head, all;
  for (u32 at = 0; at < n && mp4_box(b + at, n - at, n - at, type, &head, &all); at += all) if (!strcmp(type, "moov")) { u8 *c = malloc(all); memcpy(c, b + at, all); *after = at + all; return mp4_open(m, c, all); }
  memset(m, 0, sizeof *m);
  return 0;
}
static int most = 400000;
static u8 out[MP4_SAMPLE_MOST + 4096];
/* every sample there is, also those of fragments */
static void walk(mp4 *m, const u8 *b, u32 n, u32 at, void (*got)(mp4 *, int, const mp4_sample *, const u8 *))
{
  mp4_sample s;
  char type[5]; u32 head, all;
  for (;;) {
    for (int k = 0; k < 2; k++) for (int many = 0; many < most && mp4_peek(m, k, &s); many++) { if (s.at < n && s.size <= n - s.at) got(m, k, &s, b + s.at); mp4_step(m, k); }
    if (!m->fragments) return;
    while (at < n && mp4_box(b + at, n - at, n - at, type, &head, &all) && strcmp(type, "moof")) at += all;
    if (at >= n || !mp4_box(b + at, n - at, n - at, type, &head, &all) || !mp4_fragment(m, b + at, all, at)) return;
    at += all;
  }
}
static void say(mp4 *m, int k, const mp4_sample *s, const u8 *p) { (void)m; (void)p; printf("%c %u %u %d %d %d\n", "va"[k], s->at, s->size, s->ms, s->dts, s->key); }
static FILE *f;
static u32 frames; static int rate_, channels_;
static void picture(mp4 *m, int k, const mp4_sample *s, const u8 *p) { if (k == MP4_VIDEO) { u32 n = mp4_h264(m, p, s->size, s->key, out, sizeof out); int w, h; if (f) fwrite(out, 1, n, f); if (s->key && n) h264_size(out, n, &w, &h); frames++; } }
static void sound(mp4 *m, int k, const mp4_sample *s, const u8 *p)
{
  const short *o; int c, r;
  if (k != MP4_SOUND || m->t[1].codec != MP4_AAC) return;
  int got = aac_frame(p, s->size, &o, &c, &r);
  if (got && f) fwrite(o, (size_t)(2 * c), (size_t)got, f);
  if (got) { frames += (u32)got; rate_ = r; channels_ = c; }
}
static void nothing(mp4 *m, int k, const mp4_sample *s, const u8 *p) { picture(m, k, s, p); sound(m, k, s, p); }
static FILE *v, *a; static ts t; static u8 vb[TS_VIDEO_MOST], ab[TS_AUDIO_MOST];
static void on_v(void *c, const u8 *p, u32 n, u32 ms) { int w, h; (void)c; if (v) { fwrite(p, 1, n, v); printf("v %u %d\n", ms, h264_size(p, n, &w, &h)); } else h264_size(p, n, &w, &h); }
static void on_a(void *c, const u8 *p, u32 n, u32 ms)
{
  u32 k, head; u8 config[2]; (void)c;
  if (v) printf("a %u %d\n", ms, t.aac);
  while ((k = aac_adts(p, n, &head, config))) { if (a) fwrite(p, 1, k, a); p += k; n -= k; }
}

int main(int argc, char **argv)
{
  static mp4 m; static hls h;
  static u8 *b;                                        /* kept to the end: static, so that it is no leak to Linux's checker */
  u32 n, after = 0; b = load(argv[2], &n);
  const char *what = argv[1];
  if (!strcmp(what, "list")) {
    char name[200]; int most = argc > 3 ? atoi(argv[3]) : 0;
    if (most) { printf("%s\n", hls_pick((char *)b, n, most, name, sizeof name) ? name : "none"); return 0; }
    if (!hls_read(&h, (char *)b, n)) { printf("none\n"); return 0; }
    printf("%u parts, %u ms, init %s\n", h.count, h.length, h.init);
    for (u32 i = 0; i < h.count; i++) printf("%u %s\n", h.part[i].ms, hls_name(&h, i, name, sizeof name) ? name : "?");
    return 0;
  }
  if (!strcmp(what, "ts")) { v = fopen(argv[3], "wb"); a = fopen(argv[4], "wb"); ts_start(&t, vb, ab, on_v, on_a, 0); ts_push(&t, b, n); ts_end(&t); fclose(v); fclose(a); return 0; }
  if (!strcmp(what, "fuzz")) {
    u32 seed = (u32)atoi(argv[3]), opened = 0; int rounds = atoi(argv[4]), text = b[0] == '#', stream = b[0] == 0x47;
    srandom(seed); most = 800;
    for (int i = 0; i < rounds; i++) {
      u8 *c = malloc(n); memcpy(c, b, n);
      u32 from = 0, to = n, hd, all; char type[5];
      if (!text && !stream) for (u32 at = 0; at < n && mp4_box(b + at, n - at, n - at, type, &hd, &all); at += all) if (!strcmp(type, i & 1 && m.fragments ? "moof" : "moov")) { from = at; to = at + all; break; }      /* there it hurts */
      if (i % 5 == 4) { from = 0; to = n; }
      for (int k = 1 + (int)(random() % 8); k; k--) { u32 at = from + (u32)random() % (to - from); if (random() & 1) c[at] = (u8)random(); else for (u32 j = at; j < at + 4 && j < n; j++) c[j] = random() & 1 ? 0xFF : 0; }
      u32 cut = i % 7 == 6 ? (u32)random() % n : n;
      if (text) { char name[200]; char *q = malloc(cut + 1); memcpy(q, c, cut); hls_pick(q, cut, 720, name, sizeof name); if (hls_read(&h, q, cut)) { opened++; for (u32 j = 0; j < h.count; j++) hls_name(&h, j, name, sizeof name); } hls_free(&h); }
      else if (stream) { u8 *q = malloc(cut + 1); memcpy(q, c, cut); ts_start(&t, vb, ab, on_v, on_a, 0); ts_push(&t, q, cut); ts_end(&t); free(q); }
      else {
        u8 *q = malloc(cut + 1); memcpy(q, c, cut);
        if (find_moov(&m, q, cut, &after)) { opened++; aac_begin(m.config, m.config_n); mp4_go(&m, (u32)random() % 20000); walk(&m, q, cut, after, nothing); mp4_go(&m, 0); walk(&m, q, cut, after, nothing); aac_end(); }
        mp4_close(&m); free(q);
      }
      free(c);
    }
    printf("%u of %d opened\n", opened, rounds);
    return 0;
  }
  int ok = find_moov(&m, b, n, &after);
  if (!ok) { printf("none\n"); return 0; }
  if (argc > 3 && strcmp(what, "go")) f = fopen(argv[3], "wb");
  if (!strcmp(what, "show")) { int w = 0, hh = 0, fine = h264_size(m.sets, m.sets_n, &w, &hh); printf("%d %s|%d %s|%d %d %d %u %d|%d %d %d|%s|%s|%s\n", m.t[0].codec, m.t[0].name, m.t[1].codec, m.t[1].name, m.w, m.h, m.rotate, m.length, m.fragments, fine, w, hh, m.title, m.artist, m.album); walk(&m, b, n, after, say); }
  if (!strcmp(what, "go")) { mp4_sample s; mp4_go(&m, (u32)atoi(argv[3])); for (int k = 0; k < 2; k++) if (mp4_peek(&m, k, &s)) say(&m, k, &s, 0); }
  if (!strcmp(what, "pictures")) { walk(&m, b, n, after, picture); printf("%u\n", frames); }
  if (!strcmp(what, "sound")) { if (!aac_begin(m.config, m.config_n)) { printf("no decoder\n"); return 0; } walk(&m, b, n, after, sound); aac_end(); printf("%u %d %d\n", frames, rate_, channels_); }
  if (f) fclose(f);
  mp4_close(&m);
  return 0;
}
