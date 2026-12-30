/* audio.c - see audio.h. What the file says about itself is read here, a piece at a time and never trusted; the frames go to mp3.c or flac.c.
 * Everything big is static: one stream at a time. */
#include "audio.h"
#include "decode.h"

/* ---- arithmetic: the unit's compiler has no 64-bit division ---- */
u64 divide_64(u64 a, u32 b)
{
  u64 q = 0, r = 0;
  if (!b) return 0;
  for (int i = 63; i >= 0; i--) { r = r << 1 | (a >> i & 1); if (r >= b) { r -= b; q |= (u64)1 << i; } }
  return q;
}
static u32 scale(u64 a, u32 b, u32 c) { u64 r = divide_64(a * b, c); return r >> 32 ? 0xFFFFFFFFu : (u32)r; }      /* a * b / c. a below 2^44, b small */
static u32 le16(const u8 *p) { return p[0] | (u32)p[1] << 8; }
static u32 le32(const u8 *p) { return p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

/* ---- which files ---- */
int audio_kind(const char *name, const char *mime)
{
  static const struct { const char *end; int kind; } ENDS[] = { { ".mp3", AUDIO_MP3 }, { ".mpga", AUDIO_MP3 }, { ".flac", AUDIO_FLAC }, { ".fla", AUDIO_FLAC }, { ".wav", AUDIO_WAV }, { ".wave", AUDIO_WAV },
                                                                { ".m4a", AUDIO_AAC }, { ".m4b", AUDIO_AAC }, { ".mp2", AUDIO_NONE }, { ".mp1", AUDIO_NONE } };      /* .mp2 has the mime of .mp3 */
  int dot = -1;
  for (int i = 0; name[i]; i++) if (name[i] == '.') dot = i;
  for (u32 i = 0; dot >= 0 && i < sizeof ENDS / sizeof *ENDS; i++)
    if (!str_find(name + dot, ENDS[i].end) && strlen(name + dot) == strlen(ENDS[i].end)) return ENDS[i].kind;
  if (!str_find(mime, "audio/mpeg") || !str_find(mime, "audio/mp3")) return AUDIO_MP3;
  if (!str_find(mime, "audio/flac") || !str_find(mime, "audio/x-flac")) return AUDIO_FLAC;
  if (!str_find(mime, "audio/wav") || !str_find(mime, "audio/x-wav") || !str_find(mime, "audio/vnd.wave")) return AUDIO_WAV;
  if (!str_find(mime, "audio/mp4") || !str_find(mime, "audio/x-m4a")) return AUDIO_AAC;
  return AUDIO_NONE;
}

/* ---- the bytes: `in` holds what has come and is not used yet ---- */
static u8 in[32768];
static u32 in_at, in_n, in_file;                       /* in_file: the place in the file of in[in_at] */
static audio_read source;
static void *ctx;
static int over, stopped;                              /* over: the end of the file */

static u32 have(u32 n)                                 /* tries to have n bytes at in + in_at; gives how many there are */
{
  if (n > sizeof in) n = sizeof in;
  if (in_at + n > sizeof in) { memmove(in, in + in_at, in_n - in_at); in_n -= in_at; in_at = 0; }
  while (in_n - in_at < n && !over && !stopped) {
    int k = source(ctx, in + in_n, (u32)sizeof in - in_n);
    if (k < 0) stopped = 1; else if (!k) over = 1; else in_n += (u32)k;
  }
  return in_n - in_at;
}
static void use(u32 n) { in_at += n; in_file += n; }
static int skip(u32 n)                                 /* 0: the file is shorter */
{
  while (n) {
    u32 k = have(1);
    if (!k) return 0;
    if (k > n) k = n;
    use(k); n -= k;
  }
  return 1;
}

/* ---- what is known of the file; audio_seek needs it after audio_play is over ---- */
static struct {
  int kind, bytes_per, bits, is_float;                 /* wav: bytes of one sample of every channel */
  int channels;                                        /* as in the file; info has what is given out */
  u32 rate, size, first, length;                       /* rate: as in the file; first: the byte where the sound begins */
  u32 data;                                            /* bytes of sound */
  int has_toc; u8 toc[100];                            /* mp3, "Xing": where each percent is, in 1/256 of the bytes */
  u8 head[FLAC_HEAD];
  int points; struct { u32 ms, at; } point[600];       /* flac: the seek table */
} known;

/* ---- words ---- */
static int letter(char *to, int n, int cap, u32 c)     /* one more, in UTF-8. -1: full, and not half a letter is added */
{
  if (c < 32 || (c >= 127 && c < 160)) c = ' ';
  if ((c >= 0xD800 && c < 0xE000) || c > 0x10FFFF) c = 0xFFFD;
  if (c == ' ' && (!n || to[n - 1] == ' ')) return n;
  int k = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
  if (n + k >= cap) return -1;
  if (k == 1) to[n] = (char)c;
  else for (int i = k - 1; i >= 0; i--, c >>= 6) to[n + i] = (char)(i ? 0x80 | (c & 63) : (0xF00u >> k & 0xFFu) | c);
  return n + k;
}
static u32 utf8(const u8 *p, u32 n, u32 *used)         /* a letter, or 0xFFFFFFFF if this is no UTF-8 */
{
  u32 c = p[0], k = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : 9;
  *used = 1;
  if (!k) return c;
  if (k > 3 || k >= n) return 0xFFFFFFFFu;
  c &= 0x3Fu >> k;
  for (u32 i = 1; i <= k; i++) { if ((p[i] & 0xC0) != 0x80) return 0xFFFFFFFFu; c = c << 6 | (p[i] & 63u); }
  if ((k == 2 && c < 0x800) || (k == 3 && c < 0x10000)) return 0xFFFFFFFFu;
  *used = k + 1;
  return c;
}
void audio_words(char *to, int cap, const u8 *p, u32 n, int code)
{
  int o = (int)strlen(to), big = code == WORDS_UTF16BE, apart = o > 0;
  u32 i = 0, k;
  if (code == WORDS_LATIN) {                           /* many programs write UTF-8 and say it is Latin */
    int high = 0, good = 1;
    for (u32 j = 0; j < n; j += k) { if (p[j] > 127) high = 1; if (utf8(p + j, n - j, &k) == 0xFFFFFFFFu) { good = 0; break; } }
    if (high && good) code = WORDS_UTF8;
  }
  while (i < n) {
    u32 c = p[i], used = 1;
    if (code == WORDS_UTF8) { c = utf8(p + i, n - i, &used); if (c == 0xFFFFFFFFu) c = 0xFFFD; }
    else if (code != WORDS_LATIN) {
      if (n - i < 2) break;
      used = 2;
      c = big ? (u32)p[i] << 8 | p[i + 1] : le16(p + i);
      if (c == 0xFFFE) { big = !big; i += 2; continue; }
      if (c >= 0xD800 && c < 0xDC00 && n - i >= 4) {
        u32 d = big ? (u32)p[i + 2] << 8 | p[i + 3] : le16(p + i + 2);
        if (d >= 0xDC00 && d < 0xE000) { c = 0x10000 + ((c & 0x3FF) << 10 | (d & 0x3FF)); used = 4; }
      }
    }
    i += used;
    if (c == 0xFEFF) continue;                         /* the mark in front */
    if (!c) { apart = o > 0; continue; }
    if (apart && c > 32) { if (o + 3 >= cap) break; to[o++] = ','; to[o++] = ' '; apart = 0; }
    int at = letter(to, o, cap, c);
    if (at < 0) break;
    o = at;
  }
  while (o && (to[o - 1] == ' ' || to[o - 1] == ',')) o--;
  to[o] = 0;
}

/* ---- ID3v2 in front of the file ---- */
static u32 tag_left;                                   /* bytes of the tag as they are in the file */
static int tag_unsync, tag_ff;                         /* "ff 00" stands for "ff" */
static int tag_byte(void)
{
  for (;;) {
    if (!tag_left || !have(1)) return -1;
    int c = in[in_at];
    use(1); tag_left--;
    int drop = tag_unsync && tag_ff && !c;
    tag_ff = c == 0xFF;
    if (!drop) return c;
  }
}
static int tag_bytes(u8 *to, u32 n) { for (u32 i = 0; i < n; i++) { int c = tag_byte(); if (c < 0) return 0; if (to) to[i] = (u8)c; } return 1; }
static int tag_skip(u32 n)
{
  if (tag_unsync) return tag_bytes(0, n);
  if (n > tag_left) return 0;
  tag_left -= n;
  return skip(n);
}
static u32 seven(const u8 *p) { return (u32)(p[0] & 127) << 21 | (u32)(p[1] & 127) << 14 | (u32)(p[2] & 127) << 7 | (p[3] & 127); }
static int id3(audio_info *info)                       /* 1: there was one, and it is behind us */
{
  static u8 text[1024];
  if (have(10) < 10 || memcmp(in + in_at, "ID3", 3) || in[in_at + 3] < 2 || in[in_at + 3] > 4) return 0;
  const u8 *p = in + in_at;
  int version = p[3], flags = p[5];
  tag_left = seven(p + 6);
  u32 end = in_file + 10 + tag_left + (version == 4 && flags & 0x10 ? 10 : 0);
  use(10);
  tag_unsync = flags & 0x80 && version < 4; tag_ff = 0;      /* 2.4 says it for each frame */
  u8 h[10];
  if (flags & 0x40 && version == 2) tag_left = 0;      /* packed in a way that was never written down */
  else if (flags & 0x40 && tag_bytes(h, 4)) { u32 n = version == 4 ? seven(h) : be32(h); tag_skip(version < 4 ? n : n > 4 ? n - 4 : 0); }
  u32 head = version == 2 ? 6 : 10, id = version == 2 ? 3 : 4;
  while (tag_left > head && tag_bytes(h, head) && h[0]) {
    u32 n = version == 2 ? (u32)h[3] << 16 | (u32)h[4] << 8 | h[5] : version == 4 && !((h[4] | h[5] | h[6] | h[7]) & 0x80) ? seven(h + 4) : be32(h + 4);
    int how = version == 2 ? 0 : h[9], packed = how & (version == 4 ? 0x0C : 0xC0);
    char *to = !memcmp(h, version == 2 ? "TT2" : "TIT2", id) ? info->title : !memcmp(h, version == 2 ? "TP1" : "TPE1", id) ? info->artist : !memcmp(h, version == 2 ? "TAL" : "TALB", id) ? info->album : 0;
    if (n > tag_left) break;
    if (!to || packed || to[0] || n < 2) { if (!tag_skip(n)) break; continue; }
    u32 before = version == 4 ? !!(how & 0x40) + (how & 1 ? 4u : 0u) : !!(how & 0x20);      /* the group's number, and the length once more */
    u32 k = n < sizeof text ? n : (u32)sizeof text, m = k;
    if (!tag_bytes(text, k)) break;
    if (version == 4 && how & 2) { m = before; for (u32 i = before; i < k; i++) if (i == before || text[i] || text[i - 1] != 0xFF) text[m++] = text[i]; }
    if (before + 1 < m && text[before] <= WORDS_UTF8) audio_words(to, 100, text + before + 1, m - before - 1, text[before]);
    if (!tag_skip(n - k)) break;
  }
  if (end > in_file) skip(end - in_file);
  return 1;
}

/* ---- giving it out: at most two channels and 48 kHz, which is what src/sound.c takes ---- */
#define PIECE 1024                                     /* samples of each channel at a time */
static struct { audio_got got; u32 from; int sum[2], summed, any; } give;

static void two_of(const short *s, int channels, int *l, int *r)      /* the order is that of flac and wav */
{
  int a = s[0], b = s[1], c = channels == 3 || channels >= 5 ? s[2] : 0, left = 0, right = 0;
  if (channels == 4) { left = s[2]; right = s[3]; }
  else if (channels == 5) { left = s[3]; right = s[4]; }
  else if (channels == 6) { left = s[4]; right = s[5]; }
  else if (channels == 7) { left = (s[5] + s[4]) / 2; right = (s[6] + s[4]) / 2; }
  else if (channels == 8) { left = (s[4] + s[6]) / 2; right = (s[5] + s[7]) / 2; }
  int all = channels >= 5 ? 24 : 17;                   /* never louder than the loudest */
  *l = (a * 10 + c * 7 + left * 7) / all; *r = (b * 10 + c * 7 + right * 7) / all;
}
/* n samples of each channel, the first of which is number `at` of the file. 0: stop */
static int emit(short *s, u32 n, u64 at)
{
  int channels = known.channels, out = channels > 1 ? 2 : 1, every = (int)((known.rate + 47999) / 48000);
  if (at >> 40) return 1;                              /* a damaged number: no file is that long */
  if (give.from) {                                     /* what comes before the wanted place is dropped */
    u32 ms = scale(at, 1000, known.rate);
    if (ms < give.from) {
      u32 gone = scale(give.from - ms, known.rate, 1000);
      if (gone >= n) return 1;
      s += gone * (u32)channels; n -= gone; at += gone;
    }
    give.from = 0;
  }
  give.any = 1;
  if (channels <= 2 && every == 1) return give.got(ctx, s, (int)n, channels, (int)known.rate, scale(at, 1000, known.rate));
  u32 k = 0, from = 0;
  for (u32 i = 0; i < n; i++) {                        /* in place: it never gets longer */
    const short *p = s + i * (u32)channels;
    int l = p[0], r = channels > 1 ? p[1] : 0;
    if (channels > 2) two_of(p, channels, &l, &r);
    if (!k && !give.summed) from = i;
    give.sum[0] += l; give.sum[1] += r;
    if (++give.summed < every) continue;
    s[k * (u32)out] = (short)(give.sum[0] / every);
    if (out == 2) s[k * 2 + 1] = (short)(give.sum[1] / every);
    k++; give.summed = give.sum[0] = give.sum[1] = 0;
  }
  return !k || give.got(ctx, s, (int)k, out, (int)known.rate / every, scale(at + from, 1000, known.rate));
}
static int format(u32 channels, u32 rate, audio_info *info)      /* 0: nothing that can be given out */
{
  if (channels < 1 || channels > 8 || rate < 4000 || rate > 400000) return 0;
  known.channels = (int)channels; known.rate = rate;
  info->channels = channels > 1 ? 2 : 1; info->rate = rate / ((rate + 47999) / 48000);
  return 1;
}
static void length(u32 ms, audio_info *info) { known.length = info->length = ms; }

/* ---- mp3 ---- */
static const short KBPS[2][15] = { { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 }, { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 } };
static u32 kbps_of(const u8 *p) { return p[2] >> 4 < 15 ? (u32)KBPS[!(p[1] & 8)][p[2] >> 4] : 0; }      /* 0: "free", or none */
static int summary(const u8 *p, u32 n, u32 samples, audio_info *info)      /* the first frame may be no sound but tell of the whole. 1: it does */
{
  u32 side = p[1] & 8 ? (p[3] >> 6 == 3 ? 17 : 32) : (p[3] >> 6 == 3 ? 9 : 17), frames = 0;
  if (n > 4 + side + 8 && (!memcmp(p + 4 + side, "Xing", 4) || !memcmp(p + 4 + side, "Info", 4))) {
    u32 flags = be32(p + 8 + side), at = 12 + side;
    if (flags & 1 && n - at >= 4) { frames = be32(p + at); at += 4; }
    if (flags & 2 && n - at >= 4) { u32 b = be32(p + at); at += 4; if (b > 1000 && b < known.data) known.data = b; }
    if (flags & 4 && n - at >= 100) { memcpy(known.toc, p + at, 100); known.has_toc = 1; }
  } else if (n > 54 && !memcmp(p + 36, "VBRI", 4)) frames = be32(p + 50);
  else return 0;
  if (frames) length(scale((u64)frames * samples, 1000, known.rate), info);
  return 1;
}
static int play_mp3(u32 at, u32 from, audio_info *info)
{
  static short pcm[2304];
  mp3_info f;
  u32 lost = 0, frames = 0, bytes = 0, first_kbps = 0;
  u64 pos = at ? divide_64((u64)from * known.rate, 1000) : 0;
  int found = at != 0, whole = 0, mixed = 0;           /* whole: nothing told the length */
  mp3_begin();
  for (;;) {
    u32 k = have(16384);                               /* several frames: it looks at the next ones to be sure of one */
    if (stopped) return 0;
    if (!k) break;
    int n = mp3_frame(in + in_at, k, pcm, &f);
    if (f.bytes <= 0 || (u32)f.bytes > k) {            /* no frame in all this */
      if (over) break;
      u32 most = k > 4096 ? k - 4096 : k;
      use(most); lost += most;
      if (!give.any && lost > 1u << 18) return -1;
      continue;
    }
    if (f.offset < 0 || f.offset + 4 > f.bytes) { use((u32)f.bytes); continue; }
    const u8 *p = in + in_at + f.offset;
    u32 one = (u32)(f.bytes - f.offset), samples = p[1] & 8 ? 1152 : 576;
    if (!found) {
      if (!format((u32)f.channels, (u32)f.rate, info)) return -1;
      found = 1;
      known.first = in_file + (u32)f.offset;
      known.data = known.size > known.first ? known.size - known.first : 0;
      if (summary(p, one, samples, info)) { use((u32)f.bytes); mp3_begin(); whole = !known.length; first_kbps = whole ? kbps_of(p) : 0; continue; }
      if ((first_kbps = kbps_of(p))) { length(scale(known.data, 8, first_kbps), info); whole = 1; }
    }
    if (whole) {                                       /* the more of the file is seen, the better its length is known */
      u32 rate = kbps_of(p);
      frames++; bytes += one;
      if (rate && rate != first_kbps) mixed = 1;
      if (mixed && frames % 64 == 0 && frames < 1u << 20) length(scale(known.data, scale(frames, samples * 1000, known.rate), bytes), info);
    }
    int fits = (u32)f.rate == known.rate && f.channels > 0;
    if (n > 0 && fits && f.channels != known.channels) {      /* it may change on the way */
      if (known.channels == 2) for (int i = n - 1; i >= 0; i--) pcm[2 * i] = pcm[2 * i + 1] = pcm[i];
      else for (int i = 0; i < n; i++) pcm[i] = (short)((pcm[2 * i] + pcm[2 * i + 1]) / 2);
    }
    use((u32)f.bytes);
    if (!fits) continue;                               /* rubbish that looks like a frame */
    if (n > 0 && !emit(pcm, (u32)n, pos)) return 0;
    pos += n > 0 ? (u32)n : samples;
  }
  return stopped ? 0 : give.any || give.from ? 1 : -1;
}

/* ---- flac ---- */
static short pcm[PIECE * 8];
static u32 flac_took;                                  /* bytes it has had without a frame in them */
static u32 flac_bytes(u8 *p, u32 n)
{
  u32 k = 0;
  if (flac_took > 4u << 20) return 0;                  /* no frame is that large */
  while (k < n) {
    u32 h = have(1);
    if (!h) break;
    if (h > n - k) h = n - k;
    memcpy(p + k, in + in_at, h);
    use(h); k += h;
  }
  flac_took += k;
  return k;
}
static u32 take_le32(u32 *n)                           /* out of a block with n bytes left; 0xFFFFFFFF: it is over */
{
  if (*n < 4 || have(4) < 4) { *n = 0; return 0xFFFFFFFFu; }
  u32 v = le32(in + in_at);
  use(4); *n -= 4;
  return v;
}
static void comments(u32 n, audio_info *info)          /* a block of n bytes, "TITLE=..." in it */
{
  static const struct { const char *name; u32 n; } KEYS[3] = { { "title=", 6 }, { "artist=", 7 }, { "album=", 6 } };
  u32 l = take_le32(&n);                               /* who made it */
  if (l > n || !skip(l)) return;
  n -= l;
  for (u32 count = take_le32(&n); count && n; count--) {
    if ((l = take_le32(&n)) > n) return;
    u32 k = l < 1024 ? l : 1024;
    if (have(k) < k) return;
    const u8 *p = in + in_at;
    for (int i = 0; i < 3; i++) {
      u32 j = 0;
      while (j < KEYS[i].n && j < k && (p[j] | 32) == (KEYS[i].name[j] | 32)) j++;
      char *to = i == 0 ? info->title : i == 1 ? info->artist : info->album;
      if (j == KEYS[i].n && k > j && (i == 1 || !to[0])) audio_words(to, 100, p + j, k - j, WORDS_UTF8);
    }
    if (!skip(l)) return;
    n -= l;
  }
}
static int flac_head(audio_info *info)
{
  use(4);
  for (int i = 0, last = 0; !last; i++) {
    if (have(4) < 4) return 0;
    const u8 *p = in + in_at;
    int type = p[0] & 127;
    u32 n = (u32)p[1] << 16 | (u32)p[2] << 8 | p[3];
    last = p[0] >> 7;
    if (!i && (type || n != 34)) return 0;
    use(4);
    u32 end = in_file + n;
    if (!i) {
      if (have(34) < 34) return 0;
      p = in + in_at;
      memcpy(known.head, "fLaC\x80\0\0\x22", 8); memcpy(known.head + 8, p, 34);
      u32 rate = (u32)p[10] << 12 | (u32)p[11] << 4 | p[12] >> 4, least = (u32)p[0] << 8 | p[1], most = (u32)p[2] << 8 | p[3];
      if (!format((p[12] >> 1 & 7u) + 1, rate, info) || least < 16 || most < least) return 0;      /* the sizes of its blocks */
      length(scale((u64)(p[13] & 15) << 32 | be32(p + 14), 1000, rate), info);
    } else if (type == 4) comments(n, info);
    else if (type == 3) {
      u32 count = n / 18, step = count / 600 + 1;
      for (u32 k = 0; k < count && have(18) >= 18; k++, use(18)) {
        p = in + in_at;
        if (k % step || p[0] || p[8] || p[9] || p[10] || p[11] || known.points == 600) continue;      /* a place that is not used yet, or past 4 GB */
        u32 ms = scale((u64)be32(p) << 32 | be32(p + 4), 1000, known.rate), to = be32(p + 12);
        if (known.points && (ms <= known.point[known.points - 1].ms || to <= known.point[known.points - 1].at)) continue;
        known.point[known.points].ms = ms; known.point[known.points++].at = to;
      }
    }
    if (stopped || in_file > end || !skip(end - in_file)) return 0;      /* a picture may be several MB: it goes by */
  }
  known.first = in_file;
  known.data = known.size > in_file ? known.size - in_file : 0;
  return 1;
}
static int play_flac(void)
{
  u64 at = 0;
  u32 n;
  int went = 1;
  flac_took = 0;
  if (!flac_begin(known.head, flac_bytes)) return stopped ? 0 : -1;
  while (went && (n = flac_frames(pcm, PIECE, &at))) { flac_took = 0; went = !stopped && emit(pcm, n, at); }
  flac_end();
  return stopped || !went ? 0 : give.any || give.from ? 1 : -1;
}

/* ---- wav ---- */
static int wav_head(audio_info *info)
{
  int formatted = 0;
  use(12);
  while (have(8) >= 8) {
    const u8 *p = in + in_at;
    u32 n = le32(p + 4);
    int is_data = !memcmp(p, "data", 4), is_words = !memcmp(p, "LIST", 4), is_format = !memcmp(p, "fmt ", 4);
    use(8);
    u32 end = in_file + n;
    if (is_data) {
      if (!formatted) return 0;
      u32 left = known.size > in_file ? known.size - in_file : 0;
      known.first = in_file;
      known.data = !n || n > left ? left : n;          /* a recorder that lost its power has not filled it in */
      length(scale(known.data / (u32)known.bytes_per, 1000, known.rate), info);
      return 1;
    }
    if (end < in_file) return 0;
    if (is_format && n >= 16) {
      u32 k = n < 40 ? n : 40;
      if (have(k) < k) return 0;
      p = in + in_at;
      u32 tag = le16(p), channels = le16(p + 2), bits = le16(p + 14);
      if (tag == 0xFFFE && k >= 26) tag = le16(p + 24);
      if (!(tag == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) && !(tag == 3 && bits == 32)) return 0;
      if (!format(channels, le32(p + 4), info) || le16(p + 12) != channels * bits / 8) return 0;
      known.bits = (int)bits; known.is_float = tag == 3; known.bytes_per = (int)(channels * bits / 8);
      formatted = 1;
    } else if (is_words && n >= 4 && have(4) >= 4 && !memcmp(in + in_at, "INFO", 4)) {
      use(4);
      while (end - in_file >= 8 && have(8) >= 8) {
        p = in + in_at;
        u32 m = le32(p + 4);
        char *to = !memcmp(p, "INAM", 4) ? info->title : !memcmp(p, "IART", 4) ? info->artist : !memcmp(p, "IPRD", 4) ? info->album : 0;
        use(8);
        if (m > end - in_file) break;
        u32 k = m < 512 ? m : 512;
        if (to && !to[0] && have(k) >= k) audio_words(to, 100, in + in_at, k, WORDS_LATIN);
        if (m & 1 && m < end - in_file) m++;
        if (!skip(m)) return 0;
      }
    }
    if (in_file > end || !skip(end - in_file) || (n & 1 && !skip(1))) return 0;
  }
  return 0;
}
static short from_float(u32 b)                         /* the bits of a float, times 32768 */
{
  int e = (int)(b >> 23 & 255) - 127 + 15;
  u32 m = (b & 0x7FFFFF) | 0x800000, v = e < -1 ? 0 : e >= 15 ? 32768 : ((m >> (22 - e)) + 1) >> 1;
  if ((b >> 23 & 255) == 255 && b & 0x7FFFFF) v = 0;   /* not a number */
  if (b >> 31) return (short)-(int)v;
  return (short)(v > 32767 ? 32767 : v);
}
static int play_wav(u32 at)
{
  u32 one = (u32)known.bytes_per, step = (u32)known.bits / 8, left = known.data;
  u64 pos = 0;
  if (at) { u32 gone = at - known.first; left = gone < left ? left - gone : 0; pos = gone / one; }
  while (left >= one) {
    u32 k = have(one) / one;
    if (stopped) return 0;
    if (!k) break;
    if (k > PIECE) k = PIECE;
    if (k > left / one) k = left / one;
    const u8 *p = in + in_at;
    for (u32 i = 0; i < k * (u32)known.channels; i++, p += step)
      pcm[i] = step == 1 ? (short)((p[0] - 128) * 256) : known.is_float ? from_float(le32(p)) : (short)le16(p + step - 2);
    use(k * one); left -= k * one;
    if (!emit(pcm, k, pos)) return 0;
    pos += k;
  }
  return stopped ? 0 : give.any || give.from ? 1 : -1;
}

/* ---- all of them ---- */
int audio_play(int kind, audio_read read, audio_got got, void *c, u32 file_size, u32 at, u32 from, audio_info *info)
{
  source = read; ctx = c;
  in_at = in_n = 0; in_file = at; over = stopped = 0;
  memset(&give, 0, sizeof give);
  give.got = got; give.from = from;
  if (at) {
    if (!known.rate || known.size != file_size || at < known.first) return -1;      /* nothing is known of this one */
    kind = known.kind;
    if (kind == AUDIO_MP3) give.from = 0;              /* its frames do not say where they are: it is taken for the place */
  } else {
    memset(&known, 0, sizeof known); memset(info, 0, sizeof *info);
    known.size = file_size;
    while (id3(info)) {}
    u32 n = have(12);
    if (stopped) return 0;
    /* what it is, not what it is called */
    if (n >= 12 && !memcmp(in + in_at, "fLaC", 4)) kind = AUDIO_FLAC;
    else if (n >= 12 && !memcmp(in + in_at, "RIFF", 4) && !memcmp(in + in_at + 8, "WAVE", 4)) kind = AUDIO_WAV;
    else if (kind != AUDIO_MP3) return -1;
    known.kind = kind;
    if ((kind == AUDIO_FLAC && !flac_head(info)) || (kind == AUDIO_WAV && !wav_head(info))) { known.rate = 0; return stopped ? 0 : -1; }
  }
  return kind == AUDIO_MP3 ? play_mp3(at, from, info) : kind == AUDIO_FLAC ? play_flac() : play_wav(at);
}

u32 audio_seek(int kind, u32 file_size, u32 ms, const audio_info *info)
{
  (void)kind;
  if (!ms || !info->rate || !known.rate || known.size != file_size || info->length != known.length || !known.data || !known.length) return 0;
  if (ms > known.length) ms = known.length;
  if (known.kind == AUDIO_WAV) return known.first + scale(ms, known.rate, 1000) * (u32)known.bytes_per;
  u32 at = 0, part = scale((u64)ms << 16, 1, known.length);      /* of the whole, in 1/65536 */
  if (known.kind == AUDIO_MP3 && known.has_toc) {
    u32 p = part * 100, i = p >> 16, a = i > 99 ? 256 : known.toc[i], b = i > 98 ? 256 : known.toc[i + 1];
    if (b < a) b = a;
    at = scale((a << 16) + (b - a) * (p & 0xFFFF), known.data >> 8, 65536);
  } else if (known.kind == AUDIO_FLAC && known.points) {
    for (int i = 0; i < known.points && known.point[i].ms <= ms; i++) at = known.point[i].at;
  } else {
    if (known.kind == AUDIO_FLAC) part -= part / 32;   /* rather too early: its frames say where they are, and what is too much is dropped */
    at = scale(known.data, part, 65536);
  }
  if (at >= known.data) at = known.data - 1;
  return known.first + at;
}
