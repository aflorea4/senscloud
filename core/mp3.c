/* mp3.c - see decode.h. The decoding is minimp3's. */
#include "decode.h"
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_SIMD
#define MINIMP3_ONLY_MP3
#include "../third_party/minimp3/minimp3.h"

static mp3dec_t dec;
void mp3_begin(void) { mp3dec_init(&dec); }
int mp3_frame(const u8 *p, u32 n, short *to, mp3_info *f)
{
  mp3dec_frame_info_t i;
  memset(&i, 0, sizeof i);
  int got = mp3dec_decode_frame(&dec, p, (int)n, to, &i);
  f->offset = i.frame_offset; f->bytes = i.frame_bytes; f->channels = i.channels; f->rate = i.hz;
  return got;
}
