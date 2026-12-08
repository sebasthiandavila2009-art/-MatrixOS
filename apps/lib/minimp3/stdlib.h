/* What the decoders need from the C library's stdlib.h (apps/lib/malloc.c). */
#ifndef MATRIX_STDLIB_H
#define MATRIX_STDLIB_H
#ifndef NULL
#define NULL ((void *)0)
#endif
void *malloc(unsigned long n);
void free(void *p);
void *realloc(void *p, unsigned long n);
void *calloc(unsigned long count, unsigned long size);
static inline int abs(int v) { return v < 0 ? -v : v; }
#endif
