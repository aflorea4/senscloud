/* http.h - a small HTTP/1.1 client, plain or with TLS 1.2 (BearSSL). One connection each, kept open between requests. */
#pragma once
#include "os.h"
typedef struct { int tls, port, check; char host[128], base[96]; } server;      /* check: only a server whose certificate is valid */
int server_parse(server *s, const char *text);         /* "https://host:port/base"; without a scheme it is https. 0: not an address */

typedef struct http http;
http *http_new(const volatile int *stop);              /* *stop not 0: give up */
/* headers: whole lines. User-Agent and Content-Type (JSON) are put in if they are not among them. path: only what may be in a URL.
 * sends it and reads the answer's head. The status, or -1: http_error. body 0: none */
int http_ask(http *h, const server *s, const char *method, const char *path, const char *headers, const char *body);
int http_read(http *h, u8 *p, u32 n, u32 ms);          /* bytes, 0 at the end, -1 broken off, -2 nothing within that time */
void http_done(http *h);                               /* the connection stays open if everything has been read */
void http_close(http *h);
void http_free(http *h);                               /* closes it, too. 0 may be given */
void http_stop(http *h, const volatile int *stop);     /* another one than http_new was given */
void http_wait(http *h, u32 ms);                       /* how long the server may take for the head of an answer, and http_all for each part. 15 s at first */
const char *http_error(http *h);                       /* for the user */
/* the same with the whole answer in memory, ended with a 0; os_free it. 0: http_error, or the status is not 200 to 299 */
u8 *http_rest(http *h, u32 most, u32 *n);              /* what is left of an answer, after http_ask, whatever its status; os_free it. 0: http_error */
u8 *http_all(http *h, const server *s, const char *method, const char *path, const char *headers, const char *body, u32 most, u32 *n, int *status);
int http_range(http *h, u32 *from, u32 *total);        /* after a 206: 1, and the first byte and the whole size as Content-Range says; else 0 */
u32 http_length(http *h);                              /* the answer's Content-Length, 0: not known */
const char *http_location(http *h);                    /* where a 3xx points to, or "". Redirects are never followed */
