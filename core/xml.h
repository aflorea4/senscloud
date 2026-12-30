/* xml.h - reads XML a piece at a time: what a server says about thousands of files never has to be in memory at once. Nothing is allocated. */
#pragma once
#include "util.h"
enum { NS_NONE, NS_DAV, NS_OC, NS_NC, NS_CAL, NS_OTHER };
enum { XML_BAD = -1, XML_END, XML_OPEN, XML_CLOSE, XML_TEXT };
typedef struct {
  int (*more)(void *ctx, char *p, int cap);            /* bytes, 0 at the end, below 0 broken off */
  void *ctx;
  int ns, depth;                                       /* of the element. depth: 1 for the outermost, the same at its open and its close */
  char name[40];                                       /* without its prefix */
  char attr[64];                                       /* at XML_OPEN: its attribute "name", or "" */
  char text[260]; int n;                               /* XML_TEXT: a piece of it, with a 0 after it. A letter may be cut in two, the rest comes with the next piece */
  /* its own */
  char in[2048];
  int at, have, bad, closing;
  int spaces;                                          /* in CDATA: 1, and one more for each "]" that may be its end */
  struct { u32 name; int ns; } open[40];
  struct { u32 prefix; int ns, depth; } bound[32];
} xml;
void xml_start(xml *x, int (*more)(void *, char *, int), void *ctx);
int xml_next(xml *x);                                  /* XML_ */
