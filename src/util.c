#include "util.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int is_cont(unsigned char c) { return (c & 0xC0) == 0x80; }

int utf8_codepoints(const char *s) {
  if (!s) return 0;
  int n = 0;
  const unsigned char *p = (const unsigned char *)s;
  while (*p) {
    if (!is_cont(*p)) n++;
    p++;
  }
  return n;
}

static int ansi_seq_len(const char *s, const char *end) {
  /* s points at ESC followed by '[', returns length incl ESC..m or 0 */
  if (s + 1 >= end) return 0;
  if (s[0] != '\x1b' || s[1] != '[') return 0;
  const char *p = s + 2;
  while (p < end && *p && *p != 'm') p++;
  if (p < end && *p == 'm') return (int)(p - s) + 1;
  return 0;
}

static int is_ansi_reset_seq(const char *s, int len) {
  return len == 4 && s[0] == '\x1b' && s[1] == '[' && s[2] == '0' && s[3] == 'm';
}

int visible_len(const char *s) {
  if (!s) return 0;
  const char *end = s + strlen(s);
  int n = 0;
  const char *p = s;
  while (p < end) {
    int l = ansi_seq_len(p, end);
    if (l) { p += l; continue; }
    unsigned char c = (unsigned char)*p;
    if (!is_cont(c)) n++;
    p++;
  }
  return n;
}

void term_size(int *cols, int *lines) {
  int c = 80, l = 24;
  if (isatty(STDOUT_FILENO)) {
    struct winsize ws;
    memset(&ws, 0, sizeof ws);
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0) {
      c = ws.ws_col;
      if (ws.ws_row > 0) l = ws.ws_row;
    }
  } else {
    const char *e = getenv("COLUMNS");
    if (e && e[0]) {
      int v = atoi(e);
      if (v > 0) c = v;
    }
  }
  if (cols) *cols = c;
  if (lines) *lines = l;
}

int is_number(const char *s, int *out) {
  if (!s || !*s) return 0;
  char *end;
  long v = strtol(s, &end, 10);
  if (!end || *end) return 0;
  if (out) *out = (int)v;
  return 1;
}

/* --- wrap_ansi: port of Python _wrap_ansi --- */
void free_lines(char **lines, int n) {
  if (!lines) return;
  for (int i = 0; i < n; i++) free(lines[i]);
  free(lines);
}

static void push_line(char ***arr, int *n, int *cap, char *s) {
  if (*n >= *cap) {
    int nc = *cap ? *cap * 2 : 16;
    char **p = realloc(*arr, (size_t)nc * sizeof(char *));
    if (!p) abort();
    *arr = p;
    *cap = nc;
  }
  (*arr)[(*n)++] = s;
}

char **wrap_ansi(const char *text, int width, int *out_n) {
  if (width < 1) width = 1;
  /* split text on ' ' preserving empties like Python's split(" ") */
  /* count spaces */
  const char *p = text ? text : "";
  /* build word list */
  char **words = NULL;
  int nw = 0, capw = 0;
  buf_t cur;
  buf_init(&cur);
  for (;;) {
    char c = *p;
    if (c == ' ' || c == '\0') {
      /* push cur as one word */
      if (nw >= capw) {
        int nc = capw ? capw * 2 : 16;
        char **np = realloc(words, (size_t)nc * sizeof(char *));
        if (!np) abort();
        words = np; capw = nc;
      }
      words[nw++] = buf_steal(&cur);
      buf_init(&cur);
      if (c == '\0') break;
      p++;
    } else {
      buf_appendc(&cur, c);
      p++;
    }
  }
  buf_free(&cur);

  char **lines = NULL;
  int nl = 0, capl = 0;
  buf_t curline;
  buf_init(&curline);
  int cur_len = 0; /* visible len of curline without trailing space */
  char active[32] = "";

  for (int wi = 0; wi < nw; wi++) {
    char *word = words[wi];
    const char *wend = word + strlen(word) + 1; /* include implicit terminator scan */
    int wlen = (int)strlen(word);
    /* update active from ANSI in word + " " like Python: codes in word+" " */
    {
      /* scan word for ANSI seqs */
      const char *q = word;
      const char *qend = word + wlen;
      while (q < qend) {
        int l = ansi_seq_len(q, qend);
        if (l) {
          if (is_ansi_reset_seq(q, l)) active[0] = '\0';
          else {
            int c = l < 31 ? l : 31;
            memcpy(active, q, (size_t)c); active[c] = '\0';
          }
          q += l;
        } else q++;
      }
      (void)wend;
    }
    int plain_len = visible_len(word);
    int wvis = visible_len(word);
    /* empty plain (only ANSI or empty word) */
    if (plain_len == 0) {
      buf_append(&curline, word);
      buf_appendc(&curline, ' ');
      continue;
    }
    int budget = (cur_len == 0) ? width : width - cur_len - 1;
    if (wvis <= budget) {
      if (cur_len) { buf_appendc(&curline, ' '); cur_len++; }
      buf_append(&curline, word);
      /* visible_len of plain part: use utf8 codepoints stripped */
      /* plain_len already */
      cur_len += utf8_codepoints(word) - (strstr(word, "\x1b") ? 0 : 0);
      /* correct: visible_len counts codepoints already; use it */
      /* recompute cur_len exactly as visible of curline without trailing? */
      /* Instead track as Python: cur_len += len(plain) where plain stripped. That is visible_len(word). */
      /* We over-added; fix: */
      /* Simpler: cur_len = visible_len(curline) each time? keep O(n) small */
      cur_len = visible_len(curline.data ? curline.data : "");
      continue;
    }
    /* doesn't fit */
    if (cur_len > 0 || curline.len > 0) {
      /* close line */
      buf_t done; buf_init(&done);
      buf_append(&done, curline.data ? curline.data : "");
      if (active[0]) buf_append(&done, ANSI_RESET);
      /* trim? Python: line.strip(" ") if no ANSI else keep. We strip trailing spaces when no ANSI. */
      /* Our curline may have trailing space from earlier empty-word handling; strip trailing spaces if no ANSI inside. */
      char *s = buf_steal(&done);
      /* strip trailing spaces if no ESC */
      if (!strchr(s, '\x1b')) {
        size_t sl = strlen(s);
        while (sl > 0 && s[sl-1] == ' ') s[--sl] = '\0';
      }
      push_line(&lines, &nl, &capl, s);
      buf_free(&curline); buf_init(&curline);
      cur_len = 0;
      if (active[0]) buf_append(&curline, active);
    } else {
      buf_free(&curline); buf_init(&curline);
      if (active[0]) buf_append(&curline, active);
    }
    /* hard split word's plain text; work on stripped plain */
    /* Build plain string (strip ANSI) */
    buf_t plain; buf_init(&plain);
    {
      const char *q = word; const char *qend = word + wlen;
      while (q < qend) {
        int l = ansi_seq_len(q, qend);
        if (l) q += l; else buf_appendc(&plain, *q++);
      }
    }
    /* consume plain in width chunks; ANSI prefix (active) kept per line */
    char *plain_s = plain.data ? plain.data : "";
    size_t total = strlen(plain_s);
    /* For simplicity, chunk by codepoints = bytes for ASCII but handle utf8 by counting codepoints. */
    /* We'll iterate by codepoint boundaries. */
    size_t off = 0;
    /* Build an array of codepoint start offsets */
    /* If total fits in width, just append whole plain (plus original word's ANSI? Python appends plain only after split: current += plain) */
    /* Mirror Python: after breaking, current becomes active prefix + remaining plain */
    if ((int)total <= width) {
      buf_append(&curline, plain_s);
      cur_len = visible_len(curline.data ? curline.data : "");
    } else {
      while ((int)(total - off) > width) {
        /* take width codepoints */
        int cnt = 0; size_t end = off;
        while (end < total && cnt < width) {
          if (!is_cont((unsigned char)plain_s[end])) cnt++;
          end++;
          /* if we just counted a codepoint start, stop after width */
          if (cnt == width) {
            /* advance to just after this codepoint's continuation bytes (already included as we step byte by byte? Need byte stepping careful)
               Our loop steps byte by byte, counting only start bytes. end is after last byte of width-th codepoint? Actually we increment end each byte; after width starts counted, end points past last byte of that codepoint because continuations don't increment cnt but end still moves. So break when cnt==width and we are at next start or EOF. But continuations of last codepoint already consumed since they occur immediately. Break now. */
            break;
          }
        }
        buf_t piece; buf_init(&piece);
        if (active[0]) buf_append(&piece, active);
        buf_appendn(&piece, plain_s + off, end - off);
        if (active[0]) buf_append(&piece, ANSI_RESET);
        push_line(&lines, &nl, &capl, buf_steal(&piece));
        buf_free(&piece);
        off = end;
        buf_free(&curline); buf_init(&curline);
        if (active[0]) buf_append(&curline, active);
      }
      /* remainder */
      buf_appendn(&curline, plain_s + off, total - off);
      cur_len = visible_len(curline.data ? curline.data : "");
    }
    buf_free(&plain);
  }
  /* final line */
  {
    buf_t done; buf_init(&done);
    buf_append(&done, curline.data ? curline.data : "");
    /* close like Python */
    if (active[0] && strstr(curline.data ? curline.data : "", "\x1b")) buf_append(&done, ANSI_RESET);
    char *s = buf_steal(&done);
    if (s[0] == '\0' && nl > 0) {
      free(s);
      /* Python appends "" in this case: lines.append(close(current) if current or not lines else "") */
      /* If final is empty and we already have lines, Python appends ""? Actually: lines.append(close(current) if current or not lines else "") - when current=="" and lines non-empty, appends "" */
      /* Our curline empty with e.g. CRLF? Append empty string to preserve Python parity when needed. */
      /* Only append empty if Python would: i.e., when original text ended with space? Simplify: if nl>0 and text ended without content, still append empty? Python does append "" in that branch. But that would add trailing empty in many cases. Check: current="" falsy, lines non-empty -> "" . That means every wrap that ends exactly at line boundary adds an extra empty line? That seems odd; test wrap typically ends with non-empty current so appends current. Only when text == "" or trailing spaces would current be "". For our paging, trailing empty is trimmed later via rstrip. So we keep empty. */
      s = strdup("");
    }
    /* For plain lines without ANSI, Python does line.strip(" ") - strip leading/trailing spaces */
    if (!strchr(s, '\x1b')) {
      /* strip leading and trailing spaces (Python returns [line.strip(" ") ...]) */
      char *a = s, *b = s + strlen(s);
      while (*a == ' ') a++;
      while (b > a && b[-1] == ' ') *--b = '\0';
      if (a != s) {
        char *ns = strdup(a);
        free(s); s = ns;
      }
    }
    push_line(&lines, &nl, &capl, s);
  }
  buf_free(&curline);
  for (int i = 0; i < nw; i++) free(words[i]);
  free(words);
  if (nl == 0) {
    /* empty text -> one empty line like Python textwrap? Python _wrap_ansi("") splits [""] -> [""]? Our logic gave one. Keep. */
  }
  if (out_n) *out_n = nl;
  return lines;
}
