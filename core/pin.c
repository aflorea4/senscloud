/* pin.c - see pin.h. g_set.pin is "1 <rounds> <salt, 32 hex digits> <hash, 64>": PBKDF2 with HMAC-SHA256. */
#include "pin.h"
#include "bearssl.h"

enum { LEAST = 10000, MOST = 100000, GOAL_MS = 220 };
volatile int pin_state;
static char work[PIN_DIGITS];                          /* the digits, only while they are worked on */
static int making;
static u32 wait_from, wait_for;

void pin_wipe(void *p, u32 n) { volatile u8 *b = p; while (n--) *b++ = 0; }

static int hex_in(const char *s, u8 *out, int n)
{
  for (int i = 0; i < 2 * n; i++) {
    int c = s[i], d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
    if (d < 0) return 0;
    out[i / 2] = (u8)(i & 1 ? out[i / 2] | d : d << 4);
  }
  return 1;
}
static int read_pin(const char *s, u32 *rounds, u8 salt[16], u8 hash[32])
{
  u32 r = 0;
  int i = 2;
  if (s[0] != '1' || s[1] != ' ') return 0;
  while (s[i] >= '0' && s[i] <= '9' && i < 9) r = r * 10 + (u32)(s[i++] - '0');
  if (s[i] != ' ' || r < 1000 || r > 10 * MOST) return 0;      /* more would only make one wait for ever */
  s += i + 1;
  if (strlen(s) != 32 + 1 + 64 || s[32] != ' ') return 0;
  *rounds = r;
  return hex_in(s, salt, 16) && hex_in(s + 33, hash, 32);
}
static void slow_hash(const char *digits, const u8 salt[16], u32 rounds, u8 out[32])
{
  static br_hmac_key_context key;                      /* static and wiped: one at a time, and nothing of it is left on a stack */
  static br_hmac_context h;
  static u8 u[32];
  static const u8 ONE[4] = { 0, 0, 0, 1 };
  br_hmac_key_init(&key, &br_sha256_vtable, digits, PIN_DIGITS);
  br_hmac_init(&h, &key, 0); br_hmac_update(&h, salt, 16); br_hmac_update(&h, ONE, 4); br_hmac_out(&h, u);
  memcpy(out, u, 32);
  while (--rounds) {
    br_hmac_init(&h, &key, 0); br_hmac_update(&h, u, 32); br_hmac_out(&h, u);
    for (int i = 0; i < 32; i++) out[i] ^= u[i];
  }
  pin_wipe(&key, sizeof key); pin_wipe(&h, sizeof h); pin_wipe(u, sizeof u);
}

static u32 wait_after(int tries) { static const u32 S[4] = { 30, 60, 300, 900 }; return tries < 5 ? 0 : S[tries - 5 < 3 ? tries - 5 : 3] * 1000; }
u32 pin_wait(u32 ticks)
{
  if (!wait_for) return 0;
  u32 gone = ticks - wait_from;
  if (gone > 0x80000000u) gone = 0;                    /* the clock of a touch can be a little behind */
  if (gone >= wait_for) { wait_for = 0; return 0; }
  return wait_for - gone;
}
static void begin_wait(void) { wait_from = os_ticks(); wait_for = wait_after(g_set.pin_tries); }
int pin_there(void)
{
  u32 r;
  u8 salt[16], hash[32];
  return !g_set.pin[0] ? PIN_NONE : read_pin(g_set.pin, &r, salt, hash) ? PIN_GOOD : PIN_DAMAGED;
}
void pin_start(void)
{
  if (g_set.pin_tries < 0) g_set.pin_tries = 5;        /* no count of ours */
  if (pin_there() != PIN_NONE) begin_wait();
}

static void make(void)
{
  static u8 salt[16], hash[32];
  static char text[sizeof g_set.pin];
  u32 t, n, rounds;
  os_random(salt, sizeof salt);
  for (n = 1000;; n *= 4) { t = os_ticks(); slow_hash(work, salt, n, hash); t = os_ticks() - t; if (t >= 20 || n > 50000) break; }
  rounds = t ? n / t * GOAL_MS : MOST;                 /* as many as this processor does in the time one is willing to wait */
  if (rounds < LEAST) rounds = LEAST;
  if (rounds > MOST) rounds = MOST;
  slow_hash(work, salt, rounds, hash);
  pin_wipe(work, sizeof work);
  int o = fmt(text, sizeof text, "1 %u ", rounds);
  for (int i = 0; i < 16; i++) o += fmt(text + o, (int)sizeof text - o, "%02x", salt[i]);
  o += fmt(text + o, (int)sizeof text - o, " ");
  for (int i = 0; i < 32; i++) o += fmt(text + o, (int)sizeof text - o, "%02x", hash[i]);
  os_lock(LOCK_LOGIN); str_copy(g_set.pin, sizeof g_set.pin, text); g_set.pin_tries = 0; os_unlock(LOCK_LOGIN);
  settings_save();
  os_log("[pin] a PIN is set, %u rounds", rounds);
  pin_wipe(hash, sizeof hash);
}
static int check(void)
{
  static u8 salt[16], hash[32], mine[32];
  u32 rounds = 0, differ = 1;
  /* counted as wrong and saved before it is even looked at: pulling the plug in between gives no free try */
  g_set.pin_tries = g_set.pin_tries < 1000 ? g_set.pin_tries + 1 : 1000;
  settings_save();
  if (read_pin(g_set.pin, &rounds, salt, hash)) {
    slow_hash(work, salt, rounds, mine);
    differ = 0;
    for (int i = 0; i < 32; i++) differ |= (u32)(mine[i] ^ hash[i]);      /* all of it, so that the time says nothing */
  }
  pin_wipe(work, sizeof work); pin_wipe(mine, sizeof mine);
  if (!differ) { g_set.pin_tries = 0; settings_save(); } else begin_wait();
  os_log("[pin] %s", differ ? "wrong" : "right");
  return !differ;
}
static void worker(void *unused)
{
  (void)unused;
  if (making) { make(); pin_state = PIN_MADE; } else pin_state = check() ? PIN_RIGHT : PIN_WRONG;
}
static int begin(const char *digits, int new_one)
{
  if (pin_state != PIN_IDLE) return 0;
  for (int i = 0; i < PIN_DIGITS; i++) if (digits[i] < '0' || digits[i] > '9') return 0;
  memcpy(work, digits, PIN_DIGITS);
  making = new_one;
  pin_state = PIN_WORKING;
  os_thread("pin", worker, 0);
  return 1;
}
int pin_check(const char *digits, u32 ticks) { return !pin_wait(ticks) && begin(digits, 0); }
int pin_make(const char *digits) { return begin(digits, 1); }
void pin_seen(void) { if (pin_state != PIN_WORKING) pin_state = PIN_IDLE; }
void pin_off(void)
{
  os_lock(LOCK_LOGIN); memset(g_set.pin, 0, sizeof g_set.pin); g_set.pin_tries = 0; os_unlock(LOCK_LOGIN);
  wait_for = 0;
  settings_save();
  os_log("[pin] there is no PIN any more");
}
