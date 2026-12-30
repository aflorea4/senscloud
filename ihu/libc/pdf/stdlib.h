/* stdlib.h for MuPDF on the unit. Its memory comes from core/pdf.c, which counts it; malloc is there for what asks for it all the same, and gives nothing. */
#ifndef SC_STDLIB_H
#define SC_STDLIB_H
#include <stddef.h>
void *malloc(size_t n);
void *calloc(size_t n, size_t size);
void *realloc(void *p, size_t n);
void free(void *p);
void qsort(void *base, size_t n, size_t size, int (*less)(const void *, const void *));
void *bsearch(const void *key, const void *base, size_t n, size_t size, int (*cmp)(const void *, const void *));
long strtol(const char *s, char **end, int base);
unsigned long strtoul(const char *s, char **end, int base);
double strtod(const char *s, char **end);
int atoi(const char *s);
long long atoll(const char *s);
double atof(const char *s);
char *getenv(const char *name);
__attribute__((noreturn)) void abort(void);
__attribute__((noreturn)) void exit(int code);
static inline int abs(int a) { return a < 0 ? -a : a; }
static inline long labs(long a) { return a < 0 ? -a : a; }
#define EXIT_FAILURE 1
#define EXIT_SUCCESS 0
#define mkstemp(n) (-1)
#define realpath(n, o) ((char *)0)
#define srandom(n) ((void)0)
#define random() (4L)
#define RAND_MAX 32767
#endif
