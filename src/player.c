/* player.c - plays what the pages ask for: songs one after the other, or a film, from the server or from the USB stick.
 *
 *   [fetch.c's thread]: server or stick -> 14 MB ahead
 *   [reader thread]: -> audio.c, or mp4.c and aac.c, or ts.c and aac.c -> sound.c, whose clock tells which picture is due
 *                                             `--> video.c
 * A film is played as it is if it is H.264 in an MP4 or MOV file, else as the server's transcoder gives it, if it has one. */
#include "unit.h"
#include "../core/browse.h"
#include "../core/audio.h"
#include "../core/decode.h"
#include "../core/fetch.h"
#include "../core/media.h"
#include "../core/mp4.h"

volatile int player_state;
static HANDLE wake;
static volatile int begin, halt;
static volatile int silent;                            /* no sound to go by: the unit's ticks are the clock */
static volatile u32 base_ms, base_tick, last_ms;
static volatile int have_video, have_audio, no_audio, whole;      /* no_audio: it is known that none comes; whole: all of it has been read */
static volatile u32 loading, wanted_sound;             /* ms of sound to have before it begins, or goes on */

/* ---- what the screen says ---- */
static const char *volatile text = "";
static volatile u32 text_until;                        /* 0: until something else is said */
static char words[200];
static void say_for(const char *t, u32 ms) { text = t; text_until = ms ? (GetTickCount() + ms) | 1 : 0; }
static void say(int id) { say_for(id < 0 ? "" : T(id), 0); }

/* ---- what is to be played. LOCK_PLAY ---- */
static item list[QUEUE_MOST];
static int list_count, pos;                            /* pos: in order[] */
static u16 order[QUEUE_MOST];                          /* the list as it is played: by itself, or shuffled */
static int shuffled;
static u32 list_from;
static int list_who;                                   /* the login it is of: cloud_who */
static int lower;                                      /* the server's film has run dry twice: its lowest quality, until another film */
static u32 dry_at;
/* what is being played */
static item cur;
static volatile u32 cur_from;                          /* where in it */
static volatile int shift;                             /* the film's time less the stream's */
static volatile int started;
static volatile u32 since;                             /* the tick when it began to play, after a start, a seek or a pause */
static volatile u32 cur_length;
static volatile int cur_rotate;
static audio_info info;                                /* what is known of the song; stays for going to another place in it */
static item info_of;
static struct { char title[100], artist[100], album[100]; } tags;
enum { BY_USER, BY_CAR, BY_CAMERA };
static volatile int paused_by;

static item *now_item(void) { return &list[order[pos]]; }
static u32 any_number(u32 below) { u32 r = 0; os_random((u8 *)&r, sizeof r); return r % below; }
static void arrange(int first)                         /* the order anew. first: the one to begin with, below 0: any but the one there is now */
{
  int last = list_count ? order[pos] : 0;
  shuffled = g_set.shuffle != 0;
  for (int i = 0; i < list_count; i++) order[i] = (u16)i;
  if (!shuffled) { pos = first < 0 ? 0 : first; return; }
  for (int i = list_count - 1; i > 0; i--) { int k = (int)any_number((u32)i + 1); u16 t = order[i]; order[i] = order[k]; order[k] = t; }
  pos = 0;
  if (first < 0 && order[0] == last && list_count > 1) first = order[1];
  for (int i = 1; first >= 0 && i < list_count; i++) if (order[i] == first) { order[i] = order[0]; order[0] = (u16)first; }
}
static void in_order(void) { if (list_count && shuffled != (g_set.shuffle != 0)) arrange(order[pos]); }
static int is_film(void) { return list_count && now_item()->kind == K_VIDEO; }
static int after(int by_itself, int go_there)          /* the one that comes next: its place in the list, -1 none */
{
  if (!list_count || is_film()) return -1;
  in_order();
  if (by_itself && g_set.repeat == REPEAT_ONE) return order[pos];
  if (pos + 1 < list_count) { if (go_there) pos++; return order[go_there ? pos : pos + 1]; }
  if (g_set.repeat != REPEAT_ALL) return -1;
  if (go_there) { arrange(-1); return order[pos]; }
  return shuffled ? list_count > 1 ? -2 : order[0] : order[0];      /* -2: there is one, but it is not known yet which */
}

/* ---- the time ---- */
static u32 stream_ms(void)
{
  if (!silent) return have_audio ? sound_ms() : base_ms;
  return player_state == PLAYER_PLAYING ? base_ms + (GetTickCount() - base_tick) : base_ms;
}
u32 player_ms(void) { return stream_ms() - (silent ? 0 : (u32)g_set.delay); }
static u32 film_ms(void)
{
  if (!started) return cur_from;
  int t = (int)stream_ms() + shift;
  return t < 0 ? 0 : (u32)t;
}
static void to_silence(const char *why)
{
  if (silent) return;
  u32 at = stream_ms();
  LOG("[player] %s", why);
  base_ms = at; base_tick = GetTickCount(); silent = 1;
}

/* ---- the reader thread ---- */
/* called whenever the reader waits or has read something: is there enough to begin, or to go on? stuck 1: there is no room for more
 * pictures, so sound that has not come by now is not coming; 2: none for more sound */
static void ready_yet(int stuck)
{
  if (player_state != PLAYER_LOADING || halt || !(have_video || have_audio)) return;
  u32 t = GetTickCount() - loading, a, b;
  /* with 50 or 60 pictures a second there is room for little more than a second of them, so for less sound than is wanted; with very few, the sound has no room first */
  int pictures = video_enough() || (stuck == 2 && video_ready()) || video_state != VIDEO_FINE || !have_video;
  int sound = have_audio ? sound_waiting() >= wanted_sound || (stuck && sound_waiting() >= 300) : stuck || no_audio;
  if (!(pictures && sound) && !whole && !(stuck && t >= 8000)) return;
  if (!whole && t < 8000 && have_video && cur_length && !item_on_stick(&cur) && !fetch_server_at(&a, &b)) {      /* and some of the file behind it, as it comes unevenly */
    u32 wanted = (u32)((u64)fetch_size() * (wanted_sound > 300 ? 4000 : 1500) / cur_length);
    if (wanted > 6u << 20) wanted = 6u << 20;
    if (fetch_ahead() < wanted && !fetch_rest()) return;
  }
  LOG("[player] begins after %u ms: %d pictures and %u ms of sound are ready, %u kB behind them", t, video_ready(), sound_waiting(), fetch_ahead() >> 10);
  if (!have_audio) to_silence("there is no sound in it"); else if (!silent) sound_play(1);
  if (!text_until) say(-1);
  base_tick = GetTickCount();
  if (!started) since = base_tick;
  player_state = PLAYER_PLAYING;
  started = 1;
}

/* the first of a stream: at which of its times it is to begin */
static u32 begin_at;
static volatile int placed;
static void place_stream(u32 first, u32 film_time)     /* the stream's first time is this one of the film */
{
  if (placed) return;
  placed = 1;
  shift = (int)(film_time - first);
  begin_at = cur_from > film_time ? cur_from - (u32)shift : first;
  base_ms = last_ms = begin_at;
  sound_flush(begin_at);
}

static void on_video(const u8 *p, u32 k, u32 ms, int key)
{
  int w, h;
  if (halt || !k || (!have_video && !key)) return;
  if (!have_video) {
    if (h264_size(p, k, &w, &h) != 1) return;
    have_video = 1; video_start(w, h, begin_at);
  }
  if ((int)(ms - last_ms) > 0) last_ms = ms;
  while (!halt && !video_push(p, k, ms, key)) { ready_yet(1); Sleep(10); }
}
static int on_sound(void *ctx, const short *s, int frames, int channels, int rate, u32 ms)
{
  (void)ctx;
  int early = (int)(begin_at - ms);
  if (early > 0) {                                     /* what lies before the place wanted */
    u32 cut = (u32)early > 10000 ? (u32)frames : (u32)early * (u32)rate / 1000;
    if (cut >= (u32)frames) return !halt;
    s += cut * (u32)channels; frames -= (int)cut; ms = begin_at;
  }
  if (!have_audio) LOG("[player] sound: %d Hz, %d channels", rate, channels);
  while (!halt && !silent && !sound_put(s, frames, channels, rate, ms)) { ready_yet(2); Sleep(10); }
  have_audio = 1;
  if ((int)(ms - last_ms) > 0 && !have_video) last_ms = ms;
  return !halt;
}

static u32 tell_at, tell_got;                          /* the last time, for the speed */
static void tell(int now)
{
  u32 shown, skipped, t = GetTickCount(), in = fetch_count();
  if (!now && t - tell_at < 10000) return;
  video_counts(&shown, &skipped);
  LOG("[player] at %u ms: %u pictures decoded in time, %u left out as too late, %d waiting, %u ms of sound waiting, %u kB fetched ahead, %u kB/s came", film_ms(), have_video ? shown : 0, have_video ? skipped : 0, video_ready(), sound_waiting(), fetch_ahead() >> 10,
      (in - tell_got) / (t - tell_at ? t - tell_at : 1));
  LOG("[sound] the output ran dry %u times since the start", sound_dry());
  if (have_video) video_tell();
  tell_at = t; tell_got = in;
}

static int broken;                                     /* the fetcher has given up */
/* n bytes from `at` on, fewer only at the end; -1: stopped or given up */
static int get(u32 at, u8 *p, u32 n)
{
  u32 got = 0;
  while (got < n) {
    if (halt) return -1;
    int r = fetch_get(at + got, p + got, n - got);
    if (r > 0) got += (u32)r;
    else if (!r) break;
    else if (r == -1) { broken = 1; return -1; }
    else { ready_yet(0); if (player_state == PLAYER_LOADING && fetch_error()[0]) say_for(fetch_error(), 0); Sleep(10); }
  }
  ready_yet(0);
  tell(0);
  return (int)got;
}

enum { WENT_STOPPED, WENT_ENDED, WENT_BROKEN, WENT_BAD, WENT_SERVER };      /* BAD: text says why; SERVER: the server's transcoder can do it */

static void know(const char *title, const char *artist, const char *album, u32 length)
{
  os_lock(LOCK_PLAY);
  str_copy(tags.title, sizeof tags.title, title); str_copy(tags.artist, sizeof tags.artist, artist); str_copy(tags.album, sizeof tags.album, album);
  if (length) cur_length = length;
  os_unlock(LOCK_PLAY);
}

/* ---- mp3, flac, wav ---- */
static u32 spot;
static int song_read(void *ctx, u8 *p, u32 n)
{
  (void)ctx;
  if (n > 16384) n = 16384;
  fetch_from(spot);
  int r = get(spot, p, n);
  if (r > 0) spot += (u32)r;
  if (info.length != cur_length || !str_eq(info.title, tags.title)) know(info.title, info.artist, info.album, info.length);
  return r;
}
static int play_song(int kind)
{
  if (!item_same(&info_of, &cur)) { memset(&info, 0, sizeof info); info_of = cur; }
  u32 size = fetch_size();
  spot = audio_seek(kind, size, cur_from, &info);
  place_stream(cur_from, cur_from);
  int r = audio_play(kind, song_read, on_sound, 0, size, spot, cur_from, &info);
  if (halt || !r) return broken ? WENT_BROKEN : WENT_STOPPED;
  if (broken) return WENT_BROKEN;
  return r < 0 || !have_audio ? WENT_BAD : WENT_ENDED;
}

/* ---- MP4: a film, or a song ---- */
static mp4 box;                                        /* of box_of; kept, so that going to another place does not read its tables again */
static item box_of;
static u8 *sample;                                     /* MP4_FRONT and MP4_SAMPLE_MOST */
static int find_tables(void)                           /* the moov, which may stand behind everything else. 1, 0: it is none, -1: get's */
{
  u8 h[16];
  char type[5];
  u32 at = 0, head, all, size = fetch_size();
  if (box.moov && item_same(&box_of, &cur)) return 1;
  mp4_close(&box);
  for (int i = 0; i < 200 && at < size; i++, at += all) {
    fetch_from(at);
    int r = get(at, h, sizeof h);
    if (r < 0) return -1;
    size = fetch_size();
    if (!mp4_box(h, (u32)r, size - at, type, &head, &all)) return 0;
    if (memcmp(type, "moov", 4)) continue;
    u8 *m = all <= MP4_MOOV_MOST ? ihu_alloc(all) : 0;
    if (!m) { LOGE("[player] tables of %u kB", all >> 10); return 0; }
    for (u32 k = 0; k < all; k += (u32)r) {
      fetch_from(at + k);
      r = get(at + k, m + k, all - k < 65536 ? all - k : 65536);
      if (r <= 0) { ihu_free(m); return r < 0 ? -1 : 0; }
    }
    box_of = cur;
    if (mp4_open(&box, m, all)) return 1;
    mp4_close(&box);
    return 0;
  }
  return 0;
}
static int sound_ready(const mp4 *m)                   /* 1: its sound can be decoded */
{
  if (m->t[MP4_SOUND].codec == MP4_AAC) return aac_begin(m->config, m->config_n);
  if (m->t[MP4_SOUND].codec == MP4_MP3) { mp3_begin(); return 1; }
  return 0;
}
static void one_sound(int codec, const u8 *p, u32 n, u32 ms)
{
  static short mp3[2304];
  const short *s = 0;
  int channels = 0, rate = 0, frames = 0;
  if (codec == MP4_AAC) frames = aac_frame(p, n, &s, &channels, &rate);
  else { mp3_info i; frames = mp3_frame(p, n, mp3, &i); s = mp3; channels = i.channels; rate = i.rate; }
  if (frames > 0 && channels > 0 && rate > 0) on_sound(0, s, frames, channels, rate, ms);
}
/* the samples of a file, or of one fragment, in the order of their times. at: where the fragment stands. 1 all, 0 too far apart, -1 get's */
static int samples(mp4 *m, int with_sound, u32 at)
{
  mp4_sample s[2];
  while (!halt) {
    int v = m->t[MP4_VIDEO].codec == MP4_H264 && mp4_peek(m, MP4_VIDEO, &s[0]), a = with_sound && mp4_peek(m, MP4_SOUND, &s[1]);
    if (!v && !a) return 1;
    int which = !v || (a && s[1].dts <= s[0].dts) ? MP4_SOUND : MP4_VIDEO;
    u32 low = v && a && s[1 - which].at < s[which].at ? s[1 - which].at : s[which].at;
    if (at && low < at) low = at;
    if (!at || low > at) fetch_from(low);
    if (s[which].at - low > fetch_reach()) return 0;
    if (s[which].size && s[which].size <= MP4_SAMPLE_MOST) {
      int r = get(s[which].at, sample + MP4_FRONT, s[which].size);
      if (r < 0) return -1;
      if ((u32)r < s[which].size) return 1;            /* the file ends here */
      if (!placed) place_stream((u32)s[which].ms, cur_from);      /* a fragment: the first one tells the time */
      if (which == MP4_SOUND) one_sound(m->t[MP4_SOUND].codec, sample + MP4_FRONT, (u32)r, (u32)s[1].ms);
      else on_video(sample, mp4_h264(m, sample + MP4_FRONT, (u32)r, s[0].key, sample, MP4_FRONT + MP4_SAMPLE_MOST), (u32)s[0].ms, s[0].key);
    }
    mp4_step(m, which);
  }
  return -1;
}
static int no_film(const char *codec)                  /* this kind cannot be played as it is */
{
  if (cloud_transcoder() && !item_on_stick(&cur)) return WENT_SERVER;
  fmt(words, sizeof words, T(item_on_stick(&cur) ? P_CODEC : P_CODEC_SERVER), codec);
  say_for(words, 0);
  return WENT_BAD;
}
static int bad_film(int why)
{
  if (cloud_transcoder() && !item_on_stick(&cur)) return WENT_SERVER;
  say(why);
  return WENT_BAD;
}
static int memory_for_samples(void)
{
  if (!sample) sample = ihu_alloc(MP4_FRONT + MP4_SAMPLE_MOST);
  if (!sample) say(P_NO_MEMORY);
  return sample != 0;
}
static int play_mp4(int film)
{
  int r = find_tables(), w = 0, h = 0;
  if (r < 0) return broken ? WENT_BROKEN : WENT_STOPPED;
  if (!r) return film ? bad_film(P_BAD_FILM) : WENT_BAD;
  const mp4_track *v = &box.t[MP4_VIDEO];
  if (film) {
    if (!v->codec) return bad_film(P_BAD_FILM);
    if (v->codec != MP4_H264) return no_film(v->name);
    int fine = h264_size(box.sets, box.sets_n, &w, &h);
    LOG("[player] H.264, %dx%d, turned by %d, %u s%s", w, h, box.rotate, box.length / 1000, box.fragments ? ", in fragments" : "");
    if (fine < 0) return no_film("H.264 10 bit / 4:2:2 / interlaced");
    if (!fine || box.prefix != 4 || box.fragments) return bad_film(P_BAD_FILM);
    if (w > 1920 || h > 1088) return bad_film(P_TOO_LARGE);
  } else if (box.fragments) return WENT_BAD;
  int sound = sound_ready(&box);
  if (!film && !sound) return WENT_BAD;
  if (film && !sound && box.t[MP4_SOUND].codec) say_for(T(P_NO_TRACK), 8000);
  no_audio = !sound;
  know(box.title, box.artist, box.album, box.length);
  cur_rotate = box.rotate;
  if (!memory_for_samples()) return WENT_BAD;
  mp4_go(&box, cur_from);
  place_stream(cur_from, cur_from);
  r = samples(&box, sound, 0);
  if (!r) return bad_film(P_FAR_APART);
  if (halt) return WENT_STOPPED;
  if (r < 0) return WENT_BROKEN;
  return have_video || have_audio ? WENT_ENDED : bad_film(P_BAD_FILM);
}

/* ---- a film as the server's transcoder gives it: MP4 in fragments, or MPEG-TS ---- */
static u32 server_begins;
static u8 adts[2];                                     /* what the AAC decoder was opened for */
static void on_ts_video(void *ctx, const u8 *p, u32 k, u32 ms)
{
  int w, h, key = h264_size(p, k, &w, &h) == 1;
  (void)ctx;
  if (!placed && !key) return;
  place_stream(ms, server_begins);
  on_video(p, k, ms, key);
}
static ts demux;
static void on_ts_sound(void *ctx, const u8 *p, u32 n, u32 ms)
{
  u8 config[2];
  u32 k, head, at = 0;
  (void)ctx;
  if (!placed) return;                                 /* the picture comes first */
  if (!demux.aac) {
    static short pcm[2304];
    mp3_info i;
    if (!have_audio) mp3_begin();
    for (u32 done = 0, t = 0; at < n && !halt; at += (u32)i.bytes) {
      int frames = mp3_frame(p + at, n - at, pcm, &i);
      if (!i.bytes) break;
      if (frames > 0) { on_sound(0, pcm, frames, i.channels, i.rate, ms + t); done += (u32)frames; t = done * 1000 / (u32)i.rate; }
    }
    return;
  }
  for (u32 done = 0, t = 0; !halt && (k = aac_adts(p + at, n - at, &head, config)); at += k) {
    const short *s;
    int channels, rate;
    if (memcmp(adts, config, 2)) { if (!aac_begin(config, 2)) return; memcpy(adts, config, 2); }
    int frames = aac_frame(p + at + head, k - head, &s, &channels, &rate);
    if (frames <= 0) continue;
    on_sound(0, s, frames, channels, rate, ms + t);
    done += (u32)frames; t = done * 1000 / (u32)rate;
  }
}
static int play_server(void)
{
  static mp4 m;
  static u8 *video, *audio;
  u8 h[16];
  char type[5];
  u32 at = 0, head, all, length = 0;
  int r, sound = 0, most = g_set.quality == QUALITY_480 || lower ? 480 : g_set.quality == QUALITY_1080 ? 1080 : 720;      /* the screen is 768 wide: 720 lines are as good there */
  LOG("[player] through the server's transcoder, up to %d lines", most);
  if (!memory_for_samples()) return WENT_BAD;
  if (!fetch_open_server(&cur, cur_from, most)) { say(P_NO_MEMORY); return WENT_BAD; }
  say(P_CONVERTING);
  mp4_close(&m);
  if ((r = get(0, h, sizeof h)) < 0) return broken ? WENT_BROKEN : WENT_STOPPED;
  if (!fetch_server_at(&server_begins, &length) || r < 16) { say(P_BAD_FILM); return WENT_BAD; }
  know("", "", "", length);
  if (h[0] == 0x47) {
    if (!video) { video = ihu_alloc(TS_VIDEO_MOST); audio = ihu_alloc(TS_AUDIO_MOST); }
    if (!video || !audio) { say(P_NO_MEMORY); return WENT_BAD; }
    ts_start(&demux, video, audio, on_ts_video, on_ts_sound, 0);
    adts[0] = adts[1] = 0;
    while (!halt && (r = get(at, sample, 188 * 100)) > 0) { ts_push(&demux, sample, (u32)r); at += (u32)r; fetch_from(at); }
    if (!halt && r == 0) ts_end(&demux);
  } else {
    for (; !halt; at += all) {
      fetch_from(at);
      if ((r = get(at, h, sizeof h)) <= 0) break;
      if (!mp4_box(h, (u32)r, 0x7FFFFFFF, type, &head, &all)) { LOGE("[player] the server's stream is damaged"); r = 0; break; }
      int moof = !memcmp(type, "moof", 4);
      if (!moof && (memcmp(type, "moov", 4) || m.moov)) continue;
      u8 *b = all <= (moof ? MP4_MOOF_MOST : MP4_MOOV_MOST) ? ihu_alloc(all) : 0;
      for (u32 k = 0; b && k < all; k += (u32)r) if ((r = get(at + k, b + k, all - k)) <= 0) { ihu_free(b); b = 0; break; }
      if (!b) { if (r > 0) r = 0; break; }
      if (!moof) {
        int w, hh;
        if (!mp4_open(&m, b, all) || m.t[MP4_VIDEO].codec != MP4_H264 || h264_size(m.sets, m.sets_n, &w, &hh) != 1 || m.prefix != 4 || w > 1920 || hh > 1088) { r = 0; break; }
        sound = sound_ready(&m); no_audio = !sound; cur_rotate = m.rotate;
        LOG("[player] the server gives %dx%d%s", w, hh, sound ? " and sound" : "");
        continue;
      }
      int fine = m.moov && mp4_fragment(&m, b, all, at);
      ihu_free(b);
      if (!fine) { r = 0; break; }
      if (!placed) { mp4_sample s; if (mp4_peek(&m, MP4_VIDEO, &s)) place_stream((u32)s.ms, server_begins); }
      if ((r = samples(&m, sound, at)) < 0) break;
    }
  }
  if (halt) return WENT_STOPPED;
  if (r < 0) return WENT_BROKEN;
  if (have_video) return WENT_ENDED;
  say(P_BAD_FILM);
  return WENT_BAD;
}

static int play(void)
{
  int went;
  loading = GetTickCount(); wanted_sound = 300;
  have_video = have_audio = no_audio = whole = silent = started = placed = broken = 0;
  base_ms = last_ms = begin_at = cur_from; shift = 0; cur_rotate = 0;
  for (u32 t = GetTickCount(); sound_state != SOUND_IDLE && GetTickCount() - t < 1000; ) Sleep(10);      /* the last one's end */
  sound_flush(cur_from);
  tell_at = GetTickCount(); tell_got = fetch_count();
  int kind = audio_kind(cur.name, ""), film = cur.kind == K_VIDEO, direct = !film || cur.playable == 1;
  if (cur.size_high) went = film ? bad_film(P_FOUR_GB) : WENT_BAD;
  else if (!direct) went = item_on_stick(&cur) ? no_film("MKV / AVI / WebM") : WENT_SERVER;
  else if (!fetch_open(&cur)) { say(P_NO_MEMORY); went = WENT_BAD; }
  else {
    fetch_from(0);
    went = film || kind == AUDIO_AAC ? play_mp4(film) : kind ? play_song(kind) : WENT_BAD;
  }
  if (went == WENT_SERVER && !halt) {
    if (!cloud_transcoder()) went = no_film("MKV / AVI / WebM");      /* gives BAD, and says why */
    else { have_video = have_audio = no_audio = placed = broken = 0; went = play_server(); }
  }
  whole = 1;
  LOG("[player] %s", halt ? "stopped" : went == WENT_BROKEN ? "broken off" : went == WENT_BAD ? "it cannot be played" : "read to the end");
  while (!halt && went != WENT_BAD && (have_video || have_audio)) {      /* what is still on its way */
    ready_yet(1);
    if (player_state == PLAYER_PLAYING && (silent ? (int)(stream_ms() - last_ms) > 200 : !sound_waiting())) { Sleep(cur.kind == K_VIDEO ? 300 : SOUND_AHEAD); break; }
    Sleep(20);
  }
  if (halt) went = WENT_STOPPED;
  tell(1);
  u32 at = film_ms();
  sound_play(0);
  video_stop();
  aac_end();
  if (started && went != WENT_ENDED) cur_from = at;    /* to go on from there */
  return went;
}

static DWORD reader(void *unused)
{
  int again = 0, bad = 0;                              /* bad: songs in a row that could not be played */
  (void)unused;
  touch_stack(48);                                     /* FAAD2 wants over 100 kB for HE-AAC, minimp3 16 at once */
  for (;;) {
    if (!again) WaitForSingleObject(wake, 250);
    os_lock(LOCK_PLAY);
    int wanted = (begin || again) && list_count;
    if (begin) bad = 0;
    if (!wanted && player_state == PLAYER_LOADING) player_state = PLAYER_IDLE;      /* stopped before it had begun */
    if (!wanted) { again = begin = 0; os_unlock(LOCK_PLAY); continue; }
    again = begin = 0; halt = 0;
    player_state = PLAYER_LOADING;
    in_order();
    int same = item_same(&cur, now_item());
    cur = *now_item(); cur_from = list_from;
    if (!same) { memset(&tags, 0, sizeof tags); cur_length = 0; }
    int number = pos + 1, count = list_count;
    os_unlock(LOCK_PLAY);
    LOG("[player] play: %s%s, from %u ms, number %d of %d", cur.kind == K_VIDEO ? "a film" : "a song", item_on_stick(&cur) ? " from the stick" : "", cur_from, number, count);
    int went = play();
    os_lock(LOCK_PLAY);
    if (begin) { os_unlock(LOCK_PLAY); again = 1; continue; }      /* something else is wanted already */
    if (halt) went = WENT_STOPPED;
    if (started) bad = 0;
    list_from = went == WENT_STOPPED || went == WENT_BROKEN ? cur_from : 0;
    int song = cur.kind != K_VIDEO, next = -1;
    if (song && went == WENT_ENDED) next = after(1, 1);
    if (song && went == WENT_BAD) {
      if (++bad >= 3 || (next = after(0, 1)) == -1) say(bad >= 3 ? P_BAD_SONGS : P_BAD_SONG); else say_for(T(P_BAD_SONG), 8000);
      if (bad >= 3) next = -1;
    }
    if (next >= 0) { again = 1; list_from = 0; player_state = PLAYER_LOADING; } else player_state = PLAYER_IDLE;
    os_unlock(LOCK_PLAY);
    if (went == WENT_BROKEN) say_for(fetch_error()[0] ? fetch_error() : T(P_LOST), 0);
  }
  return 0;
}

/* ---- the window's thread ---- */
static int hidden;
static int not_now(void) { return car_moving && !ui_passenger; }      /* a film only while parked, or when a passenger has said so for this one film; there is no setting for it */
static int held_back(void) { return is_film() && (not_now() || hidden); }
static void go(void)                                   /* with LOCK_PLAY */
{
  int why = !is_film() ? -1 : !video_there() ? P_NO_DECODER : not_now() ? P_PARKED : video_state == VIDEO_HELD ? P_HELD : -1;
  if (why >= 0) { say(why); if (player_state != PLAYER_IDLE) halt = 1; return; }
  say(-1);
  begin = 1; halt = 1;                                 /* ends what is playing; the reader takes halt back when it begins */
  paused_by = BY_USER;
  player_state = PLAYER_LOADING;
  SetEvent(wake);
}
void player_play(const item *items, int count, int at, u32 from)
{
  if (count < 1 || at < 0 || at >= count) return;
  os_lock(LOCK_PLAY);
  if (count > QUEUE_MOST) count = QUEUE_MOST;
  if (!list_count || !item_same(&items[at], now_item())) lower = 0;
  memcpy(list, items, (size_t)count * sizeof *list);
  list_count = count; list_from = from; list_who = cloud_who(); dry_at = 0;
  arrange(at);
  go();
  os_unlock(LOCK_PLAY);
}
void player_seek(u32 ms) { os_lock(LOCK_PLAY); if (list_count) { list_from = ms; go(); } os_unlock(LOCK_PLAY); }
void player_next(void) { os_lock(LOCK_PLAY); if (after(0, 1) >= 0) { list_from = 0; go(); } os_unlock(LOCK_PLAY); }
void player_prev(void)
{
  os_lock(LOCK_PLAY);
  if (list_count) {
    in_order();
    u32 at = started && !begin && item_same(&cur, now_item()) ? film_ms() : list_from;
    if (at <= 5000 && !is_film()) { if (pos) pos--; else if (g_set.repeat == REPEAT_ALL && !shuffled) pos = list_count - 1; }
    list_from = 0; go();
  }
  os_unlock(LOCK_PLAY);
}

static void pause_it(int who)
{
  base_ms = stream_ms();
  player_state = PLAYER_PAUSED;
  paused_by = who;
  sound_play(0);
  LOG("[player] paused by %s", who == BY_USER ? "the user" : who == BY_CAR ? "the car" : "the camera");
}
static void go_on(void)
{
  LOG("[player] goes on");
  say(-1);
  base_tick = since = GetTickCount();
  if (!silent) sound_play(1);
  player_state = PLAYER_PLAYING;
}
void player_toggle(void)
{
  if (player_state == PLAYER_PLAYING) pause_it(BY_USER);
  else if (held_back()) say(P_PARKED);
  else if (player_state == PLAYER_PAUSED) go_on();
  else if (player_state == PLAYER_IDLE) {
    os_lock(LOCK_PLAY);
    if (video_state == VIDEO_HELD && is_film()) video_dare();
    if (list_count) go();
    os_unlock(LOCK_PLAY);
  }
}

void player_stop(void)
{
  os_lock(LOCK_PLAY);
  if (player_state != PLAYER_IDLE) LOG("[player] stopped");
  begin = 0; halt = 1;                                 /* the reader sees it, also when it has not begun yet, and ends everything */
  say(-1);
  os_unlock(LOCK_PLAY);
}
int player_stopping(void) { return halt && !begin && player_state != PLAYER_IDLE; }
void player_shown(int on) { hidden = !on; if (!on && is_film()) player_stop(); }      /* music goes on; the decoder is the car's too and is not kept while nobody looks */

/* the server's film has run dry. With the quality on Automatic one that does so twice within three minutes goes on from there at the lowest; 1: it does.
 * What runs out within ten seconds of a start, a seek or a pause does not count: little was ready then */
static int step_down(void)
{
  int down = 0;
  u32 t = GetTickCount(), a, b;
  os_lock(LOCK_PLAY);
  if (g_set.quality == QUALITY_AUTO && is_film() && fetch_server_at(&a, &b) && !lower && !halt && !begin && t - since >= 10000) {
    down = dry_at && t - dry_at <= 180000;
    if (down) { LOG("[player] ran dry twice within %u s: automatic quality goes down", (t - dry_at) / 1000); lower = 1; list_from = film_ms(); go(); }
    dry_at = t | 1;
  }
  os_unlock(LOCK_PLAY);
  return down;
}

/* the reversing camera is up: what plays behind it waits, and goes on by itself, unless play or pause was pressed meanwhile */
static void reversing(void)
{
  static int seen;                                     /* the car_covered that was dealt with */
  int c = car_covered;
  if (c && c != seen && player_state == PLAYER_PLAYING) {
    seen = c;
    if (g_set.reverse_pause != REVERSE_ALL && (g_set.reverse_pause == REVERSE_NONE || !is_film())) return;
    pause_it(BY_CAMERA);
    say(P_REVERSING);
  }
  if (!c && player_state == PLAYER_PAUSED && paused_by == BY_CAMERA) {
    if ((silent || sound_ours()) && !held_back()) go_on(); else { paused_by = BY_USER; say(-1); }      /* another source may have taken the sound */
  }
}

static void what_comes(void)                           /* the fetcher gets the next song too */
{
  static item next;
  static u32 at;
  if (GetTickCount() - at < 500) return;
  at = GetTickCount();
  os_lock(LOCK_PLAY);
  int k = player_state == PLAYER_IDLE || begin ? -1 : after(1, 0);
  if (k >= 0) next = list[k];
  os_unlock(LOCK_PLAY);
  fetch_next(k >= 0 && next.kind == K_SONG && next.playable && !next.size_high ? &next : 0);
}

void player_beat(void)
{
  static const char *said = "";
  static u32 dry;
  if (text_until && (int)(GetTickCount() - text_until) >= 0) say(-1);
  if (text != said) { said = text; if (said[0]) LOG("[player] the screen says something about it"); }
  if (list_count && !item_on_stick(now_item()) && (login_switching || cloud_who() != list_who)) {      /* another user's, or nobody's */
    player_stop();
    if (player_state == PLAYER_IDLE) { os_lock(LOCK_PLAY); if (!begin) list_count = 0; os_unlock(LOCK_PLAY); fetch_close(); }
  }
  if (player_state != PLAYER_IDLE && !halt && is_film() && (not_now() || ui_locked())) { LOG("[player] a film ends: %s", not_now() ? "the car moves" : "the app is locked"); player_stop(); }      /* the page says why */
  what_comes();
  reversing();
  if (player_state == PLAYER_PAUSED && paused_by == BY_CAR && sound_ours() && !held_back()) { LOG("[player] the car has given the sound back"); go_on(); }
  if (player_state != PLAYER_PLAYING) { dry = 0; return; }
  if (sound_state == SOUND_REFUSED && !silent) {
    if (is_film()) { to_silence("no sound: the ticks are the clock now"); sound_play(0); say(P_SILENT); }
    else { pause_it(BY_USER); say(P_REFUSED); }
  }
  if (sound_state == SOUND_TAKEN) { pause_it(BY_CAR); say(P_TAKEN); }
  if (video_state == VIDEO_BROKEN && have_video) { player_stop(); say(P_DECODER); }
  /* the stream does not keep up: wait until there is more of it */
  if (silent || whole || !have_audio || sound_state != SOUND_ON || sound_waiting()) { dry = 0; return; }
  if (!dry) dry = GetTickCount() | 1;
  if ((int)(GetTickCount() - dry) < 250) return;       /* signed: with its | 1 it may be a ms ahead */
  LOG("[player] nothing left to play, waiting for more");
  dry = 0;
  if (step_down()) return;
  loading = GetTickCount(); wanted_sound = 2000;
  player_state = PLAYER_LOADING;
  sound_play(0);
}

void player_tell(ui_player *p)                         /* for the screen */
{
  int s = player_state;
  os_lock(LOCK_PLAY);
  memset(p, 0, sizeof *p);
  p->text = text;
  p->show = s == PLAYER_PLAYING ? SHOW_PAUSE : s == PLAYER_PAUSED ? SHOW_PLAY : s == PLAYER_LOADING && !(halt && !begin) ? SHOW_BUSY : text[0] ? SHOW_PLAY : SHOW_NOTHING;
  p->active = s != PLAYER_IDLE;
  if (list_count) {
    p->now = *now_item();
    int here = !begin && item_same(&cur, now_item());
    p->film = is_film();
    p->next = after(0, 0) != -1;
    p->at = here && started && s != PLAYER_IDLE ? film_ms() : list_from;
    if (here) {
      p->length = cur_length; p->rotate = cur_rotate;
      str_copy(p->title, sizeof p->title, tags.title); str_copy(p->artist, sizeof p->artist, tags.artist); str_copy(p->album, sizeof p->album, tags.album);
    }
    if (p->length && p->at > p->length) p->at = p->length;
  }
  os_unlock(LOCK_PLAY);
}

int player_now(item *i, char *title, char *artist, char *album)      /* what is loading, playing or paused, for the driver display, from any thread; texts of 100. 0: nothing, or it is being stopped */
{
  os_lock(LOCK_PLAY);
  int any = list_count && player_state != PLAYER_IDLE && (begin || !halt), here = any && item_same(&cur, now_item());
  if (any) *i = *now_item();
  str_copy(title, 100, here ? tags.title : ""); str_copy(artist, 100, here ? tags.artist : ""); str_copy(album, 100, here ? tags.album : "");
  os_unlock(LOCK_PLAY);
  return any;
}

void player_start(void)
{
  wake = CreateEventW(0, 0, 0, 0);
  fetch_start();
  thread_start("player", reader, 0, 384 * 1024, 249);
}
