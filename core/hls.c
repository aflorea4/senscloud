/* hls.c - see media.h. Playlists as go-vod, the transcoder of Nextcloud's Memories app, writes them. */
#include "media.h"
#include "os.h"

static u32 line_end(const char *t, u32 n, u32 i) { while (i < n && t[i] != '\n' && t[i] != '\r') i++; return i; }
static int begins(const char *t, u32 left, const char *what) { u32 k = (u32)strlen(what); return left >= k && !memcmp(t, what, k); }
static int take(char *to, int cap, const char *p, u32 n)      /* 0: it does not fit, or is no plain name */
{
  if (!n || n >= (u32)cap) return 0;
  for (u32 i = 0; i < n; i++) { if (p[i] <= ' ' || p[i] == '"' || p[i] > '~') return 0; to[i] = p[i]; }
  to[n] = 0;
  return to[0] != '/' && str_find(to, "://") < 0 && str_find(to, "..") < 0;      /* only what lies beside the list: our login goes with it */
}
static u32 number(const char *p, u32 n, u32 *i) { u32 v = 0; while (*i < n && p[*i] >= '0' && p[*i] <= '9' && v < 100000000) v = v * 10 + (u32)(p[(*i)++] - '0'); return v; }

int hls_pick(const char *t, u32 n, int most, char *name, int cap)
{
  int best = 0, w = 0, h = 0;                          /* best: the lines of the one picked */
  char one[200];
  for (u32 i = 0, e; i < n; i = e + 1) {
    e = line_end(t, n, i);
    if (begins(t + i, e - i, "#EXT-X-STREAM-INF:")) {
      w = h = 0;
      for (u32 k = i; k + 11 < e; k++) if (!memcmp(t + k, "RESOLUTION=", 11)) { k += 11; w = (int)number(t, e, &k); if (k < e && t[k] == 'x') { k++; h = (int)number(t, e, &k); } break; }
    } else if (e > i && t[i] != '#') {
      int lines = w && h ? w < h ? w : h : str_int(t + i, 0), longer = w > h ? w : h;
      if (!take(one, sizeof one, t + i, e - i)) continue;
      if (!str_find(one, "direct")) { if (!best && lines <= 1088 && longer <= 1920 && h <= 1088) { best = 100000; str_copy(name, cap, one); } continue; }      /* a copy of the original: for a small film there is nothing else, and else it is not wanted */
      if (!lines) lines = 1080;
      if (lines > 1088 || longer > 1920 || h > 1088) continue;      /* more than the decoder takes */
      if (!best || (lines <= most ? best > most || lines > best : lines < best)) { best = lines; str_copy(name, cap, one); }
    }
  }
  return best > 0;
}

int hls_read(hls *h, char *text, u32 n)
{
  u32 cap = 0, ms = 0, length = 0;
  memset(h, 0, sizeof *h);
  h->text = text; h->n = n;
  if (!begins(text, n, "#EXTM3U")) return 0;
  for (u32 i = 0; i + 8 < n; i++) if (text[i] == '#' && begins(text + i, n - i, "#EXTINF:")) cap++;
  if (!cap || cap > 40000 || !(h->part = os_alloc(cap * sizeof *h->part))) return 0;
  for (u32 i = 0, e; i < n; i = e + 1) {
    e = line_end(text, n, i);
    if (begins(text + i, e - i, "#EXTINF:")) {
      u32 k = i + 8, part = 0, tenth = 100;
      length = number(text, e, &k);
      if (length > 3600) return 0;
      if (k < e && text[k] == '.') for (k++; k < e && text[k] >= '0' && text[k] <= '9' && tenth; k++, tenth /= 10) part += tenth * (u32)(text[k] - '0');
      length = length * 1000 + part;
    } else if (begins(text + i, e - i, "#EXT-X-MAP:")) {
      for (u32 k = i; k + 5 < e; k++) if (!memcmp(text + k, "URI=\"", 5)) { u32 z = k += 5; while (z < e && text[z] != '"') z++; if (!take(h->init, sizeof h->init, text + k, z - k)) return 0; break; }
    } else if (e > i && text[i] != '#' && h->count < cap) {
      h->part[h->count].ms = ms; h->part[h->count].at = i; h->count++;
      ms += length; length = 0;
      if (ms >> 30) return 0;
    }
  }
  h->length = ms;
  return h->count > 0;
}
int hls_name(const hls *h, u32 i, char *name, int cap) { u32 at = h->part[i].at; return take(name, cap, h->text + at, line_end(h->text, h->n, at) - at); }
void hls_free(hls *h) { os_free(h->text); os_free(h->part); memset(h, 0, sizeof *h); }
