/* photo.c - see photo.h. Of the 8x8 points of a block only 4x4, 2x2 or one are made, each the middle of those it stands for: that is quick, too. */
#include "photo.h"
#include "os.h"

typedef struct { u8 value[256]; int first[17], most[17], at[17]; u8 look[256], size[256]; } huff;      /* codes of n bits go from first[n] to most[n] (-1: none), the values from at[n] on. look: 1 + value's place, for codes up to 8 bits */
typedef struct { int id, h, v, q, dc, ac, last, stride, rows; u8 *p; } part;
typedef struct {
  int (*read)(void *, u32, u8 *, u32); void *arg;
  u32 at, n, i; int gone;                              /* the piece of the file in buf ends at `at` */
  u32 bits; int have, marker, over;                    /* marker: met inside the picture, only zeros from there on. over: how many bytes of them */
  huff dc[4], ac[4];
  u16 quant[4][64];
  part c[3];
  int w, h, parts, hmax, vmax, restart, turn, side;    /* side: points that are made of the 8 of a block */
  float wave[8][8];                                    /* [point][frequency] */
  float in[64];
  u8 exif[2048];
  u8 buf[32768];
} photo;
static const u8 ZIGZAG[64] = { 0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63 };

static int byte(photo *j)
{
  if (j->i >= j->n) {
    int k = j->gone ? 0 : j->read(j->arg, j->at, j->buf, sizeof j->buf);
    if (k <= 0 || k > (int)sizeof j->buf) { j->gone = 1; j->i = j->n = 0; return -1; }
    j->at += (u32)k; j->n = (u32)k; j->i = 0;
  }
  return j->buf[j->i++];
}
static int two(photo *j) { int a = byte(j), b = byte(j); return a < 0 || b < 0 ? -1 : a << 8 | b; }
static void skip(photo *j, u32 n)
{
  u32 k = j->n - j->i;
  if (n <= k) { j->i += n; return; }
  n -= k; j->i = j->n;
  if (n > 0xF0000000 - j->at) j->gone = 1; else j->at += n;
}
static int table(photo *j, huff *t)                    /* gives the bytes it took, 0: damaged */
{
  int count[17], all = 0, code = 0;
  for (int n = 1; n <= 16; n++) { count[n] = byte(j); if (count[n] < 0) return 0; all += count[n]; }
  if (all > 256) return 0;
  for (int k = 0; k < all; k++) { int b = byte(j); if (b < 0) return 0; t->value[k] = (u8)b; }
  memset(t->look, 0, sizeof t->look);
  for (int n = 1, k = 0; n <= 16; n++, code <<= 1) {
    t->first[n] = code; t->at[n] = k; t->most[n] = count[n] ? code + count[n] - 1 : -1;
    if (code + count[n] > 1 << n) return 0;            /* more codes than there can be */
    if (n <= 8) for (int c = 0; c < count[n]; c++) for (int l = 0; l < 1 << (8 - n); l++) { int s = (code + c) << (8 - n) | l; if (k + c < 255) { t->look[s] = (u8)(1 + k + c); t->size[s] = (u8)n; } }
    code += count[n]; k += count[n];
  }
  return 17 + all;
}

static void fill(photo *j)                             /* to at least 25 bits */
{
  while (j->have <= 24) {
    int b = 0;
    if (!j->marker) {
      b = byte(j);
      if (b < 0) { j->marker = 0xD9; b = 0; }
      if (b == 0xFF) {
        int m = byte(j);
        while (m == 0xFF) m = byte(j);
        if (m) { j->marker = m < 0 ? 0xD9 : m; b = 0; }
      }
    }
    if (j->marker) j->over++;
    j->bits |= (u32)b << (24 - j->have); j->have += 8;
  }
}
static int symbol(photo *j, const huff *t)
{
  if (j->have < 16) fill(j);
  int s = t->look[j->bits >> 24], n = s ? t->size[j->bits >> 24] : 0, v = s ? t->value[s - 1] : -1;
  for (int k = 1; k <= 16 && !n; k++) { int c = (int)(j->bits >> (32 - k)); if (t->most[k] >= 0 && c >= t->first[k] && c <= t->most[k]) { n = k; v = t->value[(t->at[k] + c - t->first[k]) & 255]; } }
  j->bits <<= n; j->have -= n;
  return v;
}
static int number(photo *j, int n)                     /* n bits as JPEG writes a number: the lower half stands for what is below 0 */
{
  if (n < 1 || n > 15) return 0;
  if (j->have < n) fill(j);
  int v = (int)(j->bits >> (32 - n));
  j->bits <<= n; j->have -= n;
  return v < 1 << (n - 1) ? v - (1 << n) + 1 : v;
}
static int block(photo *j, part *c, u8 *out)           /* 0: damaged */
{
  const u16 *q = j->quant[c->q];
  int s = symbol(j, &j->dc[c->dc]), side = j->side, more = 0;
  if (s < 0) return 0;
  c->last += number(j, s);
  if (c->last > 65535 || c->last < -65535) c->last = 0;
  memset(j->in, 0, sizeof j->in);
  j->in[0] = (float)(c->last * q[0]);
  for (int k = 1; k < 64; k++) {
    s = symbol(j, &j->ac[c->ac]);
    if (s < 0) return 0;
    if (!(s & 15)) { if (s != 0xF0) break; k += 15; continue; }
    k += s >> 4;
    int v = number(j, s & 15);
    if (k > 63) return 0;
    j->in[ZIGZAG[k]] = (float)(v * q[k]);
    more = 1;
  }
  float mid[8][8];
  if (more) for (int v = 0; v < 8; v++) for (int x = 0; x < side; x++) { float a = 0; const float *in = j->in + v * 8, *w = j->wave[x]; for (int u = 0; u < 8; u++) a += in[u] * w[u]; mid[v][x] = a; }
  for (int y = 0; y < side; y++) for (int x = 0; x < side; x++) {
    float a = 0;
    if (more) for (int v = 0; v < 8; v++) a += mid[v][x] * j->wave[y][v]; else a = j->in[0] / 8;
    int r = (int)(a + 128.5f);
    out[y * c->stride + x] = (u8)(r < 0 ? 0 : r > 255 ? 255 : r);
  }
  return 1;
}
static u32 number_of(const u8 *p, int n, int little) { u32 v = 0; for (int i = 0; i < n; i++) v |= (u32)p[i] << 8 * (little ? i : n - 1 - i); return v; }
static int upright(const u8 *p, u32 n)                 /* the orientation of an EXIF block, 1 to 8 */
{
  if (n < 20 || memcmp(p, "Exif\0", 6)) return 1;
  p += 6; n -= 6;
  int little = p[0] == 'I';
  u32 at = number_of(p + 4, 4, little);
  if (at > n - 2) return 1;
  u32 many = number_of(p + at, 2, little);
  for (u32 k = 0; k < many && at + 2 + 12 * k + 12 <= n; k++) { const u8 *e = p + at + 2 + 12 * k; if (number_of(e, 2, little) == 0x112) { u32 v = number_of(e + 8, 2, little); return v >= 1 && v <= 8 ? (int)v : 1; } }
  return 1;
}
static void waves(photo *j)
{
  static const float COS[9] = { 1, 0.98078528f, 0.92387953f, 0.83146961f, 0.70710678f, 0.55557023f, 0.38268343f, 0.19509032f, 0 };      /* of k * pi / 16: there is no libm on the unit */
  int each = 8 / j->side;
  for (int x = 0; x < j->side; x++) for (int u = 0; u < 8; u++) {
    float a = 0;
    for (int i = 0; i < each; i++) { int k = (2 * (x * each + i) + 1) * u % 32; if (k > 16) k = 32 - k; a += k > 8 ? -COS[16 - k] : COS[k]; }
    j->wave[x][u] = a / (float)each * (u ? 0.5f : 0.35355339f);
  }
}
static int header(photo *j, int most)                  /* 1: the picture itself comes next */
{
  if (two(j) != 0xFFD8) return 0;
  for (;;) {
    int m = byte(j);
    if (m < 0) return 0;
    if (m != 0xFF) continue;
    while (m == 0xFF) m = byte(j);
    if (m <= 0 || m == 0xD9) return 0;
    if (m == 1 || (m >= 0xD0 && m <= 0xD8)) continue;
    int len = two(j) - 2;
    if (len < 0) return 0;
    if (m == 0xE1 && len > 20) {
      int n = len < (int)sizeof j->exif ? len : (int)sizeof j->exif;
      for (int i = 0; i < n; i++) { int b = byte(j); if (b < 0) return 0; j->exif[i] = (u8)b; }
      if (j->turn == 1) j->turn = upright(j->exif, (u32)n);
      skip(j, (u32)(len - n));
    } else if (m == 0xDB) {
      while (len > 0) {
        int b = byte(j), wide = b >> 4;
        if (b < 0 || wide > 1 || (b & 15) > 3 || (len -= 1 + 64 * (1 + wide)) < 0) return 0;
        for (int k = 0; k < 64; k++) { int v = wide ? two(j) : byte(j); if (v < 0) return 0; j->quant[b & 3][k] = (u16)v; }
      }
    } else if (m == 0xC4) {
      while (len > 0) {
        int b = byte(j), k;
        if (b < 0 || (b & 15) > 3 || b >> 4 > 1 || !(k = table(j, b >> 4 ? &j->ac[b & 3] : &j->dc[b & 3])) || (len -= k) < 0) return 0;
      }
    } else if (m == 0xDD) { if (len != 2) return 0; j->restart = two(j); if (j->restart < 0) return 0; }
    else if (m == 0xC0 || m == 0xC1) {
      if (j->parts || len < 9 || byte(j) != 8) return 0;
      j->h = two(j); j->w = two(j); j->parts = byte(j);
      if (j->h < 1 || j->w < 1 || (j->parts != 1 && j->parts != 3) || len != 6 + 3 * j->parts) return 0;
      for (int i = 0; i < j->parts; i++) {
        part *c = &j->c[i];
        c->id = byte(j); int hv = byte(j); c->q = byte(j);
        if (hv < 0 || c->q < 0 || c->q > 3) return 0;
        c->h = hv >> 4; c->v = hv & 15;
        if (c->h < 1 || c->h > 4 || c->v < 1 || c->v > 4) return 0;
        if (j->parts == 1) c->h = c->v = 1;            /* then the blocks simply follow each other */
        if (c->h > j->hmax) j->hmax = c->h;
        if (c->v > j->vmax) j->vmax = c->v;
      }
      for (int i = 0; i < j->parts; i++) if (j->hmax % j->c[i].h || j->vmax % j->c[i].v) return 0;
      int longest = j->w > j->h ? j->w : j->h;
      j->side = 8;
      while (j->side > 1 && ((longest * j->side + 7) / 8 > most || (j->w * j->side / 8) * (j->h * j->side / 8) > 1200 * 1024)) j->side /= 2;
      int sw = (j->w * j->side + 7) / 8, sh = (j->h * j->side + 7) / 8;
      if (sw > 2048 || sh > 2048 || sw * sh > 1300 * 1024) return 0;
    } else if (m == 0xDA) {
      int n = byte(j);
      if (!j->parts || n != j->parts || len != 4 + 2 * n) return 0;      /* one colour after the other: cameras do not do that */
      for (int i = 0; i < n; i++) {
        int id = byte(j), t = byte(j);
        if (id != j->c[i].id || t < 0 || t >> 4 > 3 || (t & 15) > 3) return 0;
        j->c[i].dc = t >> 4; j->c[i].ac = t & 15;
      }
      skip(j, 3);
      return 1;
    } else if (m >= 0xC2 && m <= 0xCF && m != 0xC8 && m != 0xCC) return 0;      /* progressive and the rarer ones would need all of it in memory */
    else skip(j, (u32)len);
  }
}
u8 *photo_small(int (*read)(void *arg, u32 at, u8 *p, u32 n), void *arg, int most, int *w, int *h)
{
  photo *j = os_alloc(sizeof *j);
  u8 *rgb = 0;
  if (!j) return 0;
  j->read = read; j->arg = arg; j->turn = 1;
  for (int i = 0; i < 4; i++) for (int n = 1; n <= 16; n++) j->dc[i].most[n] = j->ac[i].most[n] = -1;      /* a table that never came has no codes */
  if (!header(j, most)) { os_free(j); return 0; }
  int side = j->side, sw = (j->w * side + 7) / 8, sh = (j->h * side + 7) / 8, mx = (j->w + 8 * j->hmax - 1) / (8 * j->hmax), my = (j->h + 8 * j->vmax - 1) / (8 * j->vmax), ok = 1, left = j->restart;
  for (int i = 0; i < j->parts && ok; i++) {
    part *c = &j->c[i];
    c->stride = mx * c->h * side; c->rows = my * c->v * side;
    c->p = os_alloc((size_t)c->stride * (size_t)c->rows);
    if (c->p) memset(c->p, 128, (size_t)c->stride * (size_t)c->rows); else ok = 0;
  }
  waves(j);
  for (int y = 0, going = 1; y < my && ok && going; y++) for (int x = 0; x < mx && going; x++) {
    if (j->restart && !left) {                         /* everything begins anew here, so damage before it ends */
      j->bits = 0; j->have = 0;
      while (!j->marker) { int b = byte(j); if (b < 0) j->marker = 0xD9; else if (b == 0xFF) { while (b == 0xFF) b = byte(j); if (b) j->marker = b < 0 ? 0xD9 : b; } }
      if ((j->marker & 0xF8) != 0xD0) break;
      j->marker = j->over = 0; left = j->restart;
      for (int i = 0; i < j->parts; i++) j->c[i].last = 0;
    }
    left--;
    for (int i = 0; i < j->parts && going; i++) { part *c = &j->c[i]; for (int b = 0; b < c->h * c->v && going; b++) going = block(j, c, c->p + (y * c->v + b / c->h) * side * c->stride + (x * c->h + b % c->h) * side); }
    if (j->over > 8) going = 0;
    if (!going && j->restart && j->over <= 8) going = 1;      /* on to the next beginning */
  }
  int turned = j->turn >= 5, tw = turned ? sh : sw, th = turned ? sw : sh;
  if (ok) rgb = os_alloc((size_t)tw * (size_t)th * 3);
  if (rgb) for (int y = 0; y < sh; y++) {
    const u8 *l = j->c[0].p + y * j->c[0].stride, *cb = 0, *cr = 0;
    int f = 1, s = 1;
    if (j->parts == 3) { cb = j->c[1].p + y * j->c[1].v / j->vmax * j->c[1].stride; cr = j->c[2].p + y * j->c[2].v / j->vmax * j->c[2].stride; f = j->hmax / j->c[1].h; s = j->hmax / j->c[2].h; }
    int lx = j->hmax / j->c[0].h;
    if (j->c[0].v != j->vmax) l = j->c[0].p + y * j->c[0].v / j->vmax * j->c[0].stride;
    for (int x = 0; x < sw; x++) {
      int a = l[x / lx] << 10, r = a, g = a, b = a;
      if (cb) { int u = cb[x / f] - 128, v = cr[x / s] - 128; r += 1436 * v; g -= 352 * u + 731 * v; b += 1815 * u; }
      r = (r + 512) >> 10; g = (g + 512) >> 10; b = (b + 512) >> 10;
      int ox = j->turn == 3 || j->turn == 4 ? sw - 1 - x : j->turn == 5 || j->turn == 6 ? sh - 1 - y : turned ? y : x, oy = j->turn == 3 || j->turn == 4 ? sh - 1 - y : j->turn == 5 || j->turn == 6 ? x : turned ? sw - 1 - x : y;
      u8 *o = rgb + ((size_t)oy * (size_t)tw + (size_t)ox) * 3;
      o[0] = (u8)(r < 0 ? 0 : r > 255 ? 255 : r); o[1] = (u8)(g < 0 ? 0 : g > 255 ? 255 : g); o[2] = (u8)(b < 0 ? 0 : b > 255 ? 255 : b);
    }
  }
  *w = tw; *h = th;
  for (int i = 0; i < 3; i++) os_free(j->c[i].p);
  os_free(j);
  return rgb;
}
