/* media.h - what comes from the server's transcoder: playlists, and MPEG transport streams with H.264 pictures and sound.
 * Plain C with nothing of the unit in it, so tests/film_test.py runs the same files on a Mac. */
#pragma once
#include "util.h"
#ifdef __cplusplus
extern "C" {
#endif

/* ---- ts.c ---- */
#define TS_VIDEO_MOST (1024u * 1024)                   /* the largest picture, in bytes */
#define TS_AUDIO_MOST 65536u
typedef void (*ts_got)(void *ctx, const u8 *p, u32 n, u32 ms);      /* ms: when it is to be seen or heard */
typedef struct { u8 *p; u32 n, room, ms; int pid, open, bad; } ts_part;
typedef struct {
  u8 packet[188];
  int have, pmt;
  ts_part video, audio;
  int aac;                                             /* the sound is AAC with ADTS heads, else MP3 */
  ts_got got_video, got_audio;
  void *ctx;
  u32 lost;                                            /* bytes that were not part of a packet, and pictures too large */
} ts;
/* room for TS_VIDEO_MOST and TS_AUDIO_MOST bytes comes from the caller */
void ts_start(ts *t, u8 *video, u8 *audio, ts_got got_video, ts_got got_audio, void *ctx);
void ts_push(ts *t, const u8 *p, u32 n);
void ts_end(ts *t);                                    /* hands out what is left */

/* the size in the first sequence parameter set (SPS) of a picture; 0: there is none. A picture with one can be started at.
 * -1: it is of a kind that no car's decoder takes: more than 8 bits, not 4:2:0, or interlaced */
int h264_size(const u8 *p, u32 n, int *w, int *h);

/* ---- hls.c: the playlists of the server's transcoder ---- */
/* the list of qualities: the name of the best one of at most `most` lines (the shorter side of the picture), else of the smallest there is that fits the decoder. 0: none */
int hls_pick(const char *text, u32 n, int most, char *name, int cap);
typedef struct { u32 ms, at; } hls_part;               /* when it begins, and where in the text its name stands */
typedef struct { char *text; u32 n, count, length; hls_part *part; char init[200]; } hls;      /* length: ms. init: what comes before them all, "" for none */
int hls_read(hls *h, char *text, u32 n);               /* text: os_alloc'd, belongs to h from here on. 0: no list of parts */
int hls_name(const hls *h, u32 i, char *name, int cap);
void hls_free(hls *h);
#ifdef __cplusplus
}
#endif
