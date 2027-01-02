/* cloud_test.c - core/cloud.c with all it stands on, against the server in $CLOUD. See cloud_test.py, which builds and runs it: cloud_test PART DATA-FOLDER */
#include "../core/cloud.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
void host_folders(const char *project, const char *data);
static int fails, checks, real, live;
static char data_at[400];
#define check(ok, ...) do { checks++; if (!(ok)) { fails++; printf("FAIL  line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); fflush(stdout); } } while (0)
#define same(a, b) do { const char *a_ = (a), *b_ = (b); check(str_eq(a_, b_), "\"%s\" is not \"%s\"", a_, b_); } while (0)
#define UNTIL(what, secs) do { u32 t_ = os_ticks(); while (!(what) && os_ticks() - t_ < (u32)(secs) * 1000) os_sleep(5); check(what, "%s did not come in %d s", #what, secs); } while (0)

/* ---- the server's other side: tests/mock_nextcloud.py ---- */
static http *side;
static char *mock(const char *path)                    /* the answer; stays until the next */
{
  static u8 *last;
  static server s;
  u32 n;
  int status;
  if (!side) side = http_new(0);
  server_parse(&s, getenv("CLOUD_SIDE") ? getenv("CLOUD_SIDE") : getenv("CLOUD")); s.base[0] = 0;
  os_free(last);
  last = http_all(side, &s, "GET", path, "", 0, 4u << 20, &n, &status);
  if (!last) { printf("FAIL  the mock does not answer to %s: %d\n", path, status); fails++; return ""; }
  return (char *)last;
}
static int seen(const char *what) { char *t = mock("/mock/state"); return str_find(t, what) >= 0; }
static page *fill(int how, const char *path, const char *name)
{
  page *p = os_alloc(sizeof *p);
  p->fill = how;
  str_copy(p->about.path, sizeof p->about.path, path); str_copy(p->about.name, sizeof p->about.name, name);
  p->about.kind = how == FILL_TEXT ? K_TEXT : K_FOLDER;
  cloud_fill(p);
  UNTIL(!p->busy, 60);
  return p;
}
static void more(page *p) { cloud_fill(p); UNTIL(!p->busy, 60); }
static item *find(page *p, const char *name) { for (int k = 0; k < p->rows; k++) for (int i = 0; i < p->r[k].count; i++) if (str_eq(p->r[k].items[i].name, name)) return &p->r[k].items[i]; return 0; }
static int done(void) { cloud_result r; UNTIL((cloud_did(&r), !r.busy), 60); return r.ok; }
static const char *said(void) { static cloud_result r; cloud_did(&r); return r.text; }
static void sign_in(void)
{
  str_copy(g_set.address, sizeof g_set.address, getenv("CLOUD"));
  cloud_password(getenv("CLOUD_USER"), getenv("CLOUD_PASSWORD"));
  UNTIL(login_state == LOGIN_IN || login_state == LOGIN_FAILED, 60);
  check(login_state == LOGIN_IN, "signing in: %s", login_text);
}
static void start(void) { settings_load(); cloud_start(); }

/* ---- without a server ---- */
static char out[4000];
static void one_event(void *ctx, const ics_event *e)
{
  int y, m, d, n = (int)strlen(out);
  (void)ctx;
  day_date((int)(e->begin / 86400), &y, &m, &d);
  fmt(out + n, (int)sizeof out - n, "%04d%02d%02dT%02d%02d+%d%s%s;", y, m, d, e->begin / 3600 % 24, e->begin / 60 % 60, (int)(e->end - e->begin) / 60, e->all_day ? "D" : "", e->name[0] ? e->name : "");
}
static u32 at(int y, int m, int d) { return (u32)day_number(y, m, d) * 86400u; }
static const char *events_in(const char *text, u32 from, u32 to, int offset)
{
  u32 n = (u32)strlen(text) + 1;
  char *t = malloc(n);                                 /* exactly as long: ASan sees every byte too far */
  memcpy(t, text, n);
  out[0] = 0;
  ics_read(t, n, from, to, offset, one_event, 0);
  free(t);
  return out;
}
#define EV(lines) "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nUID:a\r\n" lines "\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n"
#define ZONE_RO "BEGIN:VTIMEZONE\nTZID:Europe/Bucharest\nBEGIN:DAYLIGHT\nTZOFFSETFROM:+0200\nTZOFFSETTO:+0300\nDTSTART:19700329T030000\nRRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=-1SU\nEND:DAYLIGHT\nBEGIN:STANDARD\nTZOFFSETFROM:+0300\nTZOFFSETTO:+0200\nDTSTART:19701025T040000\nRRULE:FREQ=YEARLY;BYMONTH=10;BYDAY=-1SU\nEND:STANDARD\nEND:VTIMEZONE\n"
static void test_ics(void)
{
  u32 a = at(2026, 3, 2), b = at(2026, 3, 16);         /* a Monday, two weeks */
  same(events_in(EV("DTSTART:20260303T100000Z\r\nDTEND:20260303T113000Z\r\nSUMMARY:One\\, two\\; three\\\\ \r\n  four"), a, b, 0), "20260303T1000+90One, two; three\\  four;");
  same(events_in(EV("DTSTART:20260303T100000\r\nDURATION:PT1H30M\r\nSUMMARY:x"), a, b, 120), "20260303T0800+90x;");
  same(events_in(EV("DTSTART;VALUE=DATE:20260303\r\nSUMMARY:x"), a, b, 120), "20260302T2200+1440Dx;");
  same(events_in(EV("DTSTART;VALUE=DATE:20260303\r\nDTEND;VALUE=DATE:20260306\r\nSUMMARY:x"), a, b, 0), "20260303T0000+4320Dx;");
  same(events_in(EV("DTSTART:20260301T100000Z\r\nDTEND:20260302T000000Z"), a, b, 0), "");
  same(events_in(EV("DTSTART:20260301T100000Z\r\nDTEND:20260302T000100Z"), a, b, 0), "20260301T1000+841;");
  same(events_in(EV("DTSTART:20260303T100000Z\r\nSTATUS:CANCELLED"), a, b, 0), "");
  same(events_in(EV("DTSTART:20100101T100000Z\r\nDTEND:20100101T101500Z\r\nRRULE:FREQ=DAILY;INTERVAL=5"), a, b, 0), "20260303T1000+15;20260308T1000+15;20260313T1000+15;");
  same(events_in(EV("DTSTART:20260301T100000Z\r\nRRULE:FREQ=DAILY;COUNT=3"), a, b, 0), "20260302T1000+0;20260303T1000+0;");
  same(events_in(EV("DTSTART:20260223T100000Z\r\nRRULE:FREQ=WEEKLY;BYDAY=MO,WE;UNTIL=20260309T100000Z"), a, b, 0), "20260302T1000+0;20260304T1000+0;20260309T1000+0;");
  same(events_in(EV("DTSTART:20260223T100000Z\r\nRRULE:FREQ=WEEKLY;INTERVAL=2;BYDAY=MO,SU;WKST=SU"), a, b, 0), "20260308T1000+0;20260309T1000+0;");
  same(events_in(EV("DTSTART:20260223T100000Z\r\nRRULE:FREQ=WEEKLY;INTERVAL=2;BYDAY=MO,SU;WKST=MO"), a, b, 0), "20260309T1000+0;20260315T1000+0;");
  same(events_in(EV("DTSTART:20250110T100000Z\r\nRRULE:FREQ=MONTHLY;BYDAY=2TU"), a, b, 0), "20260310T1000+0;");
  same(events_in(EV("DTSTART:20250131T100000Z\r\nRRULE:FREQ=MONTHLY"), at(2026, 2, 1), at(2026, 5, 1), 0), "20260331T1000+0;");
  same(events_in(EV("DTSTART:20250131T100000Z\r\nRRULE:FREQ=MONTHLY;BYMONTHDAY=-1"), at(2026, 2, 1), at(2026, 5, 1), 0), "20260228T1000+0;20260331T1000+0;20260430T1000+0;");
  same(events_in(EV("DTSTART:20250131T100000Z\r\nRRULE:FREQ=MONTHLY;BYDAY=MO,TU,WE,TH,FR;BYSETPOS=-1"), at(2026, 2, 1), at(2026, 4, 1), 0), "20260227T1000+0;20260331T1000+0;");
  same(events_in(EV("DTSTART;VALUE=DATE:20040229\r\nRRULE:FREQ=YEARLY"), at(2026, 1, 1), at(2028, 12, 1), 0), "20280229T0000+1440D;");
  same(events_in(EV("DTSTART:20200308T100000Z\r\nRRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=2SU"), a, b, 0), "20260308T1000+0;");
  same(events_in(EV("DTSTART:20260302T100000Z\r\nRRULE:FREQ=DAILY;COUNT=4\r\nEXDATE:20260303T100000Z,20260304T100000Z"), a, b, 0), "20260302T1000+0;20260305T1000+0;");
  same(events_in(EV("DTSTART:20260302T100000Z\r\nRDATE:20260304T120000Z"), a, b, 0), "20260302T1000+0;20260304T1200+0;");
  same(events_in("BEGIN:VCALENDAR\nBEGIN:VEVENT\nUID:a\nDTSTART:20260302T100000Z\nRRULE:FREQ=DAILY;COUNT=3\nSUMMARY:s\nEND:VEVENT\nBEGIN:VEVENT\nUID:a\nRECURRENCE-ID:20260303T100000Z\nDTSTART:20260303T150000Z\nSUMMARY:moved\nEND:VEVENT\nEND:VCALENDAR\n", a, b, 0),
       "20260302T1000+0s;20260304T1000+0s;20260303T1500+0moved;");
  /* the clock changes on 29 March: 10 in the morning is another UTC time after it */
  same(events_in("BEGIN:VCALENDAR\n" ZONE_RO "BEGIN:VEVENT\nUID:a\nDTSTART;TZID=\"Europe/Bucharest\":20260327T100000\nDTEND;TZID=Europe/Bucharest:20260327T110000\nRRULE:FREQ=DAILY;COUNT=4\nEND:VEVENT\nEND:VCALENDAR\n", a, at(2026, 4, 9), 0),
       "20260327T0800+60;20260328T0800+60;20260329T0700+60;20260330T0700+60;");
  same(events_in(EV("DTSTART:20260303T100000Z\r\nBEGIN:VALARM\r\nDTSTART:20260304T100000Z\r\nSUMMARY:alarm\r\nEND:VALARM\r\nSUMMARY:right"), a, b, 0), "20260303T1000+0right;");
  same(events_in("", a, b, 0), "");
  same(events_in("BEGIN:VEVENT\nDTSTART:20269999T100000Z\nEND:VEVENT", a, b, 0), "");
}

typedef struct { const char *p; int left, step; } source;
static int from_text(void *ctx, char *p, int cap) { source *s = ctx; int n = s->left < s->step ? s->left : s->step; if (n > cap) n = cap; memcpy(p, s->p, (size_t)n); s->p += n; s->left -= n; return n; }
static const char *read_xml(const char *t, int step)
{
  static xml x;
  source s = { t, (int)strlen(t), step };
  int e, n = 0, was = 0;
  xml_start(&x, from_text, &s);
  out[0] = 0;
  while ((e = xml_next(&x)) > 0) {
    if (e == XML_OPEN) n += fmt(out + n, (int)sizeof out - n, "<%d:%s%s%s", x.ns, x.name, x.attr[0] ? " " : "", x.attr);
    if (e == XML_CLOSE) n += fmt(out + n, (int)sizeof out - n, ">");
    if (e == XML_TEXT) n += fmt(out + n, (int)sizeof out - n, "%s%s", was == XML_TEXT ? "" : "'", x.text);
    was = e;
  }
  if (e == XML_BAD) fmt(out + n, (int)sizeof out - n, "!");
  return out;
}
static void test_xml(void)
{
  static const char *const T_[][2] = {
    { "<?xml version=\"1.0\"?>\n<d:a xmlns:d=\"DAV:\" xmlns:oc='http://owncloud.org/ns'><d:b/><oc:c>x &amp; &#x219;&#233;</oc:c></d:a>\n", "<1:a<1:b><2:c'x & șé>>" },
    { "<a xmlns=\"DAV:\"><b xmlns=\"urn:x\"><c/></b><d/></a>", "<1:a<5:b<5:c>><1:d>>" },
    { "<z:a xmlns:z=\"DAV:\"><z:b xmlns:z=\"http://nextcloud.org/ns\"/><z:b></z:b></z:a>", "<1:a<3:b><1:b>>" },
    { "<c:comp xmlns:c=\"urn:ietf:params:xml:ns:caldav\" other=\"1\" name=\"VEVENT\"/>", "<4:comp VEVENT>" },
    { "<a><![CDATA[1 < 2 ]] ]]]></a>", "<0:a'1 < 2 ]] ]>" }, { "<a><![CDATA[]]></a>", "<0:a>" }, { "<a>x<!-- - -- <b> -->y</a>", 0 }, { "<a>1<!-- c -->2</a>", "<0:a'12>" },
    { "<!DOCTYPE a [<!ENTITY x \"y\">]><a>&x;</a>", "!" }, { "<a>&x;</a>", "<0:a!" }, { "<a></b>", "<0:a!" }, { "<a>", "<0:a!" }, { "", "" }, { "x", "!" }, { "<a b></a>", "!" }, { "<a>&#0;&#xD800;</a>", 0 }, { "\xEF\xBB\xBF<a/>", "<0:a>" } };
  for (int i = 0; i < COUNT(T_); i++) for (int step = 1; step < 5000; step = step * 3 + 1) { const char *g = read_xml(T_[i][0], step); if (T_[i][1]) same(g, T_[i][1]); }
  static char deep[400];
  for (int i = 0; i < 100; i++) memcpy(deep + 3 * i, "<a>", 3);
  read_xml(deep, 100);
  check(out[strlen(out) - 1] == '!', "too deep is refused");
  static char lots[3000] = "<a><![CDATA[";
  for (int i = 12; i < 2000; i++) lots[i] = ']';
  memcpy(lots + 2000, "></a>", 6);
  read_xml(lots, 7);
  check(strlen(out) == 4 + 1 + (2000 - 12 - 2) + 1, "every ] of a long run is kept, but the two of the end: %d", (int)strlen(out));
}
static void test_paths(void)
{
  char p[400];
  static const struct { const char *href, *user, *is; } H[] = { { "/remote.php/dav/files/anna/a%20b/%c3%a5.txt", "anna", "/a b/å.txt" }, { "/nextcloud/remote.php/dav/files/anna/Photos/", "anna", "/Photos" }, { "/remote.php/dav/files/anna/", "anna", "/" }, { "/remote.php/dav/files/anna", "anna", "/" },
    { "/remote.php/dav/files/a%20b%40c/x", "a b@c", "/x" }, { "https://elsewhere/remote.php/dav/files/anna/x", "anna", "/x" }, { "/remote.php/dav/files/annabel/x", "anna", 0 }, { "/remote.php/dav/files/bob/x", "anna", 0 }, { "/remote.php/dav/files/anna/../bob/x", "anna", 0 },
    { "/remote.php/dav/files/anna/%2e%2e/x", "anna", 0 }, { "/remote.php/dav/files/anna/a//b", "anna", 0 }, { "/remote.php/dav/files/anna/a%00b", "anna", 0 }, { "/remote.php/dav/files/anna/a%0ab", "anna", 0 }, { "/remote.php/dav/files/anna/%ff", "anna", 0 }, { "/remote.php/dav/files/anna/%4", "anna", 0 },
    { "/etc/passwd", "anna", 0 }, { "", "anna", 0 }, { "/remote.php/dav/files/", "", 0 } };
  for (int i = 0; i < COUNT(H); i++) { int ok = read_href(H[i].href, H[i].user, p, sizeof p); check(ok == (H[i].is != 0), "href %d", i); if (ok && H[i].is) same(p, H[i].is); }
  check(!read_href("/remote.php/dav/files/anna/0123456789", "anna", p, 8), "a path that is too long is refused, not cut");
  char q[1500];
  check(dav_path(q, sizeof q, "a b", "/å/#?%") && str_eq(q, "/remote.php/dav/files/a%20b/%c3%a5/%23%3f%25"), "%s", q);
  check(!dav_path(q, 40, "anna", "/0123456789012345678901234567"), "no room");
  static const struct { const char *in, *host, *base; int tls, port; } A[] = { { "cloud.example.com", "cloud.example.com", "", 1, 443 }, { "https://c.x:8443/nextcloud/index.php/apps/files/?dir=/x", 0, 0, 0, 0 }, { "https://c.x:8443/nextcloud/index.php/apps/files", "c.x", "/nextcloud", 1, 8443 },
    { "http://10.0.0.2:81/login", "10.0.0.2", "", 0, 81 }, { "https://c.x/remote.php/dav/files/anna", "c.x", "", 1, 443 }, { "c.x/loginhere", "c.x", "/loginhere", 1, 443 }, { "ftp://x", 0, 0, 0, 0 }, { "a b", 0, 0, 0, 0 }, { "a\r\nX: y", 0, 0, 0, 0 }, { "", 0, 0, 0, 0 }, { "u:p@h", 0, 0, 0, 0 } };
  for (int i = 0; i < COUNT(A); i++) { server s; int ok = cloud_server(&s, A[i].in, 1); check(ok == (A[i].host != 0), "address %d", i); if (ok && A[i].host) { same(s.host, A[i].host); same(s.base, A[i].base); check(s.tls == A[i].tls && s.port == A[i].port, "address %d", i); } }
  /* behind a proxy */
  static const struct { const char *typed, *link, *is; } L[] = { { "https://c.x", "http://c.x/login/v2/flow/a", "https://c.x/login/v2/flow/a" }, { "https://c.x:8443", "http://C.x:80/s/a?b", "https://c.x:8443/s/a?b" }, { "https://c.x", "http://c.xy/s", "http://c.xy/s" }, { "http://c.x", "http://c.x/s", "http://c.x/s" }, { "https://c.x", "https://c.x:9/s", "https://c.x:9/s" }, { "https://c.x", "http://c.x@evil/s", "http://c.x@evil/s" } };
  for (int i = 0; i < COUNT(L); i++) { server s; str_copy(p, sizeof p, L[i].link); server_parse(&s, L[i].typed); raise_link(p, sizeof p, &s); same(p, L[i].is); }
  char head[400];
  login_head(head, sizeof head, "Aladdin", "open sesame");
  same(head, "OCS-APIRequest: true\r\nAuthorization: Basic QWxhZGRpbjpvcGVuIHNlc2FtZQ==\r\n");
  item v = { .kind = K_VIDEO, .id = 7 };
  check(cloud_transcode_path(q, sizeof q, &v, "0123abcd", "") && str_eq(q, "/index.php/apps/memories/api/video/transcode/0123abcd/7/index.m3u8"), "%s", q);
  check(cloud_transcode_path(q, sizeof q, &v, "0123abcd", "720p-000001.m4s?codecs=a,b") == 1, "a name from a list");
  check(!cloud_transcode_path(q, sizeof q, &v, "0123abcd", "../../x") && !cloud_transcode_path(q, sizeof q, &v, "0123abcd", "a b") && !cloud_transcode_path(q, sizeof q, &v, "0123abc", "") && !cloud_transcode_path(q, sizeof q, &v, "0123abcg", ""), "what is no name, and no client");
  check(!cloud_transcode_path(q, 60, &v, "0123abcd", ""), "no room");
  v.kind = K_SONG;
  check(!cloud_transcode_path(q, sizeof q, &v, "0123abcd", ""), "only films");
}
static void test_util(void)
{
  char t[200];
  int y, m, d;
  for (int day = -200000; day < 90000; day += 97) { day_date(day, &y, &m, &d); check(day_number(y, m, d) == day, "day %d", day); }
  day_date(20817, &y, &m, &d); check(y == 2026 && m == 12 && d == 30, "%d-%d-%d", y, m, d);
  check(read_date("Wed, 30 Dec 2026 10:20:30 GMT") == 20817u * 86400 + 10 * 3600 + 20 * 60 + 30 && !read_date("x") && !read_date(""), "a date from HTTP");
  check(read_iso("2026-12-30T10:20:30+00:00") == 20817u * 86400 + 37230 && read_iso("2026-12-30T10:20:30+02:00") == 20817u * 86400 + 37230 - 7200 && read_iso("2026-12-30T10:20:30-01:30") == 20817u * 86400 + 37230 + 5400 && !read_iso("2026"), "a date from JSON");
  /* a number that does not fit is cut like a text, and the length is that of what is there */
  for (int cap = 1; cap < 14; cap++) { char small[16]; memset(small, '#', sizeof small); int n = fmt(small, cap, "ab%d-%04x", -12345, 0xBEu); check(n == cap - 1 && (int)strlen(small) == n && !strncmp(small, "ab-12345-00be", strlen(small)) && small[cap] == '#', "a number in %d bytes: %d, %.13s", cap, n, small); }
  check(str_int("99999999999", 0) == 2147483647 && str_int("-99999999999", 0) < -2000000000 && str_int("x", 5) == 5, "numbers");
  check(str_big("5000000000") == 5000000000ull && str_big("99999999999999999999999") == ~0ull, "big numbers");
  static const char J[] = "{\"a\":{\"b\":[1,{\"c\":\"\\u00e5\\ud83d\\ude97\\n\\\"\"},true,null]},\"n\":-12,\"big\":5000000000}";
  jv o = json(J, sizeof J - 1), it = { 0, 0 }, list = json_key(json_key(o, "a"), "b");
  check(json_next(list, &it) && json_int(it, 0) == 1 && json_next(list, &it), "a list");
  same(json_str(json_key(it, "c"), t, sizeof t), "å\xF0\x9F\x9A\x97 \"");
  check(json_next(list, &it) && json_true(it) && json_next(list, &it) && !json_next(list, &it), "its end");
  static const char *const CUT[] = { "{\"", "{\"a", "{\"a\"", "{\"a\":", "{\"a\":\"" };
  for (int i = 0; i < COUNT(CUT); i++) { size_t n = strlen(CUT[i]); char *x = malloc(n); memcpy(x, CUT[i], n); json_str(json_key(json(x, (u32)n), "a"), t, sizeof t); check(!t[0], "broken off"); free(x); }
  check(json_int(json_key(o, "n"), 0) == -12 && json_mb(json_key(o, "big")) == 4768 && !json_key(o, "x").p, "keys");
  json_quote(t, sizeof t, "a\"b\\c\nå"); same(t, "\"a\\\"b\\\\c\\u000aå\"");
  static const char *const SORTED[] = { "/a", "/a/z", "Åka", "ake 9", "ake 10", "Ștefan", "stefan 2", "Zoë" };
  for (int i = 0; i < COUNT(SORTED) - 1; i++) check(by_name(SORTED[i], SORTED[i + 1]) < 0 && by_name(SORTED[i + 1], SORTED[i]) > 0, "%s before %s", SORTED[i], SORTED[i + 1]);
  /* letters, each folded to the one it is written with */
  static const char *const F[][2] = { { "ÀÅàå", "aaaa" }, { "ÇçČč", "cccc" }, { "ÉéĘę", "eeee" }, { "Ññ", "nn" }, { "ÖöØø", "oooo" }, { "ÜüŮů", "uuuu" }, { "ŠšȘșŞş", "ssssss" }, { "ŽžŻż", "zzzz" }, { "ȚțŢţ", "tttt" }, { "ĂăÂâÎî", "aaaaii" }, { "Łł", "ll" }, { "ÝýÿŸ", "yyyy" }, { "ĞğĐđ", "ggdd" }, { "Řř", "rr" }, { "İı", "ii" } };
  for (int i = 0; i < COUNT(F); i++) { const char *a = F[i][0], *b = F[i][1]; while (*b) { int c = plain_letter(&a); check(c == *b, "%s: %c", F[i][0], c); b++; } }
  int cut = 0;
  static const struct { const char *in; int n; const char *is; } X[] = { { "a\r\nb\rc", 6, "a\nb\nc" }, { "\xEF\xBB\xBFx", 4, "x" }, { "\xFF\xFE" "a\0\xE5\0\r\0\n\0", 10, "aå\n" }, { "\xFE\xFF\0a\xD8\x3D\xDE\x97\0\r\0\n", 12, "a\xF0\x9F\x9A\x97\n" }, { "Sm\xF6r \x80", 6, "Smör €" }, { "a\0b\1", 4, "a b " }, { "", 0, "" }, { "\xFF\xFE" "a", 3, "" } };
  for (int i = 0; i < COUNT(X); i++) { u8 *exact = malloc((size_t)X[i].n + 1); u8 *b = X[i].n ? realloc(exact, (size_t)X[i].n) : exact; memcpy(b, X[i].in, (size_t)X[i].n); make_text(b, (u32)X[i].n, t, sizeof t, &cut); same(t, X[i].is); free(b); }
  /* heap sort against what is known, and a bag that keeps only part */
  bag b = { .keep = 50, .how = SORT_NAME };
  item *i = calloc(1, sizeof *i);
  for (int k = 0; k < 997; k++) { fmt(i->name, sizeof i->name, "f %d", k * 389 % 997); fmt(i->path, sizeof i->path, "/%s", i->name); bag_put(&b, i); }
  check(bag_done(&b) && b.n == 50 && b.seen == 997, "50 of 997");
  for (int k = 0; k < b.n; k++) { fmt(t, sizeof t, "f %d", k); same(b.a[k].name, t); }
  free(b.a); free(i);
  g_set.lang = LANG_SV; size_text(t, sizeof t, 1536 * 1024, 0); same(t, "1,5 MB");
  g_set.lang = LANG_EN; size_text(t, sizeof t, 0, 1); same(t, "4.0 GB"); size_text(t, sizeof t, 3, 0); same(t, "1 kB"); size_text(t, sizeof t, 0, 0); same(t, "0 kB"); size_text(t, sizeof t, 0xFFFFFFFF, 0xFFFFFFFF); check(strlen(t) < 12, "%s", t);
  for (int l = 0; l < LANG_COUNT; l++) { g_set.lang = l; for (int k = 0; k < 7; k++) check(word_at(S_C_DAYS, k, t, 16)[0] && strlen(t) < 15, "day %d in language %d", k, l); for (int k = 0; k < 12; k++) check(word_at(S_C_MONTHS, k, t, 16)[0], "month %d in language %d", k, l); check(!word_at(S_C_MONTHS, 12, t, 16)[0] && !word_at(S_C_DAYS, 7, t, 16)[0], "no more than that, language %d", l); }
  g_set.lang = 0;
}
/* lesson a: a page never gets more rows than it has room for */
static void test_rows(void)
{
  page *p = os_alloc(sizeof *p);
  net *n = os_alloc(sizeof *n);
  item *i = calloc(1, sizeof *i);
  str_copy(i->path, sizeof i->path, "/x");
  for (int k = 0; k < ROWS + 4; k++) { bag b = { .keep = 4 }; bag_put(&b, i); int ok = bag_row(n, p, &b, 0, 0); check(ok == (k < ROWS), "row %d", k); }
  check(p->rows == ROWS, "%d rows", p->rows);
  free(i); page_free(p); os_free(n);
}
static void put_file(const char *name, const char *text) { char p[600]; snprintf(p, sizeof p, "%s/%s", data_at, name); if (!text) { unlink(p); return; } FILE *f = fopen(p, "wb"); fwrite(text, 1, strlen(text), f); fclose(f); }
static char *file(const char *name) { u32 n; char *t = (char *)os_load(name, &n); return t ? t : strdup(""); }
static void nobody(void) { memset(&g_set, 0, sizeof g_set); memset(g_others, 0, sizeof g_others); g_other_count = 0; token_for[0] = drive_text[0] = 0; g_set.check = 1; g_set.cal_days = 7; g_set.slide_secs = 5; }
static void somebody(void)
{
  nobody();
  str_copy(g_set.address, 160, "https://127.0.0.1:1"); str_copy(token_for, 160, g_set.address); str_copy(g_set.token, 100, "tok-one"); str_copy(g_set.user, 80, "anna"); str_copy(g_set.login, 80, "anna@x"); str_copy(g_set.name, 64, "Anna Ö"); str_copy(g_set.pin, 120, "1$aa$bb");
  g_set.pin_tries = 3; g_set.pin_auto = 2; g_set.delay = -125; g_set.reverse_pause = REVERSE_NONE; g_set.quality = QUALITY_720; g_set.lang = LANG_RO; str_copy(g_set.music, 200, "/Music = å");
  g_other_count = 1; str_copy(g_others[0].address, 160, "http://127.0.0.1:2"); str_copy(g_others[0].token, 100, "tok-two"); str_copy(g_others[0].user, 80, "bo"); str_copy(g_others[0].login, 80, "bo"); str_copy(g_others[0].name, 64, "Bo"); g_others[0].check = 0;
}
static void test_settings(void)
{
  somebody();
  settings g = g_set; login o = g_others[0];
  settings_save(); nobody(); settings_load();
  check(!memcmp(&g, &g_set, sizeof g) && g_other_count == 1 && !memcmp(&o, &g_others[0], sizeof o), "all is read as it was written");
  char *t = file("settings.txt");
  check(str_find(t, "pin=") == 0, "the PIN comes first");
  /* cut off at every byte, with the new file beside it: it is the new one that counts. Without one: the PIN is never quietly gone */
  put_file("settings.txt.new", t);
  for (int n = 0; n <= (int)strlen(t); n += 7) {
    char *c = strdup(t); c[n] = 0;
    put_file("settings.txt", c); nobody(); settings_load();
    check(!memcmp(&g, &g_set, sizeof g) && g_other_count == 1, "cut at %d, with a new one", n);
    free(c);
  }
  put_file("settings.txt", 0); nobody(); settings_load(); check(!memcmp(&g, &g_set, sizeof g), "only the new one is there");
  put_file("settings.txt", t); put_file("settings.txt.new", "pin=\r\naddress=x"); nobody(); settings_load(); check(!memcmp(&g, &g_set, sizeof g), "a new one that is not whole does not count");
  put_file("settings.txt.new", 0);
  for (int n = 6; n <= (int)strlen(t); n += 5) { char *c = strdup(t); c[n] = 0; put_file("settings.txt", c); nobody(); settings_load(); check(g_set.pin[0], "locked, cut at %d", n); free(c); }
  char big[700] = "pin="; for (int i = 4; i < 600; i++) big[i] = '7'; str_copy(big + 600, 60, "\r\nend=1\r\n");
  put_file("settings.txt", big); nobody(); settings_load(); check(strlen(g_set.pin) == sizeof g_set.pin - 1, "too long a PIN line is still a lock");
  put_file("settings.txt", "language=99\r\nslideshow=0\r\ndelay=501\r\ncalendar_days=-1\r\nsort=x\r\nother=\r\nother=a\tb\r\nend=1\r\n"); nobody(); settings_load();
  check(g_set.lang == 0 && g_set.slide_secs == 5 && g_set.delay == 0 && g_set.cal_days == 7 && g_other_count == 0, "numbers that cannot be are not taken");
  put_file("settings.txt", "language=2"); nobody(); settings_load(); check(g_set.lang == 2, "a last line without its end");
  /* an address that is being typed */
  somebody(); str_copy(g_set.address, 160, "https://elsewhere.test");
  char auth[500]; server s;
  cloud_login(&s, auth, sizeof auth); same(s.host, "elsewhere.test"); check(str_find(auth, "Authorization") < 0, "a token never goes to an address it is not for");
  settings_save(); nobody(); settings_load(); same(g_set.address, "https://127.0.0.1:1"); same(g_set.token, "tok-one");
  free(t);
  /* the way out of a forgotten PIN; none of the servers can be reached */
  somebody(); login_state = LOGIN_IN; settings_save();
  int who = cloud_who();
  cloud_forget_all();
  check(!g_set.pin[0] && !g_set.pin_tries && !g_set.pin_auto && !g_set.token[0] && !g_set.user[0] && !g_set.address[0] && !g_set.music[0] && !g_other_count && login_state == LOGIN_NONE && cloud_who() != who, "all is gone at once");
  check(g_set.lang == LANG_RO && g_set.delay == -125, "the rest stays");
  t = file("settings.txt"); check(str_find(t, "tok-") < 0 && str_find(t, "anna") < 0 && str_find(t, "pin=\r\n") == 0 && str_find(t, "bo\t") < 0, "and from the file"); free(t);
  os_sleep(300);
}

/* ---- broken answers ---- */
static u32 seed = 1;
static u32 rnd(u32 n) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed % n; }
static void nothing(void *ctx, const ics_event *e) { (void)ctx; for (const char *p = e->name; *p; ) check(utf8_next(&p) >= 0, "a name is UTF-8"); }
static char *mutant(const char *t, u32 n, u32 *size)
{
  static const char *const WORDS[] = { "&", "<", ">", "\"", "\\", "\n", "\r\n ", "&#x10FFFF;", "&#99999999999;", "<![CDATA[", "]]>", "<!--", "\\u", "\\ud83d", "[", "{", "]", "}", ":", ";", ",", "RRULE:FREQ=DAILY\n", ";INTERVAL=0", "COUNT=2147483647", "BYDAY=-53MO", "BEGIN:VEVENT\n", "END:VEVENT\n", "UNTIL=99999999", "99999999999999999999", "-", "DURATION:P99999999W\n", "\xFF", "\xF0\x9F", "FREQ=YEARLY;BYSETPOS=-1;", "EXDATE:", "RDATE:20260303T100000Z,", "BEGIN:VTIMEZONE\nTZID:x\nBEGIN:STANDARD\n" };
  char *m = malloc(n + 600);
  memcpy(m, t, n);
  for (u32 k = 1 + rnd(6); k--; ) {
    u32 p = n ? rnd(n) : 0;
    if (rnd(4) == 0) m[p] = (char)rnd(256);
    else if (rnd(6) == 0 && n > 2) { u32 l = rnd(n - p > 60 ? 60 : n - p); memmove(m + p, m + p + l, n - p - l); n -= l; }
    else if (rnd(12) == 0) n = p;
    else { const char *w = WORDS[rnd(COUNT(WORDS))]; u32 l = (u32)strlen(w); memmove(m + p + l, m + p, n - p); memcpy(m + p, w, l); n += l; }
  }
  *size = n;
  char *e = malloc(n + 1); memcpy(e, m, n); e[n] = 0; free(m);
  return e;
}
static void walk(jv v, int deep)
{
  char t[40];
  jv it = { 0, 0 };
  json_str(v, t, sizeof t); json_int(v, 0); json_true(v); json_mb(v); json_key(v, "ocs"); json_key(v, "message");
  for (const char *p = t; *p; ) check(utf8_next(&p) >= 0, "a text is UTF-8");
  if (deep < 6) for (int k = 0; k < 50 && json_next(v, &it); k++) walk(it, deep + 1);
}
static void test_fuzz(int secs)
{
  static const char ICS[] = "BEGIN:VCALENDAR\r\n" ZONE_RO "BEGIN:VEVENT\r\nUID:a\r\nDTSTART;TZID=Europe/Bucharest:20260227T100000\r\nDTEND;TZID=Europe/Bucharest:20260227T110000\r\nRRULE:FREQ=MONTHLY;INTERVAL=1;BYDAY=-1FR,2MO;BYSETPOS=1;UNTIL=20270101T000000Z;WKST=SU\r\nEXDATE:20260327T080000Z\r\nRDATE:20260304T120000Z\r\nSUMMARY:M\xC3\xB6te\\, x\r\nLOCATION:Y\r\nEND:VEVENT\r\nBEGIN:VEVENT\r\nUID:a\r\nRECURRENCE-ID:20260327T080000Z\r\nDTSTART;VALUE=DATE:20260328\r\nDURATION:P1DT2H\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
  static const char XML[] = "<?xml version=\"1.0\"?><d:multistatus xmlns:d=\"DAV:\" xmlns:oc=\"http://owncloud.org/ns\"><d:response><d:href>/remote.php/dav/files/anna/a%20b/</d:href><d:propstat><d:prop><d:resourcetype><d:collection/></d:resourcetype><oc:fileid>12</oc:fileid><d:getetag>&quot;ab&quot;</d:getetag></d:prop></d:propstat></d:response></d:multistatus>";
  static const char JS[] = "{\"ocs\":{\"meta\":{\"status\":\"ok\",\"message\":\"\\u00e5 \\ud83d\\ude97\"},\"data\":[{\"a\":1.5e3,\"b\":[true,false,null]},\"x\\\"y\",{\"id\":\"7\"}]}}";
  static xml x;
  u32 began = os_ticks(), n, longest = 0;
  int rounds = 0;
  seed = getenv("SEED") ? (u32)atoi(getenv("SEED")) : (u32)time(0) | 1;
  printf("      seed %u\n", seed);
  while (os_ticks() - began < (u32)secs * 1000) {
    char *t = mutant(ICS, sizeof ICS - 1, &n);
    u32 b = os_ticks();
    ics_read(t, n + 1, at(2026, 2, 1), at(2026, 5, 1), 120, nothing, 0);
    b = os_ticks() - b; if (b > longest) longest = b;
    free(t);
    t = mutant(XML, sizeof XML - 1, &n);
    source s = { t, (int)n, 1 + (int)rnd(300) };
    int e, k = 0;
    xml_start(&x, from_text, &s);
    while ((e = xml_next(&x)) > 0) { check(x.depth > 0 && x.depth < 41, "depth %d", x.depth); check(++k < 100000, "it ends"); char p[400]; if (e == XML_TEXT && read_href(x.text, "anna", p, sizeof p)) check(path_ok(p), "a path"); }
    check(xml_next(&x) == e, "the end stays the end");
    free(t);
    t = mutant(JS, sizeof JS - 1, &n);
    char *exact = malloc(n + 1); memcpy(exact, t, n); exact[n] = 0;      /* as http_rest gives it */
    walk(json(exact, n), 0);
    free(exact); free(t);
    rounds++;
  }
  printf("      %d rounds, the longest calendar took %u ms\n", rounds, longest);
  check(longest < 3000, "a calendar file cannot hold the app up: %u ms", longest);
}

/* ---- files ---- */
static void test_files(void)
{
  start(); sign_in();
  page *p = fill(FILL_FOLDER, "/", "");
  item *i;
  check(p->loaded && !p->error[0], "the top: %s", p->error);
  if (!real) {
    check(find(p, "Photos") && find(p, "Photos")->kind == K_FOLDER && find(p, "Bilar och däck") && find(p, "Mașini și drumuri") && find(p, "Notes 50% & more #1.txt"), "names of all kinds");
    check(!find(p, ".hidden.txt"), "hidden ones are hidden");
  }
  check(p->r[0].count == p->r[0].total, "all of it at once");
  for (int k = 1; k < p->r[0].count; k++) check(p->r[0].items[k - 1].kind == K_FOLDER || p->r[0].items[k].kind != K_FOLDER, "folders first");
  if ((i = find(p, "Notes 50% & more #1.txt"))) { check(i->kind == K_TEXT && i->size == 44 && i->id && i->etag[0] && i->can_delete && i->can_rename && i->can_share && i->can_write && !i->fav, "what is known of a file: size %u", i->size); check(str_find(i->sub, "1 kB, ") == 0, "%s", i->sub); }
  check(p->about.can_write, "things can be made here");
  page_free(p);
  if (!real) { g_set.hidden = 1; p = fill(FILL_FOLDER, "/", ""); check(find(p, ".hidden.txt") != 0 && find(p, ".hidden folder"), "and seen when asked for"); page_free(p); g_set.hidden = 0; }

  p = fill(FILL_FOLDER, "/a/b/c #3", "c #3"); check(find(p, "deep & far.txt") && find(p, "what?.txt"), "odd signs in a path: %s", p->error);
  if ((i = find(p, "what?.txt"))) { page *t = fill(FILL_TEXT, i->path, ""); check(t->text && str_eq(t->text, "question\n"), "its text: %s", t->error); page_free(t); }
  same(p->about.name, "c #3"); page_free(p);
  p = fill(FILL_FOLDER, "/Empty", ""); check(p->loaded && p->rows == 1 && p->r[0].count == 0, "an empty folder"); page_free(p);
  p = fill(FILL_FOLDER, "/nowhere", ""); check(!p->loaded && str_eq(p->error, T(S_C_GONE)), "no such folder: %s", p->error); page_free(p);
  p = fill(FILL_FOLDER, "/../bob", ""); check(!p->loaded && p->error[0], "a path that leads elsewhere is not asked for"); page_free(p);

  /* 700 files: in their order, whatever it is, each once. In parts when the parts are small */
  p = fill(FILL_FOLDER, "/Many files", "");
  check(p->r[0].count == 700 && p->r[0].total == 700, "%d of %d", p->r[0].count, p->r[0].total);
  if (p->r[0].count == 700) { same(p->r[0].items[1].name, "file 2.txt"); same(p->r[0].items[9].name, "file 10.txt"); same(p->r[0].items[699].name, "file 700.txt"); }
  page_free(p);
  for (int sort = 0; sort < SORTS; sort++) { g_set.sort = sort; p = fill(FILL_FOLDER, "/Many files", ""); for (int k = 1; k < p->r[0].count; k++) check(order(sort, &p->r[0].items[k - 1], &p->r[0].items[k]) < 0, "sort %d at %d", sort, k); page_free(p); }
  g_set.sort = 0;

  { /* photos of a time, and the oldest first */
    g_set.photo_sort = 1; p = fill(FILL_PHOTOS, "", ""); check(p->loaded && p->rows && p->r[0].count > 5, "%s", p->error); int n = p->rows ? p->r[0].count : 0; for (int k = 1; k < n; k++) check(p->r[0].items[k - 1].time <= p->r[0].items[k].time, "the oldest first");
    u32 a = n > 3 ? p->r[0].items[2].time : 0, b = n > 3 ? p->r[0].items[n - 2].time : 0; int want = 0; for (int k = 0; k < n; k++) want += p->r[0].items[k].time >= a && p->r[0].items[k].time < b; page_free(p);
    g_set.photo_sort = 0; p = os_alloc(sizeof *p); p->fill = FILL_PHOTOS; p->about.time = a; p->about.end = b; cloud_fill(p); UNTIL(!p->busy, 20); check(p->loaded && p->rows && want > 0 && p->r[0].count == want, "from one time to another: %d of %d, %s", p->rows ? p->r[0].count : -1, want, p->error);
    for (int k = 0; p->rows && k < p->r[0].count; k++) check(p->r[0].items[k].time >= a && p->r[0].items[k].time < b, "within it"); page_free(p); }
  p = fill(FILL_PHOTOS, "", "");
  check(p->loaded && p->r[0].count == 11, "%d photos: %s", p->rows ? p->r[0].count : -1, p->error);
  for (int k = 1; p->rows && k < p->r[0].count; k++) check(p->r[0].items[k - 1].time >= p->r[0].items[k].time, "the newest first");
  if (p->rows && p->r[0].count) {
    char at[1500], auth[600]; server s; u32 n; int status; http *h = http_new(0);
    i = &p->r[0].items[0];
    check(i->preview && cloud_preview_path(at, sizeof at, i, 256, 256, 0) && cloud_login(&s, auth, sizeof auth), "a preview's path");
    u8 *b = http_all(h, &s, "GET", at, auth, 0, 4u << 20, &n, &status); check(b && n > 1000 && b[0] == 0xFF && b[1] == 0xD8, "a preview: %d %s", status, http_error(h)); os_free(b);
    check(cloud_file_path(at, sizeof at, i), "a file's path");
    char head[800]; fmt(head, sizeof head, "%sRange: bytes=100-199\r\n", auth);
    b = http_all(h, &s, "GET", at, head, 0, 4u << 20, &n, &status); u32 from = 0, all = 0; check(b && status == 206 && n == 100 && http_range(h, &from, &all) && from == 100 && all == i->size && http_length(h) == 100, "a part of a file: %d, %u bytes from %u of %u", status, n, from, all); os_free(b);
    http_free(h);
  }
  page_free(p);
  str_copy(g_set.photos, sizeof g_set.photos, "/Photos/Österlen 2026"); p = fill(FILL_PHOTOS, "", ""); check(p->rows && p->r[0].count == 3 && find(p, "Åskmoln.jpg"), "only below a folder with ö in its name: %s", p->error); page_free(p); g_set.photos[0] = 0;

  p = fill(FILL_MUSIC, "", "");
  static const char *const SONGS[] = { "Interview.ogg", "Night drive.m4a", "Rain on the roof.wav", "01 Första turen.mp3", "02 Uphill.mp3", "10 Șosea.flac" };
  static const int PLAY[] = { 0, 1, 1, 1, 1, 1 };
  check(p->rows && p->r[0].count == COUNT(SONGS), "%d songs: %s", p->rows ? p->r[0].count : -1, p->error);
  for (int k = 0; p->rows && k < p->r[0].count && k < COUNT(SONGS); k++) { same(p->r[0].items[k].name, SONGS[k]); check(p->r[0].items[k].playable == PLAY[k], "%s: playable %d", SONGS[k], p->r[0].items[k].playable); }
  page_free(p);
  str_copy(g_set.music, sizeof g_set.music, "/Music/Zoë & the Bees/100% Honey"); p = fill(FILL_MUSIC, "", ""); check(p->rows && p->r[0].count == 3, "below a folder with & and %% in its name: %s", p->error); page_free(p); g_set.music[0] = 0;
  p = fill(FILL_FOLDER, "/Films", ""); check((i = find(p, "Film.mkv")) && i->kind == K_VIDEO && i->playable == 2 && (i = find(p, "Phone, upright.mov")) && i->playable == 1, "films, and how they can be played"); page_free(p);

  /* names: folders and playlists, too (senstream #56: "search also finds") */
  p = fill(FILL_SEARCH, "", "HONEY"); check(find(p, "100% Honey") && find(p, "100% Honey")->kind == K_FOLDER, "a folder is found: %s", p->error); page_free(p);
  p = fill(FILL_SEARCH, "", "all.m3u"); check(find(p, "All.m3u") != 0, "a playlist is found"); page_free(p);
  p = fill(FILL_SEARCH, "", "0%"); check(find(p, "100% Honey") && find(p, "Notes 50% & more #1.txt") && p->r[0].count == 2, "%% is only itself: %d", p->rows ? p->r[0].count : -1); page_free(p);
  p = fill(FILL_SEARCH, "", "<&>"); check(p->loaded && p->rows && !p->r[0].count, "nothing is found: %s", p->error); page_free(p);
  p = fill(FILL_SEARCH, "", "file ");
  check(p->rows && p->r[0].count == FEW && p->r[0].total > FEW, "the first part of many: %d", p->rows ? p->r[0].count : -1);
  for (int k = 0; k < 20 && p->rows && p->r[0].count < p->r[0].total; k++) more(p);
  int twice = 0; for (int a = 0; a < p->r[0].count; a++) for (int b = 0; b < a; b++) twice += p->r[0].items[a].id == p->r[0].items[b].id;
  check(p->r[0].count == 700 && p->r[0].total == 700 && !twice, "all of them, each once: %d of %d, %d twice", p->r[0].count, p->r[0].total, twice);      /* and the folder "Many files" is no "file " */
  page_free(p);

  p = fill(FILL_FAVES, "", ""); check(p->rows && p->r[0].count == 5 && find(p, "Documents") && find(p, "Readme.md") && find(p, "Readme.md")->fav, "%d favourites: %s", p->rows ? p->r[0].count : -1, p->error); page_free(p);
  p = fill(FILL_HOME, "", "");
  check(p->rows == 3 && p->r[0].title == S_C_RECENT && p->r[0].count == 16 && p->r[1].title == S_C_FAVES && p->r[2].title == S_C_COMING && p->r[2].count, "home: %d rows, %s", p->rows, p->error);
  page_free(p);

  p = fill(FILL_TEXT, "/Documents/latin1.txt", ""); check(p->text && str_eq(p->text, "Smörgåsbord på Öland"), "Latin-1: %s", p->error); page_free(p);
  p = fill(FILL_TEXT, "/Notes 50% & more #1.txt", ""); check(p->text && str_eq(p->text, "Hash, percent and ampersand.\nSecond line.\n") && !p->text_cut, "line ends"); page_free(p);
  p = fill(FILL_TEXT, "/Documents/long.txt", ""); check(p->text_cut && p->text_n > 262000 && p->text_n < 262144 && !p->text[p->text_n], "a long one is cut: %u", p->text_n); page_free(p);
  p = fill(FILL_TEXT, "/Documents/no such.txt", ""); check(!p->loaded && str_eq(p->error, T(S_C_GONE)), "%s", p->error); page_free(p);
}

/* ---- the calendar ---- */
static void test_events(void)
{
  start(); sign_in();
  g_set.cal_days = 14;
  page *p = fill(FILL_EVENTS, "", "");
  item *i;
  check(p->loaded && p->rows == 1, "events: %s", p->error);
  check((i = find(p, "Car service")) && i->kind == K_EVENT && i->end - i->time >= 1800 && str_find(i->sub, "Volvo Cluj, Calea Turzii 1") > 0, "an event with its place: %s", i ? i->sub : "");
  check((i = find(p, "Ziua Ioanei")) && i->all_day && local(i->time) % 86400 == 0 && str_find(i->sub, T(S_C_ALL_DAY)) > 0, "a whole day, from midnight in the car: %s", i ? i->sub : "");
  check((i = find(p, "Möte med Åsa; plan & budget")) && i->end - i->time == 4500, "one with a zone");
  check(find(p, "A long title that is folded over more than one line as the rules for calendar files want it") != 0, "a folded line");
  check(!find(p, "Long ago") && !find(p, "Called off"), "not what is over or called off");
  int daily = 0, weekly = 0;
  for (int k = 0; p->rows && k < p->r[0].count; k++) { i = &p->r[0].items[k]; daily += str_eq(i->name, "Stand-up"); weekly += str_eq(i->name, "Review"); check(!k || i[-1].time <= i->time, "in their order"); }
  check(daily >= 4 && daily <= 6 && weekly == 2, "what repeats: %d daily, %d weekly", daily, weekly);
  /* laid out here, and by the server if it can: the same */
  cloud_expand = 0;
  page *q = fill(FILL_EVENTS, "", "");
  check(q->rows && p->rows && q->r[0].count == p->r[0].count, "laid out here: %d, there: %d", q->rows ? q->r[0].count : -1, p->rows ? p->r[0].count : -1);
  for (int k = 0; q->rows && p->rows && k < p->r[0].count && k < q->r[0].count; k++) { item *a = &p->r[0].items[k], *b = &q->r[0].items[k]; check(a->time == b->time && a->end == b->end && a->all_day == b->all_day, "%s: %u-%u, %u-%u", a->name, a->time, a->end, b->time, b->end); }
  page_free(p); page_free(q);
  cloud_expand = 1;
}

/* ---- things that are done ---- */
static void test_acts(void)
{
  start(); sign_in();
  page *p = fill(FILL_FOLDER, "/", ""), *q;
  item *i = find(p, "Notes 50% & more #1.txt"), it;
  if (!i) return;
  it = *i;
  cloud_fave(&it, 1); check(done(), "a star: %s", said());
  q = fill(FILL_FAVES, "", ""); check(find(q, it.name) != 0, "it is there"); page_free(q);
  cloud_fave(&it, 0); check(done(), "and away: %s", said());
  q = fill(FILL_FAVES, "", ""); check(!find(q, it.name), "it is away"); page_free(q);
  char link[400];
  cloud_link(&it); check(done() && !str_find(said(), "http"), "a link: %s", said()); str_copy(link, sizeof link, said());
  cloud_link(&it); check(done(), "again"); same(said(), link);
  if (!real) { item l = it; str_copy(l.path, sizeof l.path, "/Documents/latin1.txt"); cloud_link(&l); check(!done() && str_find(said(), "disabled by the administrator") > 0, "the server's own words: %s", said()); }
  cloud_rename(&it, "Å new #name%.txt"); check(done(), "another name: %s", said());
  q = fill(FILL_FOLDER, "/", ""); check((i = find(q, "Å new #name%.txt")) && !find(q, "Notes 50% & more #1.txt"), "it has it"); if (i) it = *i; page_free(q);
  cloud_rename(&it, "Readme.md"); check(!done() && str_eq(said(), T(S_C_EXISTS)), "nothing is overwritten: %s", said());
  static const char *const BAD[] = { "", ".", "..", "a/b", "a\\b", "x\n", " x" };
  for (int k = 0; k < COUNT(BAD); k++) { cloud_rename(&it, BAD[k]); check(!done() && str_eq(said(), T(S_C_BAD_NAME)), "no name: %d", k); }
  item top = { .path = "/", .kind = K_FOLDER }; cloud_delete(&top); check(!done(), "all of it is never deleted");
  cloud_delete(&it); check(done(), "deleted: %s", said()); cloud_delete(&it); check(done(), "twice is no error");
  q = fill(FILL_FOLDER, "/", ""); check(!find(q, "Å new #name%.txt"), "it is gone"); page_free(q);
  cloud_new_folder("/Photos", "Vår & sommar"); check(done(), "a folder: %s", said()); cloud_new_folder("/Photos", "Vår & sommar"); check(!done() && str_eq(said(), T(S_C_EXISTS)), "again: %s", said());
  q = fill(FILL_FOLDER, "/Photos/Vår & sommar", ""); check(q->loaded && !q->r[0].count, "it is there"); it = q->about; page_free(q);
  cloud_delete(&it); check(done(), "and away");
  if (!real) {
    it = (item) { .path = "/Documents/locked.txt" }; cloud_delete(&it); check(!done() && str_eq(said(), T(S_C_LOCKED)), "%s", said());
    cloud_new_folder("/Empty", "x"); check(!done() && str_eq(said(), T(S_C_FORBIDDEN)), "%s", said());
    cloud_new_folder("/", "too much"); check(!done() && str_eq(said(), T(S_C_FULL)), "%s", said());
  }
  page_free(p);
  /* one at a time */
  if (!real) mock("/mock/set?delay=300");
  it = (item) { .path = "/Readme.md" }; cloud_result r; cloud_did(&r); int count = r.count;
  cloud_fave(&it, 1); cloud_fave(&it, 0); done(); cloud_did(&r); check(r.count == count + 1, "one at a time");
  if (!real) mock("/mock/clear");

  cloud_info c;
  cloud_account(); check(done(), "who I am: %s", said()); cloud_me(&c);
  same(c.name, "Anna Öberg"); same(c.server, "127.0.0.1"); same(c.version, "35.0.4"); check(c.known && c.used_mb < 1000 && c.status == STATUS_ONLINE && c.free_known == !real, "the account: used %u, status %d, free known %d", c.used_mb, c.status, c.free_known);
  for (int s = STATUS_DND; s >= 0; s--) { cloud_status(s); check(done(), "status %d: %s", s, said()); cloud_account(); done(); cloud_me(&c); check(c.status == s, "status %d is %d", s, c.status); }
  cloud_status(STATUS_CLEAR); check(done(), "status away: %s", said());

  p = fill(FILL_NOTICES, "", ""); int n = p->rows ? p->r[0].count : 0;
  check(n >= 2 && find(p, "Car service") && str_eq(find(p, "Car service")->sub, "Starts in 2 hours, at Volvo Cluj"), "%d notices: %s", n, p->error);
  if (n) { it = p->r[0].items[0]; cloud_dismiss(&it); check(done(), "one away: %s", said()); q = fill(FILL_NOTICES, "", ""); check(q->loaded && q->r[0].count == n - 1, "it is away"); page_free(q); }
  page_free(p);

  /* to the stick */
  char where[600];
  struct stat st;
  snprintf(where, sizeof where, "%s/stick", data_at); mkdir(where, 0755); 
  p = fill(FILL_FOLDER, "/Documents", ""); i = find(p, "long.txt"); if (!i) return; it = *i;
  unsetenv("STICK"); cloud_save(&it); check(!done() && str_eq(said(), T(S_C_NO_STICK)), "no stick: %s", said());
  setenv("STICK", where, 1);
  cloud_save(&it); check(done(), "saved: %s", said()); snprintf(where, sizeof where, "%s/stick/Senscloud/long.txt", data_at); check(!stat(where, &st) && st.st_size == it.size, "all of it: %d of %u", (int)st.st_size, it.size); cloud_did(&r); check(r.done == it.size >> 10 && r.whole == r.done, "%u of %u kB", r.done, r.whole); unlink(where);
  if (!real) {
    mock("/mock/set?cut=100000&times=3&only=long.txt"); cloud_save(&it); check(done(), "the connection broke three times: %s", said());
    FILE *f = fopen(where, "rb"); u32 bytes = 0, wrong = 0; char l[40], w[40]; for (int k = 0; f && fgets(l, sizeof l, f); k++) { snprintf(w, sizeof w, "line %06d of a long file\n", k); wrong += strcmp(l, w) != 0; bytes += (u32)strlen(l); } if (f) fclose(f);
    check(bytes == it.size && !wrong, "and every byte is right: %u, %u wrong", bytes, wrong); unlink(where);
    mock("/mock/clear"); mock("/mock/set?cut=1000&only=long.txt"); cloud_save(&it); os_sleep(300); cloud_do_cancel(); check(!done() && str_eq(said(), T(S_C_STOPPED)) && stat(where, &st), "stopped, and nothing is left: %s", said()); mock("/mock/clear");
  }
  it.size_high = 1; cloud_save(&it); check(!done() && str_eq(said(), T(S_C_TOO_BIG)), "%s", said());
  page_free(p);
  /* a whole folder, with those in it */
  if (!real) {
    p = fill(FILL_FOLDER, "/", ""); i = find(p, "Photos"); if (!i) return; it = *i; page_free(p);
    char base[500], cmd[1600]; snprintf(base, sizeof base, "%s/stick/Senscloud", data_at);
    cloud_save(&it); check(done() && !said()[0], "a folder: %s", said()); cloud_did(&r); int files = r.files; check(files >= 11 && r.done == r.whole, "%d files, %u of %u kB", files, r.done, r.whole);
    snprintf(cmd, sizeof cmd, "test $(find '%s/Photos' -type f | wc -l) -eq %d && test $(find '%s/Photos' -mindepth 1 -type d | wc -l) -ge 1 && test $(find '%s' -name '*.part' | wc -l) -eq 0", base, files, base, base); check(!system(cmd), "they lie there, in their folders");
    u32 t0 = os_ticks(); snprintf(cmd, sizeof cmd, "touch '%s/before'", base); system(cmd); cloud_save(&it); check(done(), "again: %s", said()); cloud_did(&r); snprintf(cmd, sizeof cmd, "test $(find '%s/Photos' -newer '%s/before' -type f | wc -l) -eq 0 && test $(find '%s/Photos' -type f | wc -l) -eq %d", base, base, base, files);
    check(!system(cmd) && r.files == files, "what is there is not fetched again (%u ms)", os_ticks() - t0);
    snprintf(cmd, sizeof cmd, "f=$(find '%s/Photos' -type f | head -1); rm \"$f\"", base); system(cmd); cloud_save(&it); check(done(), "with one gone: %s", said()); snprintf(cmd, sizeof cmd, "test $(find '%s/Photos' -newer '%s/before' -type f | wc -l) -eq 1", base, base); check(!system(cmd), "only that one is fetched");
    snprintf(cmd, sizeof cmd, "rm -r '%s/Photos'", base); system(cmd);
    mock("/mock/set?fail=404&only=.jpg&times=1"); cloud_save(&it); check(done() && said()[0], "one that cannot be had is left out, and it says so: %s", said()); cloud_did(&r); check(r.files == files - 1, "%d of %d", r.files, files); mock("/mock/clear");
    system(cmd); mock("/mock/set?delay=150"); cloud_save(&it); os_sleep(900); cloud_do_cancel(); check(!done() && str_eq(said(), T(S_C_STOPPED)), "stopped: %s", said()); mock("/mock/clear"); snprintf(cmd, sizeof cmd, "test $(find '%s' -name '*.part' | wc -l) -eq 0", base); check(!system(cmd), "nothing half is left");
    cloud_save(&it); check(done(), "and it goes on from there: %s", said()); cloud_did(&r); check(r.files == files, "all %d", r.files);
    snprintf(cmd, sizeof cmd, "rm -r '%s/Photos'", base); system(cmd); setenv("STICK_KB", "300", 1); cloud_save(&it); check(!done() && str_eq(said(), T(S_C_NO_STICK)), "too large for the stick: %s", said()); unsetenv("STICK_KB"); snprintf(cmd, sizeof cmd, "test ! -e '%s/Photos'", base); check(!system(cmd), "and nothing was begun");
    it = (item) { .kind = K_FOLDER, .path = "/No such folder", .name = "No such folder" }; it.who = cloud_who(); cloud_save(&it); check(!done() && said()[0], "one that is gone: %s", said());
    os_entry e[4]; check(!os_stick_open("../secret") && !os_stick_open("a/../../secret") && os_stick_list("..", e, 4) <= 0, "no way out of the folder");
  }
}

/* ---- "Driving" ---- */
static void test_drive(void)
{
  cloud_drive_on = 100; cloud_drive_off = 300;
  start(); sign_in();
#define DRIVE(moving, ms) do { u32 t_ = os_ticks(); while (os_ticks() - t_ < (u32)(ms)) { cloud_driving(moving); os_sleep(10); } while (drive_busy) os_sleep(5); } while (0)
  DRIVE(1, 400); check(!drive_text[0], "not unless it is switched on");
  DRIVE(0, 400); g_set.drive_status = 1;
  DRIVE(1, 60); DRIVE(0, 50); check(!drive_text[0], "not for a short way");
  DRIVE(1, 1500); check(drive_text[0], "it is set");
  if (!real) check(seen("\"message\": \"Driving\"") && seen("\"clearAt\": 1") + seen("\"clearAt\": 2") > 0, "on the server, with an end");
  DRIVE(0, 100); DRIVE(1, 200); check(drive_text[0], "a traffic light is no stop");
  char *t = file("settings.txt"); check(str_find(t, "driving=Driving") > 0, "kept, for when the car is switched off now"); free(t);
  DRIVE(0, 1500); check(!drive_text[0], "taken away");
  if (!real) {
    check(seen("\"message\": null"), "on the server");
    mock("/mock/status?message=Lunch&icon="); DRIVE(1, 800); DRIVE(0, 800); check(seen("\"message\": \"Lunch\""), "a message of the user's stays");
    mock("/mock/status?message=&icon="); DRIVE(1, 800); mock("/mock/status?message=Call%20me&icon="); DRIVE(0, 800); check(seen("\"message\": \"Call me\""), "also one from meanwhile");
    /* lesson c: another login must not get it, and the old one must not keep it */
    mock("/mock/status?message=&icon="); DRIVE(1, 800); check(drive_text[0], "set again");
    cloud_add(); UNTIL(!login_switching, 20); check(seen("\"message\": null") && !drive_text[0], "taken away before somebody else signs in");
    cloud_switch(0); UNTIL(!login_switching, 20); check(login_state == LOGIN_IN, "back");
  }
}

/* ---- signing in ---- */
static void approve(void)                              /* what the user does on the phone */
{
  server s; u32 n; int status; http *h = http_new(0);
  char path[200];
  const char *u = getenv("CLOUD_APPROVE");
  server_parse(&s, u); str_copy(path, sizeof path, s.base); s.base[0] = 0;
  http_wait(h, 60000);
  u8 *b = http_all(h, &s, "GET", path, "", 0, 65536, &n, &status);
  check(b && str_find((char *)b, "\"granted\": 1") >= 0, "granted: %s", b ? (char *)b : "");
  os_free(b); http_free(h);
}
/* two-factor sign-in is on: the password alone is refused, the phone and an app password get in, and all works after that */
static void test_twofactor(void)
{
  char token[100];
  start();
  if (!real) mock("/mock/2fa");
  str_copy(g_set.address, 160, getenv("CLOUD"));
  cloud_password(getenv("CLOUD_USER"), getenv("CLOUD_PASSWORD")); UNTIL(login_state == LOGIN_IN || login_state == LOGIN_FAILED, 60);
  check(login_state == LOGIN_FAILED && str_eq(login_text, T(S_C_WRONG)) && !g_set.token[0], "the password alone does not get in, and it says why: %s", login_text);
  cloud_connect(); UNTIL(login_state == LOGIN_LINK || login_state == LOGIN_FAILED, 30); check(login_state == LOGIN_LINK, "a link: %s", login_text);
  if (login_state != LOGIN_LINK) return;
  approve(); UNTIL(login_state == LOGIN_IN || login_state == LOGIN_FAILED, 30);
  check(login_state == LOGIN_IN && g_set.token[0] && str_eq(g_set.user, "anna"), "signed in with the phone: %s", login_text);
  for (int k = 0; k < 2; k++) {
    page *p = fill(FILL_HOME, "", ""); check(p->loaded && p->rows == 3, "home, with files, favourites and events: %d rows, %s", p->rows, p->error); page_free(p);
    p = fill(FILL_FOLDER, "/", ""); check(p->loaded && find(p, "Readme.md"), "files: %s", p->error); page_free(p);
    p = fill(FILL_TEXT, "/Readme.md", ""); check(p->text != 0, "a file: %s", p->error); page_free(p);
    p = fill(FILL_MUSIC, "", ""); check(p->loaded && p->r[0].count > 0, "music: %s", p->error); page_free(p);
    if (k) break;
    str_copy(token, sizeof token, g_set.token);
    cloud_password(getenv("CLOUD_USER"), token); os_sleep(50); UNTIL(login_state != LOGIN_WORKING, 30);
    check(login_state == LOGIN_IN && str_eq(g_set.token, token), "an app password gets in, too: %s", login_text);
  }
  cloud_logout(); UNTIL(login_state == LOGIN_NONE, 30); check(!g_set.token[0], "signed out");
}
static void test_login(void)
{
  char token[100];
  start();
  check(login_state == LOGIN_NONE, "nobody");
  str_copy(g_set.address, 160, "not an address"); cloud_connect(); UNTIL(login_state == LOGIN_FAILED, 10); same(login_text, T(S_C_ADDRESS));
  str_copy(g_set.address, 160, "http://127.0.0.1:1"); cloud_connect(); UNTIL(login_state == LOGIN_FAILED, 10); check(login_text[0], "nobody there");
  str_copy(g_set.address, 160, getenv("CLOUD"));
  cloud_connect(); UNTIL(login_state == LOGIN_LINK || login_state == LOGIN_FAILED, 30);
  check(login_state == LOGIN_LINK && str_find(login_url, "/login/v2/flow/") > 0, "a link: %s", login_text); same(login_server, "127.0.0.1");
  if (login_state != LOGIN_LINK) return;
  approve();
  UNTIL(login_state == LOGIN_IN, 30);
  check(g_set.token[0] && str_eq(g_set.user, "anna") && str_eq(g_set.name, "Anna Öberg"), "signed in: %s", login_text);
  str_copy(token, sizeof token, g_set.token);
  if (!real) check(seen("Senscloud in the car ("), "the app password has a name of its own");
  /* Connect, then Cancel: the login that was there is still there. Then Connect right after Cancel (lesson b, senstream #56) */
  cloud_connect(); cloud_cancel(); os_sleep(1500); check(login_state == LOGIN_IN && str_eq(g_set.token, token), "still there");
  cloud_add(); UNTIL(!login_switching, 20); check(login_state == LOGIN_NONE && !g_set.token[0] && g_other_count == 1, "room for another"); same(g_set.address, getenv("CLOUD"));
  cloud_connect(); UNTIL(login_state == LOGIN_LINK, 30);
  cloud_cancel(); cloud_switch(0); cloud_connect(); UNTIL(!login_switching, 20); os_sleep(1000);
  check(login_state == LOGIN_IN && str_eq(g_set.token, token) && !g_other_count, "the login that comes back is whole: state %d, %d others", login_state, g_other_count);
  cloud_add(); UNTIL(!login_switching, 20); cloud_switch(0); cloud_password("x", "y"); os_sleep(1000); check(login_state == LOGIN_IN && str_eq(g_set.token, token), "also with a password");
  /* and when the worker comes to it late: the press was for a login that is not there any more */
  int gen = login_gen; os_lock(LOCK_LOGIN); int my = ++turn; login_gen++; os_unlock(LOCK_LOGIN); put_job(JOB_CONNECT, 0, my, 0, 0); jobs[(jobs_in - 1) % JOBS].gen = gen; os_sleep(1500);
  check(login_state == LOGIN_IN && str_eq(g_set.token, token), "one that comes late touches nothing");

  /* a second one; the PIN and all other settings are the app's and stay */
  str_copy(g_set.pin, sizeof g_set.pin, "1$aa$bb"); g_set.pin_auto = 3; g_set.pin_tries = 2;
  int who = cloud_who();
  page *old = fill(FILL_FOLDER, "/", ""); item it = old->r[0].items[0];
  cloud_add(); UNTIL(!login_switching, 20); sign_in();
  check(str_eq(g_set.pin, "1$aa$bb") && g_set.pin_auto == 3 && g_set.pin_tries == 2, "the PIN stays when one is added");
  check(!str_eq(g_set.token, token), "each login has an app password of its own");
  check(g_other_count == 0, "the same person twice is one: %d others", g_other_count);
  check(cloud_who() != who, "who changed");
  /* lesson c: what was read with the old login does not go anywhere with the new one */
  char at[1500];
  check(!cloud_file_path(at, sizeof at, &it) && !at[0] && !cloud_preview_path(at, sizeof at, &it, 9, 9, 0), "no path for an old thing");
  cloud_delete(&it); check(!done(), "an old thing is not deleted"); page_free(old);
  net n = { .h = http_new(0), .gen = who }; check(!ask(&n, "GET", "/status.php", "", 0) && n.status < 0, "nothing is sent for an old login"); http_free(n.h);
  /* two servers' worth: another one beside it, as if it were Bo */
  login bo; memset(&bo, 0, sizeof bo); str_copy(bo.address, 160, getenv("CLOUD")); str_copy(bo.user, 80, "bo"); str_copy(bo.login, 80, "bo"); str_copy(bo.token, 100, "bo's"); g_others[0] = bo; g_other_count = 1;
  str_copy(token, sizeof token, g_set.token);
  cloud_switch(0); UNTIL(!login_switching, 20); same(g_set.user, "bo"); same(g_others[0].token, token); same(g_set.pin, "1$aa$bb");
  old = fill(FILL_FOLDER, "/", ""); check(!old->loaded && str_eq(old->error, T(S_C_SESSION)) && login_state == LOGIN_FAILED, "bo's session is over: %s", old->error); page_free(old);
  cloud_cancel(); check(login_state == LOGIN_NONE, "cancel does not bring back what is over");
  cloud_logout(); UNTIL(login_state == LOGIN_IN && !login_switching, 30); same(g_set.token, token); check(!g_other_count, "the next one");
  char *t = file("settings.txt"); check(str_find(t, token) > 0 && str_find(t, "bo's") < 0, "kept"); free(t);
  if (!real) mock("/mock/clear");
  cloud_logout(); UNTIL(login_state == LOGIN_NONE, 30); check(!g_set.token[0], "nobody");
  t = file("settings.txt"); check(str_find(t, token) < 0 && str_find(t, "pin=1$aa$bb") == 0, "the token is gone, the PIN not"); free(t);
  /* the app password is gone from the server, too */
  str_copy(g_set.token, 100, token); str_copy(g_set.login, 80, getenv("CLOUD_USER")); str_copy(g_set.user, 80, "anna"); str_copy(token_for, 160, g_set.address); login_state = LOGIN_IN;
  old = fill(FILL_FOLDER, "/", ""); check(!old->loaded && login_state == LOGIN_FAILED, "it was given back"); page_free(old);
  g_set.token[0] = 0; login_state = LOGIN_NONE;
  /* an app password typed in the place of a password */
  sign_in(); str_copy(token, sizeof token, g_set.token); cloud_password(getenv("CLOUD_USER"), token); os_sleep(50); UNTIL(login_state != LOGIN_WORKING, 30); check(login_state == LOGIN_IN && str_eq(g_set.token, token), "an app password is kept as it is: %s", login_text);
  cloud_password(getenv("CLOUD_USER"), "wrong"); os_sleep(50); UNTIL(login_state != LOGIN_WORKING, 30); check(login_state == LOGIN_FAILED && str_eq(login_text, T(S_C_WRONG)), "a wrong one: %s", login_text); check(str_eq(g_set.token, token), "and the login is still there"); cloud_cancel(); check(login_state == LOGIN_IN, "after Cancel");
  /* forgotten PIN: the app password is given back */
  cloud_forget_all(); check(login_state == LOGIN_NONE && !g_set.token[0] && !g_set.pin[0], "forgotten"); os_sleep(real ? 3000 : 800);
  str_copy(g_set.address, 160, getenv("CLOUD")); str_copy(token_for, 160, g_set.address); str_copy(g_set.token, 100, token); str_copy(g_set.login, 80, getenv("CLOUD_USER")); str_copy(g_set.user, 80, "anna"); login_state = LOGIN_IN;
  old = fill(FILL_FOLDER, "/", ""); check(!old->loaded, "and void"); page_free(old);
}

/* ---- a server that has troubles, or lacks things ---- */
static void test_faults(void)
{
  page *p;
  start();
  str_copy(g_set.address, 160, getenv("CLOUD"));
#define TRY(set, text) do { mock("/mock/clear"); mock("/mock/set?" set); cloud_password("anna", getenv("CLOUD_PASSWORD")); UNTIL(login_state == LOGIN_FAILED || login_state == LOGIN_IN, 40); check(login_state == LOGIN_FAILED && str_eq(login_text, T(text)), set ": %s", login_text); check(!seen("true]"), set ": no password was sent"); } while (0)
  TRY("maintenance=1", S_C_MAINTENANCE); TRY("old=1", S_C_TOO_OLD); TRY("fail=404&only=status.php", S_C_NOT_CLOUD); TRY("fail=301&only=status.php", S_C_USE_HTTPS); TRY("fail=0&only=status.php", S_N_SILENT); TRY("fail=503&only=status.php", S_C_MAINTENANCE);
  mock("/mock/clear"); mock("/mock/set?fail=404&only=login/v2"); cloud_connect(); UNTIL(login_state == LOGIN_FAILED, 20); same(login_text, T(S_C_NO_FLOW));
  mock("/mock/clear"); sign_in();
  mock("/mock/set?fail=500&only=dav"); p = fill(FILL_FOLDER, "/", ""); check(!p->loaded && str_find(p->error, "500") > 0, "%s", p->error);
  mock("/mock/clear"); more(p); check(p->loaded && !p->error[0] && find(p, "Photos"), "the same page again: %s", p->error); page_free(p);
  for (int cut = 0; cut < 9000; cut += 700) { char q[80]; fmt(q, sizeof q, "/mock/set?only=dav&cut=%d", cut); mock(q); p = fill(FILL_FOLDER, "/", ""); check(!p->loaded && !p->rows && p->error[0], "cut at %d: loaded %d", cut, p->loaded); page_free(p); mock("/mock/clear"); }
  page_free(fill(FILL_FOLDER, "/", "")); mock("/mock/set?fail=0&times=1&only=dav"); p = fill(FILL_FOLDER, "/", ""); check(p->loaded, "a connection that was closed is made again: %s", p->error); page_free(p); mock("/mock/clear");
  p = fill(FILL_SEARCH, "", "file "); int had = p->r[0].count; mock("/mock/set?fail=500&only=dav"); more(p); check(p->loaded && p->error[0] && p->r[0].count == had, "a next part that fails leaves what is there"); mock("/mock/clear"); more(p); check(!p->error[0] && p->r[0].count > had, "and comes when asked again"); page_free(p);
  /* a page that nobody wants any more, while the server thinks */
  mock("/mock/set?delay=4000"); p = os_alloc(sizeof *p); p->fill = FILL_FOLDER; str_copy(p->about.path, 9, "/"); cloud_fill(p); os_sleep(200); u32 t = os_ticks(); p->dropped = 1; UNTIL(!p->busy, 10); check(os_ticks() - t < 1500, "dropped at once: %u ms", os_ticks() - t); page_free(p); mock("/mock/clear");
  /* without the apps */
  mock("/mock/no_apps");
  p = fill(FILL_EVENTS, "", ""); check(p->loaded && !p->error[0] && p->rows == 0, "no calendars: %s", p->error); page_free(p);
  p = fill(FILL_NOTICES, "", ""); check(p->loaded && !p->error[0], "no notices: %s", p->error); page_free(p);
  p = fill(FILL_HOME, "", ""); check(p->loaded && p->rows == 2, "home without them: %s", p->error); page_free(p);
  cloud_status(STATUS_DND); check(!done() && str_eq(said(), T(S_C_NO_STATUS)), "%s", said());
  cloud_account(); check(done(), "%s", said());
  mock("/mock/reset"); sign_in();
  /* the transcoder */
  vod_gen = 0; cloud_account(); done(); UNTIL(cloud_transcoder(), 10);
  mock("/mock/set?vod=3"); vod_gen = 0; cloud_account(); done(); UNTIL(vod_gen == login_gen, 10); check(!cloud_transcoder(), "switched off there");
  mock("/mock/set?vod=0"); vod_gen = 0; cloud_account(); done(); UNTIL(vod_gen == login_gen, 10); check(!cloud_transcoder() && login_state == LOGIN_IN, "not there");
  mock("/mock/clear");
  /* a film through it, by the names in its lists */
  p = fill(FILL_FOLDER, "/Films", ""); item *i = find(p, "Film.mkv"); char at[1500], auth[600]; server s; u32 n; int status; http *h = http_new(0); http_wait(h, 30000);
  check(i && cloud_transcode_path(at, sizeof at, i, "0123456789abcdef", "") && cloud_login(&s, auth, sizeof auth), "a list's path"); u8 *b = http_all(h, &s, "GET", at, auth, 0, 65536, &n, &status); check(b && str_find((char *)b, "480p.m3u8") > 0, "a list: %d", status); os_free(b);
  check(cloud_transcode_path(at, sizeof at, i, "0123456789abcdef", "480p-init.m4s"), "a part's path"); b = http_all(h, &s, "GET", at, auth, 0, 1u << 20, &n, &status); check(b && n > 100 && !memcmp(b + 4, "ftyp", 4), "a part: %d", status); os_free(b); http_free(h); page_free(p);
  mock("/mock/revoke"); p = fill(FILL_FOLDER, "/", ""); check(!p->loaded && str_eq(p->error, T(S_C_SESSION)) && login_state == LOGIN_FAILED && str_eq(login_text, T(S_C_SESSION)), "the session is over: %s", p->error); page_free(p);
  sign_in();
}

/* ---- films through the Memories app of a real server: tests/server.py --memories ---- */
static u8 *part(http *h, const item *i, const char *name, u32 *n)
{
  char at[1500], auth[600]; server s; int status = 0; u8 *b = 0;
  check(cloud_transcode_path(at, sizeof at, i, "0123456789abcdef", name) && cloud_login(&s, auth, sizeof auth), "a path for %s", name);
  for (int k = 0; !b && k < 5; k++) { b = http_all(h, &s, "GET", at, auth, 0, 16u << 20, n, &status); if (status != 409) break; os_sleep(1000); }
  check(b != 0, "%s: %d %s", name, status, http_error(h));
  return b;
}
static void test_vod(void)
{
  static const char *const FILMS[] = { "Film.mkv", "HEVC.mp4", "Moov last.mp4" };
  start(); sign_in();
  UNTIL(vod_gen == login_gen, 60); check(cloud_transcoder(), "the transcoder is found");
  page *p = fill(FILL_FOLDER, "/Films", "");
  http *h = http_new(0); http_wait(h, 60000);
  for (int f = 0; f < COUNT(FILMS); f++) {
    item *i = find(p, FILMS[f]); u32 n; char name[120], map[120]; if (!i) continue;
    u8 *b = part(h, i, "", &n); if (!b) continue;
    const char *q = (char *)b; int lists = 0; name[0] = 0;
    while (*q) { char l[200]; int k = 0; while (*q && *q != '\n') { if (k < 199 && *q != '\r') l[k++] = *q; q++; } l[k] = 0; if (*q) q++; if (l[0] && l[0] != '#') { lists++; if (!name[0]) str_copy(name, sizeof name, l); } }
    os_free(b); check(lists, "qualities of %s", FILMS[f]); printf("      %s: %d lists, the first %s\n", FILMS[f], lists, name);
    b = part(h, i, name, &n); if (!b) continue;
    int at = str_find((char *)b, "URI=\""), parts = 0; map[0] = name[0] = 0;
    if (at > 0) { int k = 0; for (q = (char *)b + at + 5; *q && *q != '"' && k < 119; ) map[k++] = *q++; map[k] = 0; }
    for (q = (char *)b; *q; ) { char l[200]; int k = 0; while (*q && *q != '\n') { if (k < 199 && *q != '\r') l[k++] = *q; q++; } l[k] = 0; if (*q) q++; if (l[0] && l[0] != '#') { parts++; if (!name[0]) str_copy(name, sizeof name, l); } }
    os_free(b);
    if (map[0] && (b = part(h, i, map, &n))) { check(!memcmp(b + 4, "ftyp", 4), "it begins as MP4"); os_free(b); }
    if ((b = part(h, i, name, &n))) { printf("      %d parts, the first has %u bytes, box %.4s\n", parts, n, (char *)b + 4); check(n > 5000 && (map[0] ? !memcmp(b + 4, "moof", 4) || !memcmp(b + 4, "styp", 4) || !memcmp(b + 4, "sidx", 4) : b[0] == 0x47), "a part of the film"); os_free(b); }
  }
  http_free(h); page_free(p);
}

/* ---- over TLS, through something that calls itself 127.0.0.1 and has a certificate of its own ---- */
static void test_tls(void)
{
  start();
  str_copy(g_set.address, 160, getenv("CLOUD"));
  cloud_password("anna", getenv("CLOUD_PASSWORD")); UNTIL(login_state == LOGIN_FAILED || login_state == LOGIN_IN, 30);
  check(login_state == LOGIN_FAILED && str_eq(login_text, T(S_N_UNTRUSTED)), "not trusted: %s", login_text); check(!seen("status.php"), "and nothing was asked");
  g_set.check = 0; cloud_connect(); UNTIL(login_state == LOGIN_LINK || login_state == LOGIN_FAILED, 30);
  check(login_state == LOGIN_LINK && !str_find(login_url, "https://127.0.0.1:"), "the link for the phone is https: %s", login_text);
  char want[200]; server s; server_parse(&s, getenv("CLOUD")); fmt(want, sizeof want, "https://127.0.0.1:%d/", s.port); check(str_starts(login_url, want), "and has the port that was typed");
  approve(); UNTIL(login_state == LOGIN_IN, 30);
  page *p = fill(FILL_FOLDER, "/", ""); check(find(p, "Photos") != 0, "files: %s", p->error);
  item *i = find(p, "Readme.md"); if (i) { cloud_link(i); check(done() && str_starts(said(), want), "a link to share is https, too"); }
  page_free(p);
  p = fill(FILL_TEXT, "/Documents/long.txt", ""); check(p->text_n > 262000, "a long text: %s", p->error); page_free(p);
}

/* ---- a real server that is somebody's: everything in one folder of its own, which cloud_test.py takes away again ---- */
#define OWN "/senscloud-test-cloud"
static void upload(const char *path, const char *text)
{
  char at[1500];
  net *n = os_alloc(sizeof *n);
  n->h = http_new(0); n->gen = login_gen;
  dav_path(at, sizeof at, g_set.user, path);
  check(ask_only(n, "PUT", at, "Content-Type: text/plain\r\n", text), "a file for the test: %d", n->status);
  http_free(n->h); os_free(n);
}
static void test_live(void)
{
  page *p, *q;
  item *i = 0, it;
  cloud_info c;
  start();
  str_copy(g_set.address, 160, getenv("CLOUD"));
  cloud_connect(); UNTIL(login_state == LOGIN_LINK || login_state == LOGIN_FAILED, 30); check(login_state == LOGIN_LINK && !str_find(login_url, "https://"), "a link for the phone, with https"); 
  os_sleep(5000); check(login_state == LOGIN_LINK, "it waits"); cloud_cancel();
  sign_in(); if (login_state != LOGIN_IN) return;
  check(!str_eq(g_set.token, getenv("CLOUD_PASSWORD")), "an app password in the place of the password");
  p = fill(FILL_FOLDER, "/", ""); check(p->loaded && p->r[0].count > 0, "the top: %s", p->error); printf("      %d things at the top\n", p->rows ? p->r[0].count : 0);
  cloud_new_folder("/", &OWN[1]); check(done(), "a folder: %s", said());
  upload(OWN "/Smörgås & 50% #1.txt", "Åäö ș ț\r\nline 2\r\n"); upload(OWN "/two.txt", "2");
  q = fill(FILL_FOLDER, OWN, ""); check(q->r[0].count == 2 && (i = find(q, "Smörgås & 50% #1.txt")), "two files: %s", q->error); if (!i) return; it = *i;
  check(it.kind == K_TEXT && it.can_delete && it.can_rename && it.can_share && it.id && it.etag[0], "what is known of it"); page_free(q);
  q = fill(FILL_TEXT, it.path, ""); check(q->text && str_eq(q->text, "Åäö ș ț\nline 2\n"), "its text: %s", q->error); page_free(q);
  q = fill(FILL_SEARCH, "", "smörgås & 50%"); check(find(q, it.name) != 0, "found by its name: %s", q->error); page_free(q);
  cloud_fave(&it, 1); check(done(), "a star: %s", said()); q = fill(FILL_FAVES, "", ""); check(find(q, it.name) != 0, "among the favourites"); page_free(q); cloud_fave(&it, 0); check(done(), "and away");
  cloud_rename(&it, "två.txt"); check(done(), "another name: %s", said()); q = fill(FILL_FOLDER, OWN, ""); check((i = find(q, "två.txt")) != 0, "it has it"); if (i) it = *i; page_free(q);
  cloud_rename(&it, "two.txt"); check(!done() && str_eq(said(), T(S_C_EXISTS)), "nothing is overwritten: %s", said());
  cloud_link(&it); check(done() && !str_find(said(), "https://"), "a link, with https");
  net *n = os_alloc(sizeof *n); n->h = http_new(0); n->gen = login_gen;
  { char at[1300], id[20]; int k = put_path(at, sizeof at, put(at, sizeof at, 0, "/ocs/v2.php/apps/files_sharing/api/v1/shares?format=json&path="), it.path, 1); check(k > 0, "path"); u8 *t = ask_all(n, "GET", at, "", 0, 65536); jv e = { 0, 0 }; id[0] = 0; if (t && json_next(ocs(t), &e)) json_str(json_key(e, "id"), id, sizeof id); os_free(t);
    fmt(at, sizeof at, "/ocs/v2.php/apps/files_sharing/api/v1/shares/%s?format=json", id); check(id[0] && ask_only(n, "DELETE", at, "", 0), "the link is taken back: %d", n->status); }
  http_free(n->h); os_free(n);
  cloud_delete(&it); check(done(), "deleted: %s", said()); q = fill(FILL_FOLDER, OWN, ""); check(q->r[0].count == 1, "it is gone"); page_free(q);
  page_free(p);
  p = fill(FILL_PHOTOS, "", ""); check(p->loaded, "photos: %s", p->error); printf("      %d photos\n", p->rows ? p->r[0].count : 0);
  if (p->rows && p->r[0].count) { char at[1500], auth[600]; server s; u32 z; int status; http *h = http_new(0); i = &p->r[0].items[0]; cloud_preview_path(at, sizeof at, i, 256, 256, 1); cloud_login(&s, auth, sizeof auth); u8 *b = http_all(h, &s, "GET", at, auth, 0, 4u << 20, &z, &status); check(b && z > 500, "a preview: %d", status); os_free(b); http_free(h); }
  page_free(p);
  p = fill(FILL_MUSIC, "", ""); check(p->loaded, "music: %s", p->error); printf("      %d songs\n", p->rows ? p->r[0].count : 0); page_free(p);
  p = fill(FILL_EVENTS, "", ""); check(p->loaded && !p->error[0], "events without a calendar app: %s", p->error); printf("      %d events\n", p->rows ? p->r[0].count : 0); page_free(p);
  p = fill(FILL_NOTICES, "", ""); check(p->loaded && !p->error[0], "notices: %s", p->error); printf("      %d notices\n", p->rows ? p->r[0].count : 0); page_free(p);
  p = fill(FILL_HOME, "", ""); check(p->loaded && p->rows >= 1, "home: %s", p->error); page_free(p);
  cloud_account(); check(done(), "the account: %s", said()); cloud_me(&c); check(c.known && c.name[0], "is known"); printf("      version %s\n", c.version);
  cloud_status(STATUS_DND); check(done(), "do not disturb: %s", said()); cloud_account(); done(); cloud_me(&c); check(c.status == STATUS_DND, "it is");
  UNTIL(vod_gen == login_gen, 30); check(!cloud_transcoder(), "no transcoder there");
  cloud_logout(); UNTIL(login_state == LOGIN_NONE, 30);
}

int main(int argc, char **argv)
{
  setvbuf(stdout, 0, _IOLBF, 0);
  if (argc < 3) return 2;
  str_copy(data_at, sizeof data_at, argv[2]);
  host_folders(getenv("PROJECT"), argv[2]);
  real = getenv("CLOUD_REAL") != 0; live = str_eq(argv[1], "live");
  if (str_eq(argv[1], "rules")) {                      /* for a comparison with other programs: from, to, offset, then a file */
    u32 n; char *t = (char *)os_load(argv[3], &n);
    if (t) ics_read(t, n + 1, (u32)strtoul(argv[4], 0, 10), (u32)strtoul(argv[5], 0, 10), 0, one_event, 0);
    printf("%s\n", out);
    return 0;
  }
  if (str_eq(argv[1], "units")) { test_util(); test_xml(); test_ics(); test_paths(); test_rows(); test_settings(); }
  else if (str_eq(argv[1], "fuzz")) test_fuzz(argc > 3 ? atoi(argv[3]) : 20);
  else if (str_eq(argv[1], "files")) test_files();
  else if (str_eq(argv[1], "events")) test_events();
  else if (str_eq(argv[1], "acts")) test_acts();
  else if (str_eq(argv[1], "drive")) test_drive();
  else if (str_eq(argv[1], "login")) test_login();
  else if (str_eq(argv[1], "twofactor")) test_twofactor();
  else if (str_eq(argv[1], "faults")) test_faults();
  else if (str_eq(argv[1], "tls")) test_tls();
  else if (str_eq(argv[1], "vod")) test_vod();
  else if (live) test_live();
  else return 2;
  printf("%s  %s: %d checks, %d failed\n", fails ? "FAIL" : "ok  ", argv[1], checks, fails);
  return fails != 0;
}
