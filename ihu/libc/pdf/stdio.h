/* stdio.h for MuPDF on the unit: there are no files, core/pdf.c hands the document over piece by piece. */
#ifndef SC_STDIO_H
#define SC_STDIO_H
#include <stddef.h>
#include <stdarg.h>
#include <sys/types.h>
typedef struct sc_file FILE;
#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define BUFSIZ 512
#define stdin ((FILE *)0)
#define stdout ((FILE *)0)
#define stderr ((FILE *)0)
#define printf(...) (0)
#define fprintf(...) (0)
#define vfprintf(...) (0)
#define puts(s) (0)
#define fputs(s, f) (0)
#define fputc(c, f) (0)
#define putc(c, f) (0)
#define putchar(c) (0)
#define perror(s) ((void)0)
#define fflush(f) (0)
#define fopen(n, m) ((FILE *)0)
#define fclose(f) (0)
#define fread(p, s, n, f) ((size_t)0)
#define fwrite(p, s, n, f) ((size_t)0)
#define fseek(f, o, w) (-1)
#define ftell(f) (-1L)
#define ferror(f) (1)
#define feof(f) (1)
#define fgetc(f) (-1)
#define getc(f) (-1)
#define remove(n) (-1)
#define setvbuf(f, b, m, n) (0)
#define fileno(f) (-1)
#define fdopen(n, m) ((FILE *)0)
#define fseeko(f, o, w) (-1)
#define ftello(f) (-1L)
int sprintf(char *d, const char *f, ...);
int snprintf(char *d, size_t n, const char *f, ...);
int vsnprintf(char *d, size_t n, const char *f, va_list a);
int sscanf(const char *s, const char *f, ...);
#endif
