/* xml.c - see xml.h. No document types: a server has no reason to send one, and they are where the harm in XML is. */
#include "xml.h"

void xml_start(xml *x, int (*more)(void *, char *, int), void *ctx) { memset(x, 0, sizeof *x); x->more = more; x->ctx = ctx; }

static int look(xml *x)                                /* the next byte, which stays; -1: there is none */
{
  if (x->at == x->have) {
    int n = x->bad ? 0 : x->more(x->ctx, x->in, sizeof x->in);
    if (n <= 0) { if (n < 0) x->bad = 1; return -1; }
    x->at = 0; x->have = n;
  }
  return (u8)x->in[x->at];
}
static int take(xml *x) { int c = look(x); if (c >= 0) x->at++; return c; }
static int fail(xml *x) { x->bad = 1; return XML_BAD; }
static int is_space(int c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
static int is_name(int c) { return (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z') || c == '-' || c == '_' || c == '.' || c == ':' || c > 127; }
static u32 hash(u32 h, int c) { return (h ^ (u32)c) * 16777619u; }
#define HASH 2166136261u

/* after "&": the bytes that it stands for, 0: that is no entity */
static int entity(xml *x, char *out)
{
  char e[12];
  int n = 0, c;
  while ((c = take(x)) != ';') { if (c <= ' ' || n > 10) return 0; e[n++] = (char)c; }
  e[n] = 0;
  if (e[0] == '#') {
    u32 v = 0;
    int hex = e[1] == 'x' || e[1] == 'X', i = hex ? 2 : 1;
    if (!e[i]) return 0;
    for (; e[i]; i++) {
      int d = e[i] >= '0' && e[i] <= '9' ? e[i] - '0' : hex && (e[i] | 32) >= 'a' && (e[i] | 32) <= 'f' ? (e[i] | 32) - 'a' + 10 : -1;
      if (d < 0) return 0;
      if (v < 0x1000000) v = v * (hex ? 16u : 10u) + (u32)d;
    }
    return utf8_put(out, v ? v : 0xFFFD);
  }
  out[0] = str_eq(e, "amp") ? '&' : str_eq(e, "lt") ? '<' : str_eq(e, "gt") ? '>' : str_eq(e, "quot") ? '"' : str_eq(e, "apos") ? '\'' : 0;
  return out[0] != 0;
}

/* a name with its prefix: the hash of the whole, that of the prefix, and what comes after it */
static u32 read_name(xml *x, u32 *prefix, char *local, int cap)
{
  u32 h = HASH;
  int n = 0, c;
  *prefix = 0;
  while ((c = look(x)) >= 0 && is_name(c)) {
    x->at++;
    if (c == ':' && !*prefix) { *prefix = h; n = 0; }
    else if (n < cap - 1) local[n++] = (char)c;
    h = hash(h, c);
  }
  local[n] = 0;
  return h == HASH ? 0 : h;
}
static int which(const char *uri)
{
  return str_eq(uri, "DAV:") ? NS_DAV : str_eq(uri, "http://owncloud.org/ns") ? NS_OC : str_eq(uri, "http://nextcloud.org/ns") ? NS_NC : str_eq(uri, "urn:ietf:params:xml:ns:caldav") ? NS_CAL : uri[0] ? NS_OTHER : NS_NONE;
}
static void skip_spaces(xml *x) { while (is_space(look(x))) x->at++; }

static int open_tag(xml *x)
{
  u32 prefix, name = read_name(x, &prefix, x->name, sizeof x->name);
  int c;
  if (!name || x->depth >= (int)(sizeof x->open / sizeof *x->open)) return fail(x);
  x->depth++;
  x->attr[0] = 0;
  for (;;) {
    char a[16], v[130], e[4];
    u32 ap;
    int n = 0, quote;
    skip_spaces(x);
    c = take(x);
    if (c == '>') break;
    if (c == '/') { if (take(x) != '>') return fail(x); x->closing = 1; break; }
    if (c < 0) return fail(x);
    x->at--;
    u32 whole = read_name(x, &ap, a, sizeof a);
    if (!whole) return fail(x);
    skip_spaces(x);
    if (take(x) != '=') return fail(x);
    skip_spaces(x);
    quote = take(x);
    if (quote != '"' && quote != '\'') return fail(x);
    while ((c = take(x)) != quote) {
      int k = 1;
      if (c < 0 || c == '<') return fail(x);
      e[0] = (char)c;
      if (c == '&' && !(k = entity(x, e))) return fail(x);
      for (int i = 0; i < k; i++) if (n < (int)sizeof v - 1) v[n++] = e[i];
    }
    v[n] = 0;
    static const char XMLNS[] = "xmlns";
    u32 h = HASH;
    for (int i = 0; XMLNS[i]; i++) h = hash(h, XMLNS[i]);
    if (whole == h || ap == h) {
      u32 p = 0;
      if (ap == h) { p = HASH; for (int i = 0; a[i]; i++) p = hash(p, (u8)a[i]); }
      int k = 0;
      while (k < (int)(sizeof x->bound / sizeof *x->bound) && x->bound[k].depth) k++;
      if (k == (int)(sizeof x->bound / sizeof *x->bound)) return fail(x);
      x->bound[k].prefix = p; x->bound[k].ns = which(v); x->bound[k].depth = x->depth;
    } else if (!ap && str_eq(a, "name")) str_copy(x->attr, sizeof x->attr, v);
  }
  int best = 0;
  x->ns = NS_NONE;
  for (int k = 0; k < (int)(sizeof x->bound / sizeof *x->bound); k++)
    if (x->bound[k].depth > best && x->bound[k].prefix == prefix) { best = x->bound[k].depth; x->ns = x->bound[k].ns; }
  x->open[x->depth - 1].name = name; x->open[x->depth - 1].ns = x->ns;
  return XML_OPEN;
}
/* the element ends. The next event is one level up */
static int close_it(xml *x)
{
  x->ns = x->open[x->depth - 1].ns;
  for (int k = 0; k < (int)(sizeof x->bound / sizeof *x->bound); k++) if (x->bound[k].depth >= x->depth) x->bound[k].depth = 0;
  x->closing = 2;
  return XML_CLOSE;
}

/* after "<!": a comment or CDATA. 1: CDATA begins */
static int exclaim(xml *x)
{
  int c = take(x);
  if (c == '-') {
    if (take(x) != '-') return fail(x);
    for (int dashes = 0; (c = take(x)) != '>' || dashes < 2; ) { if (c < 0) return fail(x); dashes = c == '-' ? dashes + 1 : 0; }
    return 0;
  }
  if (c != '[') return fail(x);
  for (const char *w = "CDATA["; *w; w++) if (take(x) != *w) return fail(x);
  return 1;
}

int xml_next(xml *x)
{
  int c, n = 0, r;
  if (x->bad) return XML_BAD;
  if (x->closing == 2) { x->closing = 0; x->depth--; }
  else if (x->closing) return close_it(x);             /* <a/> */
  for (;;) {
    if (x->spaces) {                                   /* inside CDATA: up to "]]>" */
      while (n < (int)sizeof x->text - 4) {
        if ((c = take(x)) < 0) return fail(x);
        if (c == ']') { if (x->spaces == 3) x->text[n++] = ']'; else x->spaces++; continue; }      /* two are held back */
        int held = x->spaces - 1;
        x->spaces = 1;
        if (c == '>' && held == 2) { x->spaces = 0; break; }
        while (held--) x->text[n++] = ']';
        x->text[n++] = (char)c;
      }
      if (n) goto text;
      continue;
    }
    if ((c = look(x)) < 0) {
      if (x->bad || x->depth) return fail(x);
      if (n) goto text;
      return XML_END;
    }
    if (c != '<') {
      if (!x->depth) { if (!is_space(c) && c != 0xEF && c != 0xBB && c != 0xBF) return fail(x); x->at++; continue; }      /* before and after it: only space and a byte order mark */
      x->at++;
      if (c == '&') { if (!(r = entity(x, x->text + n))) return fail(x); n += r; }
      else x->text[n++] = c ? (char)c : ' ';
      if (n >= (int)sizeof x->text - 5) goto text;
      continue;
    }
    if (n) goto text;
    x->at++;
    c = look(x);
    if (c == '?') { int was = 0; while ((c = take(x)) != '>' || was != '?') { if (c < 0) return fail(x); was = c; } continue; }
    if (c == '!') { x->at++; r = exclaim(x); if (r < 0 || (r && !x->depth)) return fail(x); if (r) x->spaces = 1; continue; }
    if (c == '/') {
      u32 p, name;
      x->at++;
      name = read_name(x, &p, x->name, sizeof x->name);
      skip_spaces(x);
      if (take(x) != '>' || !x->depth || name != x->open[x->depth - 1].name) return fail(x);
      return close_it(x);
    }
    return open_tag(x);
  }
text:
  x->text[n] = 0; x->n = n;
  return XML_TEXT;
}
