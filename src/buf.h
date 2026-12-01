#ifndef MD_BUF_H
#define MD_BUF_H

#include <stddef.h>
#include <stdlib.h>

typedef struct {
  char *data;
  size_t len;
  size_t cap;
} buf_t;

void buf_init(buf_t *b);
void buf_free(buf_t *b);
void buf_reserve(buf_t *b, size_t extra);
void buf_append(buf_t *b, const char *s);
void buf_appendn(buf_t *b, const char *s, size_t n);
void buf_appendc(buf_t *b, char c);
void buf_printf(buf_t *b, const char *fmt, ...);
char *buf_steal(buf_t *b);

#endif
