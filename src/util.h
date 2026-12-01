#ifndef MD_UTIL_H
#define MD_UTIL_H

#include "buf.h"

#define ANSI_RESET "\x1b[0m"
#define ANSI_BOLD "\x1b[1m"
#define ANSI_DIM "\x1b[2m"
#define ANSI_STRIKE "\x1b[9m"
#define ANSI_HEADING "\x1b[1;36m"

int visible_len(const char *s);
void term_size(int *cols, int *lines);
int is_number(const char *s, int *out);

/* Wrap ANSI-aware text to width; returns array of malloc'd lines.
   *out_n set. Caller frees each string and the array. */
char **wrap_ansi(const char *text, int width, int *out_n);
void free_lines(char **lines, int n);

int utf8_codepoints(const char *s);

#endif
