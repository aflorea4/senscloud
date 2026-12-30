#ifndef SC_UNISTD_H
#define SC_UNISTD_H
#include <sys/types.h>
#define ftruncate(f, n) (-1)
#define unlink(n) (-1)
#define getentropy(p, n) (-1)
#endif
