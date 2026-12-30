/* cloud.h - the settings, the login, and what the Nextcloud server knows. cloud.c talks WebDAV, OCS and CalDAV on one worker thread. */
#pragma once
#include "http.h"
#include "text.h"
#ifdef __cplusplus
extern "C" {
#endif

/* ---- settings, kept in data\settings.txt ---- */
enum { SORT_NAME, SORT_NEWEST, SORT_SIZE, SORTS };
enum { REPEAT_OFF, REPEAT_ALL, REPEAT_ONE, REPEATS };
enum { REVERSE_VIDEO, REVERSE_ALL, REVERSE_NONE, REVERSES };
enum { QUALITY_AUTO, QUALITY_480, QUALITY_720, QUALITY_1080, QUALITIES };
typedef struct {
  /* the login. address: as typed; user: the uid, for WebDAV paths; login: the name to sign in with; name: to show; token: the app password */
  char address[160], token[100], user[80], login[80], name[64];
  int check;                                           /* only a server whose certificate is valid */
  int lang;                                            /* LANG_ */
  int sort, grid, hidden;                              /* folders: SORT_, 1 pictures in a grid, 1 show names that begin with a dot */
  int thumbs;                                          /* 0: no previews are fetched, to save data */
  int slide_secs;                                      /* slideshow: 3, 5, 10 or 30 s for each picture */
  int shuffle, repeat;                                 /* REPEAT_ */
  char music[200], photos[200];                        /* folders to look in, "" for everywhere */
  int photo_sort;                                      /* 0 newest first, 1 oldest first */
  int cal_days;                                        /* 1, 7, 14 or 30 days of the calendar ahead */
  int drive_status;                                    /* 1: the user status says "Driving" while the car moves. Off at first */
  int display;                                         /* 1: what plays is told to the driver display */
  int update_check;
  char skip_update[16];
  int delay;                                           /* ms, the picture of a film held back (or the sound, below 0): -300 to 500 in steps of 25 */
  int reverse_pause;                                   /* REVERSE_: what pauses while the reversing camera is on the screen */
  int quality;                                         /* QUALITY_: of a film that comes through the server's transcoder */
  char pin[120];                                       /* the PIN lock, of the app and not of a login: rounds, salt and hash as pin.c writes them. "" none; anything pin.c cannot read is a lock, too */
  int pin_tries;                                       /* wrong ones in a row */
  int pin_auto;                                        /* locks by itself: 0 when leaving, 1, 2, 3 after 1, 5, 15 minutes, 4 only at the start */
} settings;
extern settings g_set;
typedef struct { char address[160], token[100], user[80], login[80], name[64]; int check; } login;
#define OTHERS 3
extern login g_others[OTHERS];                         /* the other people signed in on this unit; g_set has the one using it now */
extern int g_other_count;
void settings_load(void);
void settings_save(void);                              /* at once, on this thread; a power cut leaves the old file or the new one. Do not hold LOCK_LOGIN */
void settings_tell(void);                              /* into the log: no server, user, name, folder or token */

/* ---- what there is ---- */
enum { K_FOLDER, K_IMAGE, K_SONG, K_TEXT, K_DOC, K_VIDEO, K_OTHER, K_EVENT, K_NOTICE };
typedef struct {
  char path[400];                                      /* a file: below the user's files, decoded UTF-8, begins with "/", no "/" at the end; "/" is the top */
  char name[160], sub[96];                             /* to show. sub: size and date, an event's time and place, a notice's text */
  char etag[48];
  u32 id;                                              /* fileid, or the notification's id */
  u32 size, size_high;                                 /* bytes */
  u32 time;                                            /* UTC, seconds since 1970: changed, or an event's begin */
  u32 end;                                             /* an event's end */
  int kind, fav, preview, shared;                      /* preview: the server can make a picture of it */
  int playable;                                        /* a song this app can decode: mp3, flac, wav (m4a too, once core/audio has AAC). A video: 1 its container may play directly
                                                        * (mp4, m4v, mov), 2 only through the server's transcoder, 0 not */
  int can_delete, can_write, can_share, all_day;       /* can_write: a file's content, or new things in a folder */
  int can_rename;
  int who;                                             /* cloud_who() when it was read. An item of another login is refused by cloud_file_path and all the others; 0: made by hand, not checked */
} item;
enum { SHAPE_LIST, SHAPE_SQUARE, SHAPE_WIDE };         /* one below the other, or cards in a row or grid */
typedef struct { int title; char more[400]; int shape, count, total, cap, got; item *items; float x, v; } row;      /* title: a text's id, 0 none. more: the folder "See all" opens, or "" */
#define ROWS 8
/* total > count: there is more. In FOLDER, FAVES, MUSIC it is how many there are; in PHOTOS and SEARCH the server does not say, and it is count + 1.
 * error with loaded 1: the next part did not come. The title ids of HOME are S_C_RECENT, S_C_FAVES, S_C_COMING. After FOLDER, about has the folder's rights.
 * PHOTOS: with about.time and about.end only those from that time (UTC) on, and before that one.
 * HOME: recent, favourites, coming events. FOLDER: about.path. PHOTOS and MUSIC: newest first / by folder and name, below the folder of the settings.
 * SEARCH: names with about.name in them. FAVES, EVENTS, NOTICES: all of them. TEXT: a text file, in page.text. */
enum { FILL_HOME, FILL_FOLDER, FILL_PHOTOS, FILL_MUSIC, FILL_SEARCH, FILL_FAVES, FILL_EVENTS, FILL_NOTICES, FILL_TEXT };
typedef struct page {
  int fill, busy, loaded, dropped;                     /* busy: the worker has it; its rows are the worker's then, but for one that only grows */
  item about;
  char *text; u32 text_n;                              /* FILL_TEXT: at most 256 kB, valid UTF-8, \n lines, ended with a 0; os_alloc'd. text_cut: there was more */
  int text_cut;
  char error[200];
  int rows;
  row r[ROWS];
  float y, v;
} page;
void page_free(page *p);

/* ---- the login ---- */
enum { LOGIN_NONE, LOGIN_WORKING, LOGIN_LINK, LOGIN_IN, LOGIN_FAILED };      /* LINK: login_url waits to be opened on a phone (Login Flow v2) */
extern volatile int login_state;
extern char login_url[400], login_text[200], login_server[64];      /* login_text: why it failed */
extern volatile int login_switching;                   /* 1 from cloud_switch or cloud_add until it is done */

void cloud_start(void);                                /* the worker */
/* all of these come back at once; the worker does it */
void cloud_fill(page *p);                              /* again on a loaded page with count < total: the next part is added */
void cloud_connect(void);                              /* reaches g_set.address, checks that it is a Nextcloud, and begins Login Flow v2 */
void cloud_password(const char *name, const char *password);      /* a password or an app password; a password is changed for an app password */
void cloud_cancel(void);
void cloud_logout(void);                               /* gives the app password back to the server, then the next one signed in, if any */
void cloud_forget_all(void);                           /* the way out of a forgotten PIN: all logins, the PIN and the folders of the settings are gone from the unit when it comes back
                                                        * (login_state is LOGIN_NONE then); the app passwords are given back to their servers after that, where they can be reached */
void cloud_switch(int other);
void cloud_add(void);
int cloud_who(void);                                   /* a number that changes with every change of login */

/* one thing at a time that the user waits for: what became of it is in cloud_did */
enum { DO_NOTHING, DO_FAVE, DO_DELETE, DO_LINK, DO_STATUS, DO_DISMISS, DO_SAVE, DO_FOLDER, DO_RENAME, DO_ACCOUNT };
void cloud_fave(const item *i, int on);
void cloud_delete(const item *i);                      /* goes to the server's trash bin */
void cloud_link(const item *i);                        /* makes a public read only link, or finds the one there is: in cloud_did.text */
void cloud_status(int which);                          /* STATUS_ */
void cloud_dismiss(const item *notice);
void cloud_save(const item *i);                        /* the file, or a folder with all that is in it, onto the USB stick. What is there already is not fetched again */
void cloud_new_folder(const char *in, const char *name);
void cloud_rename(const item *i, const char *name);
void cloud_account(void);                              /* fills cloud_me */
void cloud_do_cancel(void);                            /* DO_SAVE stops, and what was written of it is deleted */
enum { STATUS_ONLINE, STATUS_AWAY, STATUS_DND, STATUS_INVISIBLE, STATUS_CLEAR };
typedef struct { int what, busy, ok, count, files; u32 done, whole; char text[400]; } cloud_result;      /* files: of a folder, how many are on the stick by now */      /* count goes up with every one that ends. done of whole: kB. text: the link, or why it failed */
void cloud_did(cloud_result *r);
typedef struct { int known, status; char name[64], server[64], version[24]; u32 used_mb, free_mb; int free_known; } cloud_info;
void cloud_me(cloud_info *c);
void cloud_driving(int moving);                        /* called all the time; with g_set.drive_status it sets and clears the status */

/* ---- for threads of their own, with a connection of their own ---- */
int cloud_login(server *s, char *auth, int cap);       /* the server and the header lines that say who we are, of one login. 0: no server */
int cloud_file_path(char *out, int cap, const item *i);      /* for GET, below server.base: "/remote.php/dav/files/..." encoded. 0: too long */
int cloud_preview_path(char *out, int cap, const item *i, int w, int h, int crop);      /* a JPEG or PNG of about that size */
int cloud_transcoder(void);                            /* 1: the server has the Memories app and its transcoder is on. Found once per login, 0 until then */
/* the playlist (HLS) of a video, for GET. client: 8 or more hex digits, a new one for each film. profile: "" the list of all qualities, else a name from a list. 0: too long, or no video */
int cloud_transcode_path(char *out, int cap, const item *i, const char *client, const char *profile);
#ifdef __cplusplus
}
#endif
