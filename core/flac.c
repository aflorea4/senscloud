/* flac.c - see decode.h. The decoding is dr_flac's. It is given only a STREAMINFO block that audio.c has checked and the frames: tags, pictures
 * and seek tables, where lengths come from the file, are read in audio.c. */
#include "decode.h"
#include "os.h"
static void *again(void *p, size_t n) { (void)p; (void)n; return 0; }      /* only for tags and Ogg, which are not used */
#define DRFLAC_ASSERT(x) ((void)0)
#define DRFLAC_MALLOC(n) os_alloc(n)
#define DRFLAC_REALLOC(p, n) again(p, n)
#define DRFLAC_FREE(p) os_free(p)
#define DRFLAC_API static
#define DRFLAC_PRIVATE static
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#define DR_FLAC_NO_SIMD
#define DR_FLAC_NO_WCHAR
#define DR_FLAC_BUFFER_SIZE 2048                       /* a copy of it is on the stack while it opens */
#define DR_FLAC_IMPLEMENTATION
#include "../third_party/dr_libs/dr_flac.h"

static drflac *f;
static flac_source source;
static u8 first[FLAC_HEAD];
static u32 given;
static u64 next;

static size_t on_read(void *ctx, void *to, size_t n)
{
  u32 k = 0;
  (void)ctx;
  for (; given < FLAC_HEAD && k < n; given++) ((u8 *)to)[k++] = first[given];
  return k < n ? k + source((u8 *)to + k, (u32)n - k) : k;
}
static drflac_bool32 on_seek(void *ctx, int offset, drflac_seek_origin origin) { (void)ctx; (void)offset; (void)origin; return DRFLAC_FALSE; }

int flac_begin(const u8 *head, flac_source read)
{
  flac_end();
  memcpy(first, head, FLAC_HEAD);
  given = 0; source = read; next = 0;
  f = drflac_open(on_read, on_seek, 0, 0, 0);
  return f != 0;
}
u32 flac_frames(short *to, u32 frames, u64 *at)
{
  if (!f) return 0;
  u32 n = (u32)drflac_read_pcm_frames_s16(f, frames, to);
  if (!n) return 0;
  /* where that was: the frame's own header knows, also after a place in the middle of the file was gone to */
  const drflac_frame_header *h = &f->currentFLACFrame.header;
  u64 end = h->pcmFrameNumber ? h->pcmFrameNumber : (u64)h->flacFrameNumber * f->maxBlockSizeInPCMFrames;
  end += h->blockSizeInPCMFrames - f->currentFLACFrame.pcmFramesRemaining;
  *at = end >= n ? end - n : next;
  next = *at + n;
  return n;
}
void flac_end(void) { if (f) drflac_close(f); f = 0; }
