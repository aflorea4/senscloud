/* photo_test.c - run by photo_test.py.  small <file> <most> <out.ppm>: core/photo.c   tint <file>: the colour that core/art.c puts behind a player */
#include "../core/art.c"
#include <stdio.h>
#include <stdlib.h>
static FILE *f;
static int get(void *a, u32 at, u8 *p, u32 n) { (void)a; fseek(f, at, SEEK_SET); return (int)fread(p, 1, n, f); }
int main(int argc, char **argv)
{
  int w = 0, h = 0;
  if (argc < 3 || !(f = fopen(argv[2], "rb"))) return 2;
  if (argv[1][0] == 't') { static u8 all[4 << 20]; u32 n = (u32)get(0, 0, all, sizeof all); u8 *p = decode(all, n, &w, &h, ART_COVER); printf("%08X\n", p ? tint_of(p, w, h) : 0); os_free(p); return 0; }
  u8 *p = photo_small(get, 0, atoi(argv[3]), &w, &h);
  if (!p) { printf("none\n"); return 0; }
  printf("%d %d\n", w, h);
  FILE *o = fopen(argv[4], "wb"); fprintf(o, "P6 %d %d 255\n", w, h); fwrite(p, 3, (size_t)w * (size_t)h, o); fclose(o);
  os_free(p);
  return 0;
}
