#include "hl.h"
#include "util.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define HL_KW "\x1b[1;35m"
#define HL_STR "\x1b[32m"
#define HL_COM "\x1b[2m"
#define HL_NUM "\x1b[33m"

typedef enum { TOK_PLAIN, TOK_KW, TOK_STR, TOK_COM, TOK_NUM } tok_kind;

typedef struct {
  int is_python, is_js, is_shell, is_c, is_json;
  int triple;
  const char *quotes; /* set of quote chars */
  const char *lcomments[3]; int n_lcomments;
  int block;
  const char *const *kws; int n_kws;
} hl_cfg;

static const char *const PY_KW[] = {
  "False","None","True","and","as","assert","async","await","break","case",
  "class","continue","def","del","elif","else","except","finally","for","from",
  "global","if","import","in","is","lambda","match","nonlocal","not","or",
  "pass","raise","return","try","while","with","yield", NULL};
static const char *const JS_KW[] = {
  "async","await","break","case","catch","class","const","continue","debugger",
  "default","delete","do","else","export","extends","false","finally","for",
  "function","if","import","in","instanceof","let","new","null","of","return",
  "static","super","switch","this","throw","true","try","typeof","undefined",
  "var","void","while","with","yield", NULL};
static const char *const SH_KW[] = {
  "case","coproc","do","done","echo","elif","else","esac","exit","export","fi",
  "for","function","if","in","local","printf","return","select","test","then",
  "time","until","while", NULL};
static const char *const C_KW[] = {
  "NULL","_Bool","_Complex","_Imaginary","auto","break","case","char","const",
  "continue","default","do","double","else","enum","extern","false","float","for",
  "goto","if","inline","int","long","register","restrict","return","short",
  "signed","sizeof","static","struct","switch","true","typedef","union","unsigned",
  "void","volatile","while", NULL};
static const char *const JSON_KW[] = {"false","null","true", NULL};

static int cnt(const char *const *a) {
  int n = 0; while (a && a[n]) n++; return n;
}

static int get_cfg(const char *lang, hl_cfg *c) {
  char low[64];
  if (!lang) lang = "";
  size_t i = 0;
  for (; lang[i] && i < sizeof low - 1; i++) low[i] = (char)tolower((unsigned char)lang[i]);
  low[i] = 0;
  /* aliases */
  if (!strcmp(low, "py")) strcpy(low, "python");
  else if (!strcmp(low, "js") || !strcmp(low, "ts")) strcpy(low, "javascript");
  else if (!strcmp(low, "sh") || !strcmp(low, "bash") || !strcmp(low, "zsh")) strcpy(low, "shell");
  else if (!strcmp(low, "h") || !strcmp(low, "cpp") || !strcmp(low, "hpp") || !strcmp(low, "cc")) strcpy(low, "c");

  memset(c, 0, sizeof *c);
  if (!strcmp(low, "python")) {
    c->is_python = 1; c->triple = 1; c->quotes = "\"'"; c->block = 0;
    c->lcomments[0] = "#"; c->n_lcomments = 1;
    c->kws = PY_KW; c->n_kws = cnt(PY_KW);
    return 1;
  }
  if (!strcmp(low, "javascript")) {
    c->is_js = 1; c->triple = 0; c->quotes = "\"'`"; c->block = 1;
    c->lcomments[0] = "//"; c->n_lcomments = 1;
    c->kws = JS_KW; c->n_kws = cnt(JS_KW);
    return 1;
  }
  if (!strcmp(low, "shell")) {
    c->is_shell = 1; c->triple = 0; c->quotes = "\"'`"; c->block = 0;
    c->lcomments[0] = "#"; c->n_lcomments = 1;
    c->kws = SH_KW; c->n_kws = cnt(SH_KW);
    return 1;
  }
  if (!strcmp(low, "c")) {
    c->is_c = 1; c->triple = 0; c->quotes = "\"'"; c->block = 1;
    c->lcomments[0] = "//"; c->n_lcomments = 1;
    c->kws = C_KW; c->n_kws = cnt(C_KW);
    return 1;
  }
  if (!strcmp(low, "json")) {
    c->is_json = 1; c->triple = 0; c->quotes = "\""; c->block = 0;
    c->n_lcomments = 0;
    c->kws = JSON_KW; c->n_kws = cnt(JSON_KW);
    return 1;
  }
  return 0;
}

static int is_kw(const hl_cfg *c, const char *w, size_t len) {
  for (int i = 0; i < c->n_kws; i++)
    if (strlen(c->kws[i]) == len && !memcmp(c->kws[i], w, len)) return 1;
  return 0;
}

static int find_close_unescaped(const char *line, size_t start, const char *closer) {
  size_t clen = strlen(closer);
  size_t L = strlen(line);
  if (clen == 0) return -1;
  for (size_t i = start; i + clen <= L; i++) {
    if (!memcmp(line + i, closer, clen)) {
      int bs = 0;
      long j = (long)i - 1;
      while (j >= (long)start && line[j] == '\\') { bs++; j--; }
      if (bs % 2 == 0) return (int)i;
    }
  }
  return -1;
}

typedef struct { tok_kind kind; int off; int len; } tok_t;

static void hl_line(const char *line, const hl_cfg *c, const char *cont,
                    tok_t **toks, int *nt, int *cap, const char **out_cont) {
  *out_cont = NULL;
  if (cont) {
    /* cont is star-slash or triple quote */
    const char *hit = strstr(line, cont);
    if (!hit) {
      /* whole line is that kind */
      if (*nt >= *cap) {
        *cap = *cap ? *cap * 2 : 16;
        *toks = realloc(*toks, (size_t)*cap * sizeof(tok_t));
      }
      tok_kind k = (!strcmp(cont, "*/")) ? TOK_COM : TOK_STR;
      (*toks)[(*nt)++] = (tok_t){k, 0, (int)strlen(line)};
      *out_cont = cont;
      return;
    }
    int first_len = (int)(hit - line) + (int)strlen(cont);
    if (*nt >= *cap) {
      *cap = *cap ? *cap * 2 : 16;
      *toks = realloc(*toks, (size_t)*cap * sizeof(tok_t));
    }
    tok_kind k = (!strcmp(cont, "*/")) ? TOK_COM : TOK_STR;
    (*toks)[(*nt)++] = (tok_t){k, 0, first_len};
    /* continue scanning remainder from first_len */
    /* fallthrough with offset */
    /* Use a shifted copy: emulate by scanning from first_len */
    /* We'll handle remainder in main loop below with pos offset */
    /* To avoid complexity, recursive approach: process remainder as new line segment */
    /* Instead, emit remainder via loop starting at pos = first_len */
    /* Copy remainder pointer */
    /* We set line pointer offset by adjusting pos variable */
    /* Implementation: loop with pos variable */
    /* Fall into loop below by setting an offset */
    /* We'll do it inline: */
    {
      const char *rem = line + first_len;
      size_t pos = 0, L = strlen(rem);
      while (pos < L) {
        /* triple? */
        if (c->triple && pos + 3 <= L &&
            ((!strncmp(rem + pos, "\"\"\"", 3)) || (!strncmp(rem + pos, "'''", 3)))) {
          const char close[4] = {rem[pos], rem[pos+1], rem[pos+2], 0};
          /* find close in rem */
          const char *h = strstr(rem + pos + 3, close);
          if (!h) {
            if (*nt >= *cap) { *cap = *cap?*cap*2:16; *toks = realloc(*toks,(size_t)*cap*sizeof(tok_t)); }
            (*toks)[(*nt)++] = (tok_t){TOK_STR, (int)(first_len + pos), (int)(L - pos)};
            /* cont leaked string copy needed */
            char *nc = malloc(4); memcpy(nc, close, 4);
            *out_cont = nc;
            return;
          }
          if (*nt >= *cap) { *cap=*cap?*cap*2:16; *toks=realloc(*toks,(size_t)*cap*sizeof(tok_t)); }
          int e = (int)(h - rem) + 3;
          (*toks)[(*nt)++] = (tok_t){TOK_STR, (int)(first_len+pos), e-(int)pos};
          pos = (size_t)e;
          continue;
        }
        /* quote */
        if (strchr(c->quotes, rem[pos])) {
          char q = rem[pos];
          int close = find_close_unescaped(rem, pos+1, (char[]){q,0});
          if (close < 0) {
            if (*nt >= *cap) { *cap=*cap?*cap*2:16; *toks=realloc(*toks,(size_t)*cap*sizeof(tok_t)); }
            (*toks)[(*nt)++] = (tok_t){TOK_STR, (int)(first_len+pos), (int)(L-pos)};
            pos = L;
            break;
          }
          if (*nt >= *cap) { *cap=*cap?*cap*2:16; *toks=realloc(*toks,(size_t)*cap*sizeof(tok_t)); }
          (*toks)[(*nt)++] = (tok_t){TOK_STR, (int)(first_len+pos), close+1-(int)pos};
          pos = (size_t)(close+1);
          continue;
        }
        /* block */
        if (c->block && pos+1 < L && !strncmp(rem+pos,"/*",2)) {
          const char *h = strstr(rem+pos+2,"*/");
          if (!h) {
            if (*nt >= *cap) { *cap=*cap?*cap*2:16; *toks=realloc(*toks,(size_t)*cap*sizeof(tok_t)); }
            (*toks)[(*nt)++] = (tok_t){TOK_COM, (int)(first_len+pos), (int)(L-pos)};
            char *nc = strdup("*/");
            *out_cont = nc;
            return;
          }
          if (*nt >= *cap) { *cap=*cap?*cap*2:16; *toks=realloc(*toks,(size_t)*cap*sizeof(tok_t)); }
          (*toks)[(*nt)++] = (tok_t){TOK_COM, (int)(first_len+pos), (int)(h-rem)+2-(int)pos};
          pos = (size_t)((h-rem)+2);
          continue;
        }
        /* line comment */
        {
          int matched = 0;
          for (int ci=0; ci<c->n_lcomments; ci++) {
            size_t cl = strlen(c->lcomments[ci]);
            if (pos+cl <= L && !strncmp(rem+pos, c->lcomments[ci], cl)) {
              if (*nt >= *cap) { *cap=*cap?*cap*2:16; *toks=realloc(*toks,(size_t)*cap*sizeof(tok_t)); }
              (*toks)[(*nt)++] = (tok_t){TOK_COM, (int)(first_len+pos), (int)(L-pos)};
              pos = L; matched=1; break;
            }
          }
          if (matched) break;
        }
        /* word */
        if ((isalpha((unsigned char)rem[pos]) || rem[pos]=='_')) {
          size_t e = pos+1;
          while (e<L && (isalnum((unsigned char)rem[e]) || rem[e]=='_')) e++;
          int is = is_kw(c, rem+pos, e-pos);
          if (*nt >= *cap) { *cap=*cap?*cap*2:16; *toks=realloc(*toks,(size_t)*cap*sizeof(tok_t)); }
          (*toks)[(*nt)++] = (tok_t){is?TOK_KW:TOK_PLAIN, (int)(first_len+pos), (int)(e-pos)};
          pos=e; continue;
        }
        /* num: 0x.. or \d+(\.\d+)? */
        if (isdigit((unsigned char)rem[pos])) {
          size_t e = pos;
          if (rem[e]=='0' && e+2<L+1 && e+1<L && (rem[e+1]=='x'||rem[e+1]=='X')) {
            e+=2;
            if (e<L && isxdigit((unsigned char)rem[e])) { while(e<L&&isxdigit((unsigned char)rem[e])) e++; }
            else e=pos; /* fallback single 0 */
          } else {
            /* \b\d+(\.\d+)? handled: just digits + optional .digits */
            while(e<L && isdigit((unsigned char)rem[e])) e++;
            if (e<L && rem[e]=='.' && e+1<L && isdigit((unsigned char)rem[e+1])) {
              e++;
              while(e<L && isdigit((unsigned char)rem[e])) e++;
            }
          }
          if (e==pos) e=pos+1;
          if (*nt >= *cap) { *cap=*cap?*cap*2:16; *toks=realloc(*toks,(size_t)*cap*sizeof(tok_t)); }
          (*toks)[(*nt)++] = (tok_t){TOK_NUM, (int)(first_len+pos), (int)(e-pos)};
          pos=e; continue;
        }
        if (*nt >= *cap) { *cap=*cap?*cap*2:16; *toks=realloc(*toks,(size_t)*cap*sizeof(tok_t)); }
        (*toks)[(*nt)++] = (tok_t){TOK_PLAIN, (int)(first_len+pos), 1};
        pos++;
      }
      return;
    }
  }
  size_t pos = 0, L = strlen(line);
  while (pos < L) {
    if (c->triple && pos+3<=L && ((!strncmp(line+pos,"\"\"\"",3))||(!strncmp(line+pos,"'''",3)))) {
      char close[4]={line[pos],line[pos+1],line[pos+2],0};
      const char *h=strstr(line+pos+3,close);
      if (!h) {
        if (*nt>=*cap){*cap=*cap?*cap*2:16;*toks=realloc(*toks,(size_t)*cap*sizeof(tok_t));}
        (*toks)[(*nt)++]=(tok_t){TOK_STR,(int)pos,(int)(L-pos)};
        char *nc=malloc(4); memcpy(nc,close,4);
        *out_cont=nc; return;
      }
      if (*nt>=*cap){*cap=*cap?*cap*2:16;*toks=realloc(*toks,(size_t)*cap*sizeof(tok_t));}
      int e=(int)(h-line)+3;
      (*toks)[(*nt)++]=(tok_t){TOK_STR,(int)pos,e-(int)pos};
      pos=(size_t)e; continue;
    }
    /* non-triple triple opener when triple disabled: plain 3 chars (Python treats as plain opener) */
    if (!c->triple && pos+3<=L && ((!strncmp(line+pos,"\"\"\"",3))||(!strncmp(line+pos,"'''",3)))) {
      if (*nt>=*cap){*cap=*cap?*cap*2:16;*toks=realloc(*toks,(size_t)*cap*sizeof(tok_t));}
      (*toks)[(*nt)++]=(tok_t){TOK_PLAIN,(int)pos,3};
      pos+=3; continue;
    }
    /* quote: char class " ' ` */
    if (line[pos]=='"'||line[pos]=='\''||line[pos]=='`') {
      char q=line[pos];
      int in = strchr(c->quotes,q)!=NULL;
      if (!in) {
        if (*nt>=*cap){*cap=*cap?*cap*2:16;*toks=realloc(*toks,(size_t)*cap*sizeof(tok_t));}
        (*toks)[(*nt)++]=(tok_t){TOK_PLAIN,(int)pos,1};
        pos++; continue;
      }
      int close=find_close_unescaped(line,pos+1,(char[]){q,0});
      if (close<0) {
        if (*nt>=*cap){*cap=*cap?*cap*2:16;*toks=realloc(*toks,(size_t)*cap*sizeof(tok_t));}
        (*toks)[(*nt)++]=(tok_t){TOK_STR,(int)pos,(int)(L-pos)};
        pos=L; break;
      }
      if (*nt>=*cap){*cap=*cap?*cap*2:16;*toks=realloc(*toks,(size_t)*cap*sizeof(tok_t));}
      (*toks)[(*nt)++]=(tok_t){TOK_STR,(int)pos,close+1-(int)pos};
      pos=(size_t)(close+1); continue;
    }
    if (c->block && pos+1<L && !strncmp(line+pos,"/*",2)) {
      const char *h=strstr(line+pos+2,"*/");
      if (!h) {
        if (*nt>=*cap){*cap=*cap?*cap*2:16;*toks=realloc(*toks,(size_t)*cap*sizeof(tok_t));}
        (*toks)[(*nt)++]=(tok_t){TOK_COM,(int)pos,(int)(L-pos)};
        *out_cont=strdup("*/"); return;
      }
      if (*nt>=*cap){*cap=*cap?*cap*2:16;*toks=realloc(*toks,(size_t)*cap*sizeof(tok_t));}
      (*toks)[(*nt)++]=(tok_t){TOK_COM,(int)pos,(int)(h-line)+2-(int)pos};
      pos=(size_t)((h-line)+2); continue;
    }
    {
      int done=0;
      for(int ci=0;ci<c->n_lcomments;ci++){
        size_t cl=strlen(c->lcomments[ci]);
        if(pos+cl<=L && !strncmp(line+pos,c->lcomments[ci],cl)){
          if(*nt>=*cap){*cap=*cap?*cap*2:16;*toks=realloc(*toks,(size_t)*cap*sizeof(tok_t));}
          (*toks)[(*nt)++]=(tok_t){TOK_COM,(int)pos,(int)(L-pos)};
          pos=L; done=1; break;
        }
      }
      if(done) break;
    }
    if (isalpha((unsigned char)line[pos])||line[pos]=='_') {
      size_t e=pos+1;
      while(e<L&&(isalnum((unsigned char)line[e])||line[e]=='_')) e++;
      int is=is_kw(c,line+pos,e-pos);
      if(*nt>=*cap){*cap=*cap?*cap*2:16;*toks=realloc(*toks,(size_t)*cap*sizeof(tok_t));}
      (*toks)[(*nt)++]=(tok_t){is?TOK_KW:TOK_PLAIN,(int)pos,(int)(e-pos)};
      pos=e; continue;
    }
    if ((isdigit((unsigned char)line[pos])) || (((pos==0)||!(isalnum((unsigned char)line[pos-1])||line[pos-1]=='_')) && isdigit((unsigned char)line[pos]))) {
      /* \b requirement approximated: ensure previous not word char (already) */
      size_t e=pos;
      if(line[e]=='0'&&e+1<L&&(line[e+1]=='x'||line[e+1]=='X')){
        e+=2;
        size_t s=e;
        while(e<L&&isxdigit((unsigned char)line[e])) e++;
        if(e==s){ // no hex digits, fallback to single 0
          e=pos+1;
        }
      } else {
        while(e<L&&isdigit((unsigned char)line[e])) e++;
        if(e<L&&line[e]=='.'&&e+1<L&&isdigit((unsigned char)line[e+1])){
          e++;
          while(e<L&&isdigit((unsigned char)line[e])) e++;
        }
      }
      if(e==pos)e=pos+1;
      if(*nt>=*cap){*cap=*cap?*cap*2:16;*toks=realloc(*toks,(size_t)*cap*sizeof(tok_t));}
      (*toks)[(*nt)++]=(tok_t){TOK_NUM,(int)pos,(int)(e-pos)};
      pos=e; continue;
    }
    if(*nt>=*cap){*cap=*cap?*cap*2:16;*toks=realloc(*toks,(size_t)*cap*sizeof(tok_t));}
    (*toks)[(*nt)++]=(tok_t){TOK_PLAIN,(int)pos,1};
    pos++;
  }
}

highlight_out highlight_block(char **lines, int n, const char *lang, int ansi) {
  highlight_out o; o.data=NULL; o.n=n;
  if (n<=0) { o.data=NULL; o.n=0; return o; }
  o.data=malloc((size_t)n*sizeof(char*));
  hl_cfg c;
  int known = get_cfg(lang, &c);
  if (!known) {
    for(int i=0;i<n;i++){
      buf_t b; buf_init(&b);
      if(ansi) buf_append(&b, HL_COM);
      buf_append(&b, lines[i]);
      if(ansi) buf_append(&b, ANSI_RESET);
      o.data[i]=buf_steal(&b);
    }
    return o;
  }
  const char *cont = NULL;
  for(int i=0;i<n;i++){
    const char *line = lines[i];
    tok_t *toks=NULL; int nt=0, cap=0;
    const char *next=NULL;
    hl_line(line,&c,cont,&toks,&nt,&cap,&next);
    buf_t b; buf_init(&b);
    if(ansi){
      for(int k=0;k<nt;k++){
        tok_t *t=&toks[k];
        if(t->len<=0) continue;
        char *seg=NULL;
        seg=malloc((size_t)t->len+1);
        memcpy(seg,line+t->off,(size_t)t->len); seg[t->len]=0;
        const char *ansi=NULL;
        if(t->kind==TOK_KW) ansi=HL_KW;
        else if(t->kind==TOK_STR) ansi=HL_STR;
        else if(t->kind==TOK_COM) ansi=HL_COM;
        else if(t->kind==TOK_NUM) ansi=HL_NUM;
        if(ansi){ buf_append(&b,ansi); buf_append(&b,seg); buf_append(&b,ANSI_RESET);}
        else buf_append(&b,seg);
        free(seg);
      }
    } else {
      /* plain: concat token texts */
      for(int k=0;k<nt;k++){
        buf_appendn(&b,line+toks[k].off,(size_t)toks[k].len);
      }
    }
    free(toks);
    o.data[i]=buf_steal(&b);
    if(cont){ free((void*)cont); cont=NULL; }
    if(next) cont=next;
  }
  if(cont) free((void*)cont);
  return o;
}
