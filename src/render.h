#ifndef MD_RENDER_H
#define MD_RENDER_H

#include "buf.h"

typedef struct {
  char **lines;
  int n;
  int cap;
} line_vec;

void lv_push(line_vec *v, char *s);
void lv_free(line_vec *v);

char *inline_render(const char *text, int ansi);

char *render_text(const char *text, int width, int ansi);

#endif
