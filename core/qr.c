/* qr.c - see qr.h. After ISO/IEC 18004: byte mode, versions 1 to 20. Drawing thread only: what it needs is static. */
#include "qr.h"

/* for each version, level M and then L: the check bytes of a block, and the blocks */
static const u8 CHECKS[2][20] = { { 10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26 }, { 7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30, 28, 28 } };
static const u8 BLOCKS[2][20] = { { 1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16 }, { 1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4, 4, 6, 6, 6, 6, 7, 8 } };
#define MOST_BYTES 1085                                /* version 20, with its check bytes */
static u8 grid[QR_MOST * QR_MOST], fixed[QR_MOST * QR_MOST], data[MOST_BYTES], sent[MOST_BYTES];      /* fixed: not data, no mask there */
static int size;

static int all_bytes(int v)                            /* data and check bytes there is room for */
{
  int bits = (16 * v + 128) * v + 64;
  if (v >= 2) { int n = v / 7 + 2; bits -= (25 * n - 10) * n - 55; if (v >= 7) bits -= 36; }
  return bits / 8;
}
static void put(int x, int y, int dark) { if (x >= 0 && y >= 0 && x < size && y < size) { grid[y * size + x] = (u8)(dark != 0); fixed[y * size + x] = 1; } }

static u8 times(u8 a, u8 b)                            /* in GF(256), modulo x^8 + x^4 + x^3 + x^2 + 1 */
{
  int z = 0;
  for (int i = 7; i >= 0; i--) { z = z << 1 ^ (z >> 7) * 0x11D; if (b >> i & 1) z ^= a; }
  return (u8)z;
}
static void checks(const u8 *p, int n, int count, u8 *out)      /* Reed-Solomon */
{
  u8 by[30] = { 0 }, root = 1;
  by[count - 1] = 1;
  for (int i = 0; i < count; i++, root = times(root, 2))
    for (int j = 0; j < count; j++) { by[j] = times(by[j], root); if (j + 1 < count) by[j] ^= by[j + 1]; }
  memset(out, 0, (size_t)count);
  for (int i = 0; i < n; i++) {
    u8 f = p[i] ^ out[0];
    memmove(out, out + 1, (size_t)(count - 1)); out[count - 1] = 0;
    for (int j = 0; j < count; j++) out[j] ^= times(by[j], f);
  }
}

static void finder(int cx, int cy)
{
  for (int y = -4; y <= 4; y++) for (int x = -4; x <= 4; x++) { int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, d = ax > ay ? ax : ay; put(cx + x, cy + y, d != 2 && d != 4); }
}
static void format(int low, int mask)                  /* the level and the mask, twice */
{
  int v = (low ? 1 : 0) << 3 | mask, r = v;            /* L is 01, M is 00 */
  for (int i = 0; i < 10; i++) r = r << 1 ^ (r >> 9) * 0x537;
  v = (v << 10 | r) ^ 0x5412;
#define BIT(i) (v >> (i) & 1)
  for (int i = 0; i < 6; i++) put(8, i, BIT(i));
  put(8, 7, BIT(6)); put(8, 8, BIT(7)); put(7, 8, BIT(8));
  for (int i = 9; i < 15; i++) put(14 - i, 8, BIT(i));
  for (int i = 0; i < 8; i++) put(size - 1 - i, 8, BIT(i));
  for (int i = 8; i < 15; i++) put(8, size - 15 + i, BIT(i));
#undef BIT
  put(8, size - 8, 1);
}
static void patterns(int v)
{
  for (int i = 0; i < size; i++) { put(6, i, i % 2 == 0); put(i, 6, i % 2 == 0); }
  finder(3, 3); finder(size - 4, 3); finder(3, size - 4);
  if (v >= 2) {
    int n = v / 7 + 2, step = (v * 4 + n * 2 + 1) / (n * 2 - 2) * 2, at[7];
    at[0] = 6;
    for (int i = n - 1, p = size - 7; i > 0; i--, p -= step) at[i] = p;
    for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) {
      if ((i == 0 && j == 0) || (i == 0 && j == n - 1) || (i == n - 1 && j == 0)) continue;      /* the finders are there */
      for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) { int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y; put(at[i] + x, at[j] + y, (ax > ay ? ax : ay) != 1); }
    }
  }
  format(0, 0);                                        /* keeps the place */
  if (v >= 7) {
    int r = v;
    for (int i = 0; i < 12; i++) r = r << 1 ^ (r >> 11) * 0x1F25;
    r |= v << 12;
    for (int i = 0; i < 18; i++) { int a = size - 11 + i % 3, b = i / 3; put(a, b, r >> i & 1); put(b, a, r >> i & 1); }
  }
}
static int masked(int m, int x, int y)
{
  switch (m) {
  case 0: return (x + y) % 2 == 0;
  case 1: return y % 2 == 0;
  case 2: return x % 3 == 0;
  case 3: return (x + y) % 3 == 0;
  case 4: return (x / 3 + y / 2) % 2 == 0;
  case 5: return x * y % 2 + x * y % 3 == 0;
  case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
  default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
  }
}
static void mask_all(int m) { for (int y = 0; y < size; y++) for (int x = 0; x < size; x++) if (!fixed[y * size + x]) grid[y * size + x] ^= (u8)masked(m, x, y); }
static int penalty(void)                               /* how hard it is to read: the mask with the least is taken */
{
  int p = 0, dark = 0;
  for (int way = 0; way < 2; way++) for (int a = 0; a < size; a++) {
    int run = 0, last = -1;
    u32 seen = 0;
    for (int b = 0; b < size; b++) {
      int c = way ? grid[b * size + a] : grid[a * size + b];
      if (c == last) { run++; if (run == 5) p += 3; else if (run > 5) p++; } else { run = 1; last = c; }
      seen = (seen << 1 | (u32)c) & 0x7FF;
      if (b >= 10 && (seen == 0x5D0 || seen == 0x05D)) p += 40;      /* like a finder */
      if (!way) dark += c;
    }
  }
  for (int y = 0; y < size - 1; y++) for (int x = 0; x < size - 1; x++) {
    const u8 *g = &grid[y * size + x];
    if (g[0] == g[1] && g[0] == g[size] && g[0] == g[size + 1]) p += 3;
  }
  int off = dark * 20 - size * size * 10;
  if (off < 0) off = -off;
  return p + (off + size * size - 1) / (size * size) * 10 - (off ? 10 : 0);
}

int qr_make(const char *text, u8 out[QR_MOST * QR_MOST])
{
  int n = (int)strlen(text), v = 0, low, room = 0;
  for (low = 0; low < 2; low++) {
    for (v = 1; v <= 20; v++) { room = all_bytes(v) - CHECKS[low][v - 1] * BLOCKS[low][v - 1]; if (n <= room - (v < 10 ? 2 : 3)) break; }      /* the mode and the length take a byte and a half, or two and a half */
    if (v <= 20) break;
  }
  if (low == 2 || n < 1) return 0;
  /* the bits: 4 for the mode, 8 or 16 for the length, the text, 4 zeros; then these two bytes in turn */
  memset(data, 0, sizeof data);
  int at = 0;
#define NIBBLE(x) do { data[at / 2] |= (u8)(at & 1 ? (x) & 15 : ((x) & 15) << 4); at++; } while (0)
  NIBBLE(4);
  if (v >= 10) { NIBBLE(n >> 12); NIBBLE(n >> 8); }
  NIBBLE(n >> 4); NIBBLE(n);
  for (int i = 0; i < n; i++) { u8 c = (u8)text[i]; NIBBLE(c >> 4); NIBBLE(c); }
#undef NIBBLE
  for (int i = at / 2 + 1, k = 0; i < room; i++, k ^= 1) data[i] = k ? 0x11 : 0xEC;
  /* cut into blocks, the last ones a byte longer; sent the first byte of each, the second of each... then the check bytes the same way */
  int blocks = BLOCKS[low][v - 1], each = CHECKS[low][v - 1], total = all_bytes(v), small = room / blocks, longer = room % blocks;
  for (int b = 0, from = 0; b < blocks; b++) {
    int len = small + (b >= blocks - longer);
    u8 c[30];
    checks(data + from, len, each, c);
    for (int i = 0; i < len; i++) sent[i < small ? i * blocks + b : small * blocks + b - (blocks - longer)] = data[from + i];
    for (int i = 0; i < each; i++) sent[room + i * blocks + b] = c[i];
    from += len;
  }
  size = v * 4 + 17;
  memset(grid, 0, sizeof grid); memset(fixed, 0, sizeof fixed);
  patterns(v);
  int bit = 0;                                         /* up and down in pairs of columns, from the right */
  for (int right = size - 1; right >= 1; right -= 2) {
    if (right == 6) right = 5;
    for (int k = 0; k < size; k++) for (int j = 0; j < 2; j++) {
      int x = right - j, y = (right + 1) & 2 ? k : size - 1 - k;
      if (fixed[y * size + x] || bit >= total * 8) continue;
      grid[y * size + x] = sent[bit / 8] >> (7 - bit % 8) & 1; bit++;
    }
  }
  int best = 0, least = 0x7FFFFFFF;
  for (int m = 0; m < 8; m++) { mask_all(m); format(low, m); int p = penalty(); if (p < least) { least = p; best = m; } mask_all(m); }
  mask_all(best); format(low, best);
  memcpy(out, grid, (size_t)(size * size));
  return size;
}
