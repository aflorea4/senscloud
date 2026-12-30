#ifndef SC_ERRNO_H
#define SC_ERRNO_H
extern int sc_errno;
#define errno sc_errno
#define ENOENT 2
#define EINTR 4
#define EAGAIN 11
#define ENOMEM 12
#define EINVAL 22
#define ERANGE 34
#endif
