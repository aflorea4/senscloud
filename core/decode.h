/* decode.h - the two decoders that audio.c uses; other people's code is in mp3.c and flac.c, and only there. One stream at a time each. */
#pragma once
#include "util.h"

/* mp3.c: minimp3 */
typedef struct { int offset, bytes, channels, rate; } mp3_info;      /* offset: what lay before the frame; bytes: all that is used up, 0: a frame does not fit in n */
void mp3_begin(void);
int mp3_frame(const u8 *p, u32 n, short *to, mp3_info *f);      /* samples of each channel, 0: none in this frame. to: 2304 */

/* flac.c: dr_flac. head: "fLaC" and a STREAMINFO block, 42 bytes; then `read` gives frames, from anywhere in the file on */
#define FLAC_HEAD 42
typedef u32 (*flac_source)(u8 *p, u32 n);                /* n bytes, fewer only at the end */
int flac_begin(const u8 *head, flac_source read);       /* 0: not decodable, or no memory */
u32 flac_frames(short *to, u32 frames, u64 *at);        /* 16 bits, all channels; at: the number of the first one in the file. 0: the end */
void flac_end(void);

/* aac.c: FAAD2, for AAC-LC and HE-AAC. config: an AudioSpecificConfig, as MP4 files have it */
int aac_begin(const u8 *config, u32 n);                 /* 0: not decodable, or no memory */
int aac_frame(const u8 *p, u32 n, const short **s, int *channels, int *rate);      /* one frame. Samples of each of 1 or 2 channels, valid until the next call; 0: none, or damaged */
void aac_end(void);
/* a frame with an ADTS head, as MPEG-TS has them: its whole length, 0 none. head: where the frame itself begins; config: of 2 bytes, for aac_begin */
u32 aac_adts(const u8 *p, u32 n, u32 *head, u8 *config);
