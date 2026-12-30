/* audio_test.c - core/audio.c on this computer. With tests/audio_test.py.
 *   audio_test play <file> <kind> <from ms> <out.raw>     the samples, and a line about the file. From > 0: played, then sought, as the player does it
 *   audio_test fuzz <seed> <rounds> <file>...             cut and damaged copies; AddressSanitizer says if something is wrong */
#include "../core/audio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *os_alloc(size_t n) { return calloc(1, n); }
void os_free(void *p) { free(p); }

static u8 *file; static u32 size, at, piece, seed = 1, heard, limit, first_ms, got_rate, got_channels, jumps; static FILE *out;
static u32 dice(void) { seed = seed * 1103515245u + 12345; return seed >> 8; }
static int rd(void *c, u8 *p, u32 n)
{
  (void)c;
  u32 k = size - at;
  if (k > n) k = n;
  if (k > piece) k = piece;
  memcpy(p, file + at, k); at += k;
  return (int)k;
}
static int got(void *c, const short *s, int frames, int channels, int rate, u32 ms)
{
  (void)c;
  if (frames < 1 || channels < 1 || channels > 2 || rate < 1000 || rate > 48000) abort();
  if (!heard) { first_ms = ms; got_rate = (u32)rate; got_channels = (u32)channels; }
  else if ((u32)rate != got_rate || (u32)channels != got_channels) abort();
  u32 want = first_ms + (u32)((u64)heard * 1000 / (u32)rate);
  if ((int)(ms - want) > 3 || (int)(ms - want) < -3) jumps++;
  heard += (u32)frames;
  if (out) fwrite(s, 2 * (size_t)channels, (size_t)frames, out);
  else { volatile int sum = 0; for (int i = 0; i < frames * channels; i++) sum += s[i]; }
  return !limit || heard < limit;
}
static u8 *load(const char *name, u32 *n) { FILE *f = fopen(name, "rb"); if (!f) exit(2); fseek(f, 0, SEEK_END); *n = (u32)ftell(f); rewind(f); u8 *p = malloc(*n + 1); fread(p, 1, *n, f); fclose(f); return p; }

int main(int argc, char **argv)
{
  audio_info info;
  if (argc == 6 && !strcmp(argv[1], "play")) {
    u32 from = (u32)atoi(argv[4]), begin = 0;
    int kind = atoi(argv[3]);
    file = load(argv[2], &size); piece = 777;
    if (from) { limit = 1000; audio_play(kind, rd, got, 0, size, 0, 0, &info); begin = at = audio_seek(kind, size, from, &info); limit = heard = jumps = 0; }
    out = fopen(argv[5], "wb");
    int r = audio_play(kind, rd, got, 0, size, begin, from, &info);
    fclose(out);
    printf("%d|%u|%u|%d|%u|%u|%u|%u|%s|%s|%s\n", r, info.length, info.rate, info.channels, begin, first_ms, heard, jumps, info.title, info.artist, info.album);
    return 0;
  }
  if (argc < 5 || strcmp(argv[1], "fuzz")) return 2;
  seed = (u32)atoi(argv[2]);
  int rounds = atoi(argv[3]);
  for (int i = 0; i < rounds; i++) {
    u32 n;
    u8 *p = load(argv[4 + dice() % (u32)(argc - 4)], &n);
    size = dice() % 3 ? n : dice() % (n + 1);
    file = malloc(size + 1); memcpy(file, p, size); free(p);      /* exactly as large as it is: reading on is found out */
    for (u32 k = size ? dice() % 40 : 0; k; k--) {
      u32 where = dice() % 4 ? dice() % (size < 600 ? size : 600) : dice() % size;
      file[where] = dice() % 3 ? (u8)dice() : dice() % 2 ? 255 : 0;
    }
    piece = 1 + dice() % 5000; at = heard = jumps = 0; limit = 48000 * 4;
    int kind = 1 + (int)(dice() % 3);
    audio_play(kind, rd, got, 0, size, 0, dice() % 3 ? 0 : dice() % 9000, &info);
    if (strlen(info.title) > 99 || strlen(info.artist) > 99 || strlen(info.album) > 99) abort();
    u32 to = dice() % 12000;
    at = audio_seek(kind, size, to, &info); heard = 0;
    if (at > size) at = size;
    if (at) audio_play(kind, rd, got, 0, size, at, to, &info);
    free(file);
  }
  return 0;
}
