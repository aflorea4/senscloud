/* string.h for MuPDF on the unit. What is not in the SDK's crt0 is in libc.c. */
#ifndef SC_STRING_H
#define SC_STRING_H
#include <stddef.h>
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
/* the SDK's go byte by byte, and a page has millions */
void *sc_memset(void *d, int c, size_t n);
void *sc_memcpy(void *d, const void *s, size_t n);
#define memset sc_memset
#define memcpy sc_memcpy
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
void *memchr(const void *s, int c, size_t n);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
char *strcpy(char *d, const char *s);
char *strncpy(char *d, const char *s, size_t n);
char *strcat(char *d, const char *s);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
char *strstr(const char *s, const char *what);
size_t strspn(const char *s, const char *set);
size_t strcspn(const char *s, const char *set);
size_t strnlen(const char *s, size_t most);
char *strncat(char *d, const char *s, size_t n);
char *strpbrk(const char *s, const char *set);
char *strerror(int e);
#endif
