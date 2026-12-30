/* aac.c - see decode.h. The decoding is FAAD2's (third_party/faad2, fixed point: "Code from FAAD2 is copyright (c) Nero AG, www.nero.com"). */
#include "decode.h"
#include "../third_party/faad2/include/neaacdec.h"

static NeAACDecHandle dec;

int aac_begin(const u8 *config, u32 n)
{
  static u8 c[64 + 8];                                 /* it reads a little past the end */
  unsigned long rate = 0;
  unsigned char channels = 0;
  aac_end();
  if (n < 2 || n > 64) return 0;
  memset(c, 0, sizeof c); memcpy(c, config, n);
  if (!(dec = NeAACDecOpen())) return 0;
  NeAACDecConfigurationPtr k = NeAACDecGetCurrentConfiguration(dec);
  k->defObjectType = LC; k->outputFormat = FAAD_FMT_16BIT; k->downMatrix = 1;
  if (!NeAACDecSetConfiguration(dec, k) || NeAACDecInit2(dec, c, n, &rate, &channels) < 0) { aac_end(); return 0; }
  return 1;
}
int aac_frame(const u8 *p, u32 n, const short **s, int *channels, int *rate)
{
  static NeAACDecFrameInfo i;
  if (!dec || !n || n > 65536) return 0;
  memset(&i, 0, sizeof i);
  const short *o = NeAACDecDecode(dec, &i, (unsigned char *)p, n);
  if (!o || i.error || i.channels < 1 || i.channels > 2 || !i.samplerate) return 0;
  *s = o; *channels = i.channels; *rate = (int)i.samplerate;
  return (int)(i.samples / i.channels);
}
void aac_end(void) { if (dec) NeAACDecClose(dec); dec = 0; }

u32 aac_adts(const u8 *p, u32 n, u32 *head, u8 *config)
{
  if (n < 7 || p[0] != 0xFF || (p[1] & 0xF6) != 0xF0) return 0;
  u32 all = (u32)(p[3] & 3) << 11 | (u32)p[4] << 3 | p[5] >> 5, rate = p[2] >> 2 & 15, channels = (u32)(p[2] & 1) << 2 | p[3] >> 6;
  *head = p[1] & 1 ? 7 : 9;
  if (all <= *head || all > n || rate > 12 || p[6] & 3) return 0;      /* several blocks in one frame: nobody makes these */
  u32 c = ((u32)(p[2] >> 6) + 1) << 11 | rate << 7 | channels << 3;
  config[0] = (u8)(c >> 8); config[1] = (u8)c;
  return all;
}
