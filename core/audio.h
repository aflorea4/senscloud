/* audio.h - mp3, flac and wav files to samples, from bytes that come in pieces. Plain C, so tests/audio_test.py runs it on a Mac. One stream at a time. */
#pragma once
#include "util.h"
#ifdef __cplusplus
extern "C" {
#endif
enum { AUDIO_NONE, AUDIO_MP3, AUDIO_FLAC, AUDIO_WAV, AUDIO_AAC };      /* AAC: .m4a, which is an MP4 file: mp4.h, not audio_play */
int audio_kind(const char *name, const char *mime);    /* cloud.c asks this for item.playable; mime may be "" */
typedef int (*audio_read)(void *ctx, u8 *p, u32 n);    /* bytes, 0 at the end, -1 to stop. Blocks */
typedef int (*audio_got)(void *ctx, const short *s, int frames, int channels, int rate, u32 ms);      /* 1 or 2 channels, any rate up to 192000. 0: stop */
typedef struct { u32 length, rate; int channels; char title[100], artist[100], album[100]; } audio_info;      /* length: ms, 0 unknown. Texts UTF-8 from ID3v2 or Vorbis comments, "" if none */
/* plays a file from `from` ms on. at: the byte of the file that `read` begins at, as audio_seek said (0: the beginning). Gives 1 at the end, 0 stopped, -1 not decodable */
int audio_play(int kind, audio_read read, audio_got got, void *ctx, u32 file_size, u32 at, u32 from, audio_info *info);
/* where to begin reading for `ms`, from what audio_play has learnt of the file in info and its header. 0: from the beginning, decode and drop */
u32 audio_seek(int kind, u32 file_size, u32 ms, const audio_info *info);
enum { WORDS_LATIN, WORDS_UTF16, WORDS_UTF16BE, WORDS_UTF8 };      /* as ID3v2 numbers them */
/* adds a text to one that may have something already (several artists stand in one line, ", " between them): clean UTF-8, never half a letter */
void audio_words(char *to, int cap, const u8 *p, u32 n, int code);
u64 divide_64(u64 a, u32 b);                            /* the unit's compiler has none */
#ifdef __cplusplus
}
#endif
