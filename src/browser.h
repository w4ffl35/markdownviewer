#ifndef MD_BROWSER_H
#define MD_BROWSER_H

int browse_directory_cmd(const char *dir, int width, int ansi, int use_pager);
int key_parse(const char *first1, const char *rest, char *out, int n);

#endif
