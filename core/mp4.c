/* mp4.c - see mp4.h. Every length and number in these boxes is the file's word and is looked at before it is used: a table is taken only with as
 * many entries as fit into its box, and a place in the file is one of its first 4 GB. */
#include "mp4.h"
#include "audio.h"
#include "os.h"

static u32 be16(const u8 *p) { return (u32)p[0] << 8 | p[1]; }
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u64 be64(const u8 *p) { return (u64)be32(p) << 32 | be32(p + 4); }
static int ms_of(u64 t, u32 scale) { u64 r = divide_64(t * 1000, scale); return r > 0x40000000 ? 0x40000000 : (int)r; }      /* t below 2^50 */

int mp4_box(const u8 *p, u32 n, u32 left, char type[5], u32 *head, u32 *all)
{
  if (n < 8 || left < 8) return 0;
  u32 size = be32(p);
  *head = 8;
  memcpy(type, p + 4, 4); type[4] = 0;
  if (!size) size = left;
  else if (size == 1) { if (n < 16 || be32(p + 8)) return 0; size = be32(p + 12); *head = 16; }
  if (size < *head || size > left) return 0;
  *all = size;
  return 1;
}

/* ---- walking through boxes in memory ---- */
typedef struct { const u8 *p; u32 n; } span;           /* what is in a box */
static int next_box(span *in, char type[5], span *box)
{
  u32 head, all;
  if (!mp4_box(in->p, in->n, in->n, type, &head, &all)) return 0;
  box->p = in->p + head; box->n = all - head;
  in->p += all; in->n -= all;
  return 1;
}
static span find(span in, const char *want)            /* the first of that name; p 0: none */
{
  char type[5];
  span b;
  while (next_box(&in, type, &b)) if (!memcmp(type, want, 4)) return b;
  b.p = 0; b.n = 0;
  return b;
}
static mp4_table table(span b, u32 each)               /* version, count, entries of so many bytes */
{
  mp4_table t = { 0, 0 };
  if (!b.p || b.n < 8) return t;
  u32 n = be32(b.p + 4), most = (b.n - 8) / each;
  t.p = b.p + 8; t.n = n < most ? n : most;
  return t;
}

/* ---- what a track is of ---- */
static u32 descriptor(span *b, int *tag)               /* of an esds: its length, or 0 */
{
  u32 n = 0;
  *tag = 0;
  if (b->n < 2) return 0;
  *tag = b->p[0]; b->p++; b->n--;
  for (int i = 0; i < 4 && b->n; i++) { u32 c = b->p[0]; b->p++; b->n--; n = n << 7 | (c & 127); if (!(c & 128)) break; }
  return n < b->n ? n : b->n;
}
static void sound_kind(mp4 *m, mp4_track *t, span b)   /* esds */
{
  int tag;
  if (b.n < 4) return;
  b.p += 4; b.n -= 4;
  descriptor(&b, &tag);
  if (tag != 3 || b.n < 3) return;
  u32 flags = b.p[2], skip = 3 + (flags & 0x80 ? 2 : 0);
  if (flags & 0x40 && b.n > skip) skip += 1u + b.p[skip];
  skip += flags & 0x20 ? 2 : 0;
  if (b.n < skip) return;
  b.p += skip; b.n -= skip;
  descriptor(&b, &tag);
  if (tag != 4 || b.n < 13) return;
  int what = b.p[0];
  b.p += 13; b.n -= 13;
  if (what == 0x69 || what == 0x6B) { t->codec = MP4_MP3; return; }
  if (what != 0x40 && !(what >= 0x66 && what <= 0x68)) return;
  u32 n = descriptor(&b, &tag);
  if (tag != 5 || n < 2 || n > sizeof m->config) return;
  memcpy(m->config, b.p, n); m->config_n = n;
  t->codec = MP4_AAC;
}
static int sets(mp4 *m, span b)                        /* avcC. 0: damaged */
{
  if (b.n < 7 || b.p[0] != 1) return 0;
  m->prefix = (b.p[4] & 3) + 1;
  m->sets_n = 0;
  u32 at = 5;
  for (int round = 0; round < 2; round++) {
    if (at >= b.n) return m->sets_n > 0;
    for (int k = b.p[at++] & (round ? 255 : 31); k; k--) {
      if (at + 2 > b.n) return 0;
      u32 n = be16(b.p + at);
      at += 2;
      if (n > b.n - at || m->sets_n + n + 4 > sizeof m->sets) return 0;
      u8 *to = m->sets + m->sets_n;
      to[0] = to[1] = to[2] = 0; to[3] = 1;
      memcpy(to + 4, b.p + at, n);
      m->sets_n += n + 4; at += n;
    }
  }
  return 1;
}
static void kind(mp4 *m, mp4_track *t, int video, span stsd)
{
  static const struct { char type[5]; const char *name; } NAMES[] = { { "hvc1", "HEVC" }, { "hev1", "HEVC" }, { "dvh1", "HEVC" }, { "dvhe", "HEVC" }, { "av01", "AV1" }, { "vp09", "VP9" }, { "vp08", "VP8" }, { "mp4v", "MPEG-4" }, { "s263", "H.263" },
    { "jpeg", "Motion JPEG" }, { "mjpa", "Motion JPEG" }, { "avc1", "H.264" }, { "avc3", "H.264" }, { "alac", "Apple Lossless" }, { "ac-3", "Dolby Digital" }, { "ec-3", "Dolby Digital" }, { "Opus", "Opus" }, { "samr", "AMR" }, { "sawb", "AMR" }, { "fLaC", "FLAC" }, { "mp4a", "MPEG" } };
  char type[5];
  span e, b;
  t->codec = MP4_OTHER;
  if (stsd.n < 8) return;
  stsd.p += 8; stsd.n -= 8;
  if (!next_box(&stsd, type, &e)) return;
  for (int i = 0; i < 4; i++) t->name[i] = type[i] > 32 && type[i] < 127 ? type[i] : '?';
  for (u32 i = 0; i < sizeof NAMES / sizeof *NAMES; i++) if (!memcmp(NAMES[i].type, type, 4)) str_copy(t->name, sizeof t->name, NAMES[i].name);
  if (video) {
    if (e.n < 78) return;
    m->w = (int)be16(e.p + 24); m->h = (int)be16(e.p + 26);
    e.p += 78; e.n -= 78;
    if ((!memcmp(type, "avc1", 4) || !memcmp(type, "avc3", 4)) && (b = find(e, "avcC")).p && sets(m, b)) t->codec = MP4_H264;
    return;
  }
  if (e.n < 28) return;
  u32 version = be16(e.p + 8), head = version == 1 ? 44 : version == 2 ? 64 : 28;      /* QuickTime's are longer */
  if (e.n < head) return;
  e.p += head; e.n -= head;
  if (!memcmp(type, ".mp3", 4)) t->codec = MP4_MP3;
  if (memcmp(type, "mp4a", 4)) return;
  b = find(e, "wave");
  if (b.p) e = b;
  if ((b = find(e, "esds")).p) sound_kind(m, t, b);
}

#define SAMPLES 4000000u                               /* a day of film; a damaged number must not keep us busy for hours */
static void start(mp4_track *t) { memset(&t->next, 0, sizeof t->next); }
static void track(mp4 *m, span trak, u32 film_scale)
{
  static mp4_track t;
  span tkhd = find(trak, "tkhd"), mdia = find(trak, "mdia"), mdhd = find(mdia, "mdhd"), hdlr = find(mdia, "hdlr"), stbl = find(find(mdia, "minf"), "stbl"), b;
  if (!tkhd.p || !tkhd.n || !mdhd.p || !mdhd.n || !hdlr.p || hdlr.n < 12 || !stbl.p) return;
  int video = !memcmp(hdlr.p + 8, "vide", 4), wide = tkhd.p[0] == 1;
  if (!video && memcmp(hdlr.p + 8, "soun", 4)) return;
  u32 matrix = wide ? 52 : 40, scale_at = mdhd.p[0] == 1 ? 20 : 12;
  if (tkhd.n < matrix + 36 || mdhd.n < scale_at + 4) return;
  memset(&t, 0, sizeof t);
  t.id = be32(tkhd.p + (wide ? 20 : 12));
  if (!(t.scale = be32(mdhd.p + scale_at)) || t.scale > 100000000) return;
  mp4_track *old = &m->t[video ? MP4_VIDEO : MP4_SOUND];
  if (old->codec && (video || old->codec != MP4_OTHER)) return;      /* the first film; the first sound that can be decoded */
  if ((b = find(stbl, "stsz")).p && b.n >= 12) {
    t.one_size = be32(b.p + 4); t.count = be32(b.p + 8);
    t.stsz.p = b.p + 12; t.stsz.n = (b.n - 12) / 4;
    if (!t.one_size && t.count > t.stsz.n) t.count = t.stsz.n;
    if (t.count > SAMPLES) t.count = SAMPLES;
  }
  t.stts = table(find(stbl, "stts"), 8); b = find(stbl, "ctts"); t.ctts = table(b, 8); t.late_signed = b.p && b.n && b.p[0];
  t.stsc = table(find(stbl, "stsc"), 12); t.stss = table(find(stbl, "stss"), 4);
  t.stco = table(find(stbl, "stco"), 4);
  if (!t.stco.p) { t.stco = table(find(stbl, "co64"), 8); t.wide = 1; }
  if (!m->fragments && (!t.count || !t.stts.n || !t.stsc.n || !t.stco.n)) return;
  kind(m, &t, video, find(stbl, "stsd"));
  span elst = find(find(trak, "edts"), "elst");
  int long_ones = elst.p && elst.n && elst.p[0] == 1;
  mp4_table e = table(elst, long_ones ? 20 : 12);
  for (u32 i = 0; i < e.n && i < 4; i++) {             /* a time of nothing, and then the first stretch; a film cut from several is played as it lies */
    const u8 *p = e.p + i * (long_ones ? 20 : 12);
    u64 lasts = long_ones ? be64(p) : be32(p), from = long_ones ? be64(p + 8) : be32(p + 4);
    int empty = long_ones ? !(from + 1) : from == 0xFFFFFFFFu;
    if (empty) { if (film_scale && film_scale < 100000000 && lasts < (u64)film_scale * 600) t.wait += divide_64(lasts * t.scale, film_scale); }
    else { if (from < (u64)t.scale * 36000) t.cut = from; break; }
  }
  if (video) {
    int a = (int)be32(tkhd.p + matrix), c = (int)be32(tkhd.p + matrix + 4);
    m->rotate = a > 0x8000 ? 0 : a < -0x8000 ? 180 : c > 0x8000 ? 90 : c < -0x8000 ? 270 : 0;
  }
  *old = t;
}

/* iTunes' words: udta/meta/ilst/(c)nam/data */
static void words(mp4 *m, span moov)
{
  static const u8 KEYS[4][4] = { { 0xA9, 'n', 'a', 'm' }, { 0xA9, 'A', 'R', 'T' }, { 0xA9, 'a', 'l', 'b' }, { 'a', 'A', 'R', 'T' } };
  span meta = find(find(moov, "udta"), "meta"), box;
  char type[5];
  if (!meta.p || meta.n < 4) return;
  meta.p += 4; meta.n -= 4;
  span list = find(meta, "ilst");
  while (list.p && next_box(&list, type, &box)) for (int k = 0; k < 4; k++) if (!memcmp(type, KEYS[k], 4)) {
    span d = find(box, "data");
    char *to = k == 0 ? m->title : k == 2 ? m->album : m->artist;
    if (d.p && d.n > 8 && !to[0]) audio_words(to, 100, d.p + 8, d.n - 8 < 1000 ? d.n - 8 : 1000, WORDS_UTF8);
  }
}

int mp4_open(mp4 *m, u8 *box, u32 n)
{
  span in = { box, n }, moov, b;
  char type[5];
  u32 scale = 0;
  memset(m, 0, sizeof *m);
  m->moov = box;
  if (!next_box(&in, type, &moov) || memcmp(type, "moov", 4)) return 0;
  if ((b = find(moov, "mvhd")).p && b.n >= 100) {
    int wide = b.p[0] == 1;
    scale = be32(b.p + (wide ? 20 : 12));
    u64 t = wide ? be64(b.p + 24) : be32(b.p + 16);
    if (scale && t >> 44 == 0) m->length = (u32)ms_of(t, scale);
  }
  span x = find(moov, "mvex");
  m->fragments = x.p != 0;
  for (span all = moov; next_box(&all, type, &b); ) if (!memcmp(type, "trak", 4)) track(m, b, scale);
  while (x.p && next_box(&x, type, &b)) if (!memcmp(type, "trex", 4) && b.n >= 24)
    for (int k = 0; k < 2; k++) if (m->t[k].codec && m->t[k].id == be32(b.p + 4)) { m->t[k].usual_length = be32(b.p + 12); m->t[k].usual_size = be32(b.p + 16); m->t[k].usual_flags = be32(b.p + 20); }
  words(m, moov);
  return m->t[MP4_VIDEO].codec || m->t[MP4_SOUND].codec;
}
void mp4_close(mp4 *m)
{
  for (int k = 0; k < 2; k++) { os_free(m->t[k].piece); m->t[k].piece = 0; m->t[k].pieces = m->t[k].piece_at = 0; m->t[k].codec = MP4_NONE; }
  os_free(m->moov); m->moov = 0;
}

/* ---- one sample after the other ---- */
static u32 size_at(const mp4_track *t, u32 i) { return t->one_size ? t->one_size : be32(t->stsz.p + 4 * i); }
/* the times and the place that belong to sample next.n, from the entries of the tables it has got to. 0: there is no such sample */
static int settle(mp4_track *t)
{
  if (t->next.n >= t->count) return 0;
  while (!t->next.stts_left) {
    if (t->next.stts_i >= t->stts.n) return 0;
    t->next.stts_left = be32(t->stts.p + 8 * t->next.stts_i++);
  }
  while (!t->next.ctts_left && t->next.ctts_i < t->ctts.n) t->next.ctts_left = be32(t->ctts.p + 8 * t->next.ctts_i++);
  while (!t->next.chunk_left) {                        /* chunk: the one after this, counted from 0 */
    u32 c = t->next.chunk;
    if (c >= t->stco.n) return 0;
    while (t->next.stsc_i + 1 < t->stsc.n && be32(t->stsc.p + 12 * (t->next.stsc_i + 1)) <= c + 1) t->next.stsc_i++;
    t->next.chunk_left = be32(t->stsc.p + 12 * t->next.stsc_i + 4);
    if (t->wide && be32(t->stco.p + 8 * c)) return 0;  /* past 4 GB */
    t->next.at = be32(t->stco.p + (t->wide ? 8 * c + 4 : 4 * c));
    t->next.chunk++;
  }
  return 1;
}
static void step(mp4_track *t)
{
  t->next.dts += be32(t->stts.p + 8 * (t->next.stts_i - 1) + 4);
  t->next.stts_left--;
  if (t->next.ctts_left) t->next.ctts_left--;
  t->next.at += size_at(t, t->next.n);
  t->next.chunk_left--;
  t->next.n++;
}
static int is_key(mp4_track *t)
{
  if (!t->stss.n) return 1;
  while (t->next.stss_i < t->stss.n && be32(t->stss.p + 4 * t->next.stss_i) < t->next.n + 1) t->next.stss_i++;
  return t->next.stss_i < t->stss.n && be32(t->stss.p + 4 * t->next.stss_i) == t->next.n + 1;
}
static int when(const mp4_track *t, u64 dts, int late)
{
  u64 at = dts + t->wait + (u64)(int64_t)late, cut = t->cut;
  if (at >> 63) { cut += 0 - at; at = 0; }             /* a little below 0 */
  if (at >= cut) return at >> 50 ? 0x40000000 : ms_of(at - cut, t->scale);
  return (cut - at) >> 50 ? 0 : -ms_of(cut - at, t->scale);
}
static int late_of(const mp4_track *t)
{
  if (!t->next.ctts_left) return 0;
  u32 v = be32(t->ctts.p + 8 * (t->next.ctts_i - 1) + 4);
  return v >> 31 && !t->late_signed ? 0 : (int)v;
}
int mp4_peek(mp4 *m, int which, mp4_sample *s)
{
  mp4_track *t = &m->t[which];
  if (!t->codec) return 0;
  if (m->fragments) {
    if (t->piece_at >= t->pieces) return 0;
    const mp4_piece *p = &t->piece[t->piece_at];
    s->at = p->at; s->size = p->size; s->ms = when(t, p->dts, p->late); s->dts = when(t, p->dts, 0); s->key = !(p->flags & 0x10000);
    return 1;
  }
  if (!settle(t)) return 0;
  s->at = t->next.at; s->size = size_at(t, t->next.n);
  s->ms = when(t, t->next.dts, late_of(t)); s->dts = when(t, t->next.dts, 0);
  s->key = which == MP4_SOUND || is_key(t);
  return s->at + s->size >= s->at;
}
void mp4_step(mp4 *m, int which)
{
  mp4_track *t = &m->t[which];
  if (m->fragments) t->piece_at++; else if (settle(t)) step(t);
}
void mp4_go(mp4 *m, u32 ms)
{
  mp4_track *v = &m->t[MP4_VIDEO], *a = &m->t[MP4_SOUND];
  if (m->fragments) return;
  if (v->codec) {
    u64 goal = divide_64((u64)ms * v->scale, 1000) + v->cut;      /* on the scale of the tables: a division for each sample would take long */
    start(v);
    __typeof__(v->next) best = v->next;
    while (settle(v) && v->next.dts + v->wait <= goal) {
      if (is_key(v) && v->next.dts + v->wait + (u64)(int64_t)late_of(v) <= goal) best = v->next;
      step(v);
    }
    v->next = best;
  }
  if (a->codec) {
    u64 goal = ms ? divide_64((u64)ms * a->scale, 1000) + a->cut : 0;
    __typeof__(a->next) last;
    start(a);
    last = a->next;
    while (settle(a) && a->next.dts + a->wait < goal) { last = a->next; step(a); }
    a->next = last;                                    /* the one it falls into */
  }
}

/* ---- fragments ---- */
#define PIECES 6000u
static int run(mp4_track *t, span b, u32 *place, u32 base, u64 *dts, u32 length, u32 size, u32 flags)      /* trun */
{
  if (b.n < 8) return 0;
  u32 f = be32(b.p) & 0xFFFFFF, n = be32(b.p + 4), at = 8, first = flags, each = 0;
  if (f & 1) { if (b.n < at + 4) return 0; *place = base + be32(b.p + at); at += 4; }
  if (f & 4) { if (b.n < at + 4) return 0; first = be32(b.p + at); at += 4; }
  for (u32 k = 0x100; k <= 0x800; k <<= 1) if (f & k) each += 4;
  if (n > PIECES - t->pieces || (each && n > (b.n - at) / each)) return 0;
  for (u32 i = 0; i < n; i++) {
    mp4_piece *p = &t->piece[t->pieces];
    p->size = size; p->flags = i ? flags : first; p->late = 0;
    u32 l = length;
    if (f & 0x100) { l = be32(b.p + at); at += 4; }
    if (f & 0x200) { p->size = be32(b.p + at); at += 4; }
    if (f & 0x400) { p->flags = be32(b.p + at); at += 4; }
    if (f & 0x800) { p->late = (int)be32(b.p + at); at += 4; }
    if (*place + p->size < *place) return 0;
    p->at = *place; p->dts = *dts;
    *place += p->size; *dts += l;
    t->pieces++;
  }
  return 1;
}
int mp4_fragment(mp4 *m, const u8 *box, u32 n, u32 at)
{
  span in = { box, n }, moof, b;
  char type[5];
  u32 end = at;                                        /* where the data of the part before ended */
  for (int k = 0; k < 2; k++) m->t[k].pieces = m->t[k].piece_at = 0;
  if (!next_box(&in, type, &moof) || memcmp(type, "moof", 4)) return 0;
  while (next_box(&moof, type, &b)) {
    if (memcmp(type, "traf", 4)) continue;
    span hd = find(b, "tfhd"), time = find(b, "tfdt"), r;
    if (!hd.p || hd.n < 8) return 0;
    mp4_track *t = 0;
    for (int k = 0; k < 2; k++) if (m->t[k].codec && m->t[k].id == be32(hd.p + 4)) t = &m->t[k];
    if (!t) continue;
    if (!t->piece && !(t->piece = os_alloc(PIECES * sizeof *t->piece))) return 0;
    u32 f = be32(hd.p) & 0xFFFFFF, o = 8, base = f & 0x20000 ? at : end, length = t->usual_length, size = t->usual_size, flags = t->usual_flags, need = 8;
    for (u32 k = 1; k <= 0x20; k <<= 1) if (f & k && k != 4) need += k == 1 ? 8 : 4;
    if (hd.n < need) return 0;
    if (f & 1) { if (be32(hd.p + o)) return 0; base = be32(hd.p + o + 4); o += 8; }
    if (f & 2) o += 4;
    if (f & 8) { length = be32(hd.p + o); o += 4; }
    if (f & 0x10) { size = be32(hd.p + o); o += 4; }
    if (f & 0x20) flags = be32(hd.p + o);
    u64 dts = 0;
    if (time.p && time.n >= 8) dts = time.p[0] == 1 && time.n >= 12 ? be64(time.p + 4) : be32(time.p + 4);
    if (dts >> 50 && (0 - dts) >> 50) return 0;        /* go-vod's sound begins a little below 0 */
    u32 place = base;
    while (next_box(&b, type, &r)) if (!memcmp(type, "trun", 4) && !run(t, r, &place, base, &dts, length, size, flags)) return 0;
    end = place;
  }
  return 1;
}

/* ---- h264 ---- */
static u32 part(const u8 *p, u32 n, u32 size)          /* the length in front of a part; 0xFFFFFFFF: it does not fit */
{
  u32 k = 0;
  if (n < size) return 0xFFFFFFFFu;
  for (u32 j = 0; j < size; j++) k = k << 8 | p[j];
  return k <= n - size ? k : 0xFFFFFFFFu;
}
u32 mp4_h264(const mp4 *m, const u8 *p, u32 n, int key, u8 *out, u32 room)
{
  static const u8 AUD[6] = { 0, 0, 0, 1, 9, 0xF0 };    /* "a picture begins", as in the streams this decoder is known to play */
  u32 o = sizeof AUD, size = (u32)m->prefix, k;
  int any = 0;
  if (!size || room < sizeof AUD + m->sets_n) return 0;
  for (u32 at = 0; key && at < n; at += size + k) {    /* has it its own sets? */
    if ((k = part(p + at, n - at, size)) == 0xFFFFFFFFu) return 0;
    if (k && (p[at + size] & 31) == 7) key = 0;
  }
  memcpy(out, AUD, sizeof AUD);
  if (key) { memcpy(out + o, m->sets, m->sets_n); o += m->sets_n; }
  for (u32 at = 0; at < n; at += size + k) {
    if ((k = part(p + at, n - at, size)) == 0xFFFFFFFFu) return 0;
    if (!k || (p[at + size] & 31) == 9) continue;
    if (k > room - o || room - o - k < 4) return 0;
    memmove(out + o + 4, p + at + size, k);
    out[o] = out[o + 1] = out[o + 2] = 0; out[o + 3] = 1;      /* now: in the same memory the length stood there */
    o += 4 + k; any = 1;
  }
  return any ? o : 0;
}
