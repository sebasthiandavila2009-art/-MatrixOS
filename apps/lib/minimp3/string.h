/* What minimp3 needs from the C library (defined in apps/lib/mp3.c). */
#ifndef MATRIX_STRING_H
#define MATRIX_STRING_H
typedef __SIZE_TYPE__ size_t;
void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
void *memset(void *dst, int value, size_t n);
int memcmp(const void *a, const void *b, size_t n);
#endif
