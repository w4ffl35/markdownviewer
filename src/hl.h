#ifndef MD_HL_H
#define MD_HL_H

#include "buf.h"

typedef struct { char **data; int n; } highlight_out;

highlight_out highlight_block(char **lines, int n, const char *lang, int ansi);

#endif
