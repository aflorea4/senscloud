/* mp4.h - what is in an MP4 or MOV file: which films and sounds, and where each picture and each piece of sound of them stands.
 * The file is not read here: the caller brings the "moov" box, and the "moof" boxes of one that comes in fragments. Plain C, tested by tests/film_test.py. */
#pragma once
#include "util.h"
#ifdef __cplusplus
extern "C" {
#endif
/* a box at the beginning of n bytes; left: how many bytes there are from here to the end of the file. *all: its size with its head. 0: this is none */
int mp4_box(const u8 *p, u32 n, u32 left, char type[5], u32 *head, u32 *all);
#define MP4_MOOV_MOST (12u << 20)                      /* a film of several hours */
#define MP4_MOOF_MOST (1u << 20)
#define MP4_SAMPLE_MOST (2u << 20)

enum { MP4_VIDEO, MP4_SOUND };
enum { MP4_NONE, MP4_H264, MP4_AAC, MP4_MP3, MP4_OTHER };      /* OTHER: there is one, but none that can be decoded here: see name */
typedef struct { u32 at, size; int ms, dts, key; } mp4_sample;      /* at: byte of the file. ms: when it is to be seen or heard, below 0: before the film begins */
typedef struct { u32 at, size, flags; int late; u64 dts; } mp4_piece;      /* of a fragment. late: how much after dts it is shown */
typedef struct { const u8 *p; u32 n; } mp4_table;      /* n entries */
typedef struct {
  int codec; u32 id, scale, count; char name[24];      /* name: "HEVC", for people */
  mp4_table stts, ctts, stsz, stsc, stco, stss; u32 one_size; int wide, late_signed;      /* one_size: all samples have it. wide: 64-bit places */
  u64 cut, wait;                                       /* the edit list: what is cut off in front, and an empty time before it, in scale */
  u32 usual_length, usual_size, usual_flags;           /* fragments */
  struct { u32 n, stts_i, stts_left, ctts_i, ctts_left, stsc_i, chunk, chunk_left, at, stss_i; u64 dts; } next;      /* the next sample */
  mp4_piece *piece; u32 pieces, piece_at;
} mp4_track;
typedef struct {
  u8 *moov;                                            /* os_alloc'd; belongs to this from mp4_open on */
  mp4_track t[2];
  int w, h, rotate, fragments;                         /* rotate: 0, 90, 180, 270, with the clock. fragments: the samples come with moof boxes */
  u32 length;                                          /* ms */
  int prefix;                                          /* h264: bytes of a length in front of each part */
  u8 sets[2048]; u32 sets_n;                           /* h264: SPS and PPS as they go to the decoder */
  u8 config[64]; u32 config_n;                         /* aac: the AudioSpecificConfig */
  char title[100], artist[100], album[100];
} mp4;
int mp4_open(mp4 *m, u8 *moov, u32 n);                 /* 0: not readable. moov: the box with its head */
void mp4_close(mp4 *m);
int mp4_peek(mp4 *m, int which, mp4_sample *s);        /* the next one. 0: there is none (in a fragmented one: bring the next moof) */
void mp4_step(mp4 *m, int which);
void mp4_go(mp4 *m, u32 ms);                           /* the sound from ms on, and the pictures from the last one before it that can be started at */
int mp4_fragment(mp4 *m, const u8 *moof, u32 n, u32 at);      /* the box, which stands at byte `at`. 0: not readable */
/* one h264 sample as the decoder wants it, with sets and all in front if it can be started at. 0: damaged, or no room.
 * p may lie MP4_FRONT bytes or more behind out in the same memory if m->prefix is 4 */
#define MP4_FRONT 2560
u32 mp4_h264(const mp4 *m, const u8 *p, u32 n, int key, u8 *out, u32 room);
#ifdef __cplusplus
}
#endif
