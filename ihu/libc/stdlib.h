/* stdlib.h for the IHU build. Only FAAD2 takes something from it: memory from the unit's heap, zeroed. */
#ifndef ST_STDLIB_H
#define ST_STDLIB_H
#include <stddef.h>
void *ihu_alloc(size_t n);
void ihu_free(void *p);
#define malloc ihu_alloc
#define free ihu_free
/* for some dozen bytes or words */
static void qsort(void *base, size_t n, size_t size, int (*less)(const void *, const void *))
{
  unsigned char *b = base, t;
  for (size_t i = 1; i < n; i++) for (size_t j = i; j && less(b + (j - 1) * size, b + j * size) > 0; j--)
    for (size_t k = 0; k < size; k++) { t = b[(j - 1) * size + k]; b[(j - 1) * size + k] = b[j * size + k]; b[j * size + k] = t; }
}
static inline int abs(int a) { return a < 0 ? -a : a; }
#endif
