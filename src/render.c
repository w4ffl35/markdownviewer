#include "render.h"
#include "util.h"
#include "hl.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

void lv_push(line_vec *v, char *s) {
  if (v->n >= v->cap) {
    int nc = v->cap ? v->cap * 2 : 32;
    char **p = realloc(v->lines, (size_t)nc * sizeof(char*));
    if (!p) abort();
    v->lines = p; v->cap = nc;
  }
  v->lines[v->n++] = s;
}
void lv_free(line_vec *v) {
  if (v->lines) { for(int i=0;i<v->n;i++) free(v->lines[i]); free(v->lines); }
  v->lines=NULL; v->n=v->cap=0;
}

/* ---------- helpers ---------- */
static char *xstrdup(const char *s){ char *p=strdup(s?s:""); if(!p) abort(); return p; }
static char *xstrndup(const char *s,size_t n){ char*p=malloc(n+1); if(!p) abort(); memcpy(p,s,n); p[n]=0; return p; }

static int starts_with(const char*s,const char*p){ return strncmp(s,p,strlen(p))==0; }

static void trim(char *s, char **a, char **b){
  char *p=s; while(*p && isspace((unsigned char)*p)) p++;
  *a=p;
  char *e=p+strlen(p);
  while(e>p && isspace((unsigned char)e[-1])) *--e=0;
  *b=p;
}

/* split table row (like _split_table_row) */
typedef struct { char **cells; int n; int cap; } strvec;
static void sv_push(strvec *v, char *s){
  if(v->n>=v->cap){int nc=v->cap?v->cap*2:8; char**p=realloc(v->cells,(size_t)nc*sizeof(char*)); if(!p) abort(); v->cells=p; v->cap=nc;}
  v->cells[v->n++]=s;
}
static void sv_free(strvec *v){ if(v->cells){for(int i=0;i<v->n;i++) free(v->cells[i]); free(v->cells);} v->cells=NULL;v->n=v->cap=0; }

static void split_table_row(const char *line, strvec *out){
  out->cells=NULL; out->n=0; out->cap=0;
  char *t = xstrdup(line);
  /* strip */
  char *a,*b; trim(t,&a,&b);
  /* Note: trim modifies t, a is start */
  /* Need original stripped string for start/end pipe checks */
  char *stripped = xstrdup(a);
  buf_t cur; buf_init(&cur);
  int escaped=0, incode=0;
  for(char *p=a; *p; p++){
    char c=*p;
    if(escaped){ buf_appendc(&cur,c); escaped=0; }
    else if(c=='\\'){ buf_appendc(&cur,c); escaped=1; }
    else if(c=='`'){ incode=!incode; buf_appendc(&cur,c); }
    else if(c=='|' && !incode){ sv_push(out, buf_steal(&cur)); buf_init(&cur); }
    else buf_appendc(&cur,c);
  }
  sv_push(out, buf_steal(&cur));
  buf_free(&cur);
  size_t sl=strlen(stripped);
  if(sl>0 && stripped[0]=='|' && out->n>0 && out->cells[0][0]=='\0'){
    free(out->cells[0]); memmove(&out->cells[0],&out->cells[1],(size_t)(out->n-1)*sizeof(char*)); out->n--;
  }
  if(sl>0 && stripped[sl-1]=='|' && !(sl>=2 && stripped[sl-2]=='\\') && out->n>0 && out->cells[out->n-1][0]=='\0'){
    free(out->cells[out->n-1]); out->n--;
  }
  for(int i=0;i<out->n;i++){
    /* strip cell */
    char *c=out->cells[i];
    char *x,*y; /* trim copy */
    char *tmp=xstrdup(c);
    trim(tmp,&x,&y);
    /* replace \| -> | */
    buf_t nb; buf_init(&nb);
    for(char *p=x; *p; p++){
      if(p[0]=='\\' && p[1]=='|'){ buf_appendc(&nb,'|'); p++; }
      else buf_appendc(&nb,*p);
    }
    free(c); free(tmp);
    out->cells[i]=buf_steal(&nb);
  }
  free(stripped); free(t);
}

static int is_delim_cell(const char *c){
  if(!c||!*c) return 0;
  const char *p=c;
  if(*p==':') p++;
  if(!*p) return 0;
  while(*p=='-') p++;
  while(*p==':') p++;
  return *p=='\0';
}
static int is_delim_row(strvec *v){
  if(!v||v->n==0) return 0;
  for(int i=0;i<v->n;i++) if(!is_delim_cell(v->cells[i])) return 0;
  return 1;
}
static void delim_aligns(strvec *v, char ***aligns, int *n){
  *n=v->n;
  *aligns=malloc((size_t)v->n*sizeof(char*));
  for(int i=0;i<v->n;i++){
    const char *c=v->cells[i];
    size_t L=strlen(c);
    int l = L>0 && c[0]==':';
    int r = L>0 && c[L-1]==':';
    const char *a = (l&&r)?"center":(r?"right":"left");
    (*aligns)[i]=xstrdup(a);
  }
}

/* ---------- inline ---------- */
static int is_url_autolink(const char *s, int *len){
  /* s points after '<' ? caller handles */
  if(starts_with(s,"https://")||starts_with(s,"http://")||starts_with(s,"ftp://")){
    int n=0;
    while(s[n] && s[n]!='<' && s[n]!='>' && !isspace((unsigned char)s[n])) n++;
    if(s[n]=='>'){ *len=n; return 1; }
  }
  return 0;
}
static int is_email_autolink(const char *s, int *len){
  /* s after '<' */
  int n=0;
  /* local [A-Za-z0-9._%+-]+ */
  if(!isalnum((unsigned char)s[0]) && s[0]!='.' && s[0]!='_' && s[0]!='%' && s[0]!='+' && s[0]!='-') return 0;
  while(isalnum((unsigned char)s[n])||s[n]=='.'||s[n]=='_'||s[n]=='%'||s[n]=='+'||s[n]=='-') n++;
  if(s[n]!='@') return 0;
  n++;
  int host_start=n;
  if(!isalnum((unsigned char)s[n])) return 0;
  while(isalnum((unsigned char)s[n])||s[n]=='.'||s[n]=='-') n++;
  /* need at least one dot + TLD */
  int lastdot=-1;
  for(int i=host_start;i<n;i++) if(s[i]=='.') lastdot=i;
  if(lastdot<0) return 0;
  if(s[n]!='>') return 0;
  /* TLD >=2 letters */
  int tld=n-lastdot-1;
  if(tld<2) return 0;
  for(int i=lastdot+1;i<n;i++) if(!isalpha((unsigned char)s[i])) return 0;
  /* host must not start/end with dot or dash? approximate */
  *len=n; return 1;
}

static char *replace_autolinks(const char *in){
  buf_t b; buf_init(&b);
  const char *p=in;
  while(*p){
    if(*p=='<'){
      int len;
      if(is_url_autolink(p+1,&len)){ buf_appendn(&b,p+1,(size_t)len); p+=1+len+1; continue; }
      if(is_email_autolink(p+1,&len)){ buf_appendn(&b,p+1,(size_t)len); p+=1+len+1; continue; }
    }
    buf_appendc(&b,*p++);
  }
  return buf_steal(&b);
}

static char *replace_images(const char *in){
  /* ![alt](src) -> alt */
  buf_t b; buf_init(&b);
  const char *p=in;
  while(*p){
    if(p[0]=='!' && p[1]=='['){
      const char *rb=strchr(p+2,']');
      if(rb && rb[1]=='('){
        const char *rp=strchr(rb+2,')');
        if(rp){ buf_appendn(&b,p+2,(size_t)(rb-(p+2))); p=rp+1; continue; }
      }
    }
    buf_appendc(&b,*p++);
  }
  return buf_steal(&b);
}

static char *replace_links(const char *in){
  /* [text](url) -> text */
  buf_t b; buf_init(&b);
  const char *p=in;
  while(*p){
    if(*p=='['){
      const char *rb=strchr(p+1,']');
      if(rb && rb[1]=='('){
        const char *rp=strchr(rb+2,')');
        if(rp){ buf_appendn(&b,p+1,(size_t)(rb-(p+1))); p=rp+1; continue; }
      }
    }
    buf_appendc(&b,*p++);
  }
  return buf_steal(&b);
}

static char *repl_bold_strike_code(const char *in, int ansi){
  /* Sequential like regex: bold, strike, code */
  /* Three passes */
  char *cur = xstrdup(in);
  for(int pass=0;pass<3;pass++){
    buf_t b; buf_init(&b);
    const char *p=cur;
    if(pass==0){
      /* bold ** or __ */
      while(*p){
        if((p[0]=='*'&&p[1]=='*')||(p[0]=='_'&&p[1]=='_')){
          const char m1=p[0];
          const char *q=p+2;
          int found=0; const char *close=NULL;
          for(const char *t=q; *t; t++){
            if(t[0]==m1 && t[1]==m1){ close=t; found=1; break; }
          }
          if(found){
            if(ansi){ buf_append(&b,ANSI_BOLD); buf_appendn(&b,q,(size_t)(close-q)); buf_append(&b,ANSI_RESET); }
            else buf_appendn(&b,q,(size_t)(close-q));
            p=close+2; continue;
          }
        }
        buf_appendc(&b,*p++);
      }
    } else if(pass==1){
      /* strikethrough ~~(.+?)~~ */
      while(*p){
        if(p[0]=='~'&&p[1]=='~'){
          const char *q=p+2; const char *close=NULL;
          for(const char *t=q; *t; t++) if(t[0]=='~'&&t[1]=='~'){ close=t; break; }
          if(close){
            if(ansi){ buf_append(&b,ANSI_STRIKE); buf_appendn(&b,q,(size_t)(close-q)); buf_append(&b,ANSI_RESET); }
            else buf_appendn(&b,q,(size_t)(close-q));
            p=close+2; continue;
          }
        }
        buf_appendc(&b,*p++);
      }
    } else {
      if(ansi){
        while(*p){
          if(*p=='`'){
            const char *close=strchr(p+1,'`');
            if(close){ buf_append(&b,ANSI_DIM); buf_appendn(&b,p+1,(size_t)(close-(p+1))); buf_append(&b,ANSI_RESET); p=close+1; continue; }
          }
          buf_appendc(&b,*p++);
        }
      } else {
        /* plain: code plus single emphasis stripping */
        buf_t tmp; buf_init(&tmp);
        const char *q=cur;
        while(*q){
          if(*q=='*'||*q=='_'||*q=='`'){
            char m=*q;
            if(m=='`'){
              const char *close=strchr(q+1,'`');
              if(close){ buf_appendn(&tmp,q+1,(size_t)(close-(q+1))); q=close+1; continue; }
            } else {
              /* single emphasis: find closer; content [^ *_]+? Python (\*|_)([^*_]+)\1 non-greedy */
              const char *t=q+1; const char *close=NULL;
              while(*t && *t!='*' && *t!='_'){ t++; if(*t==m){ close=t; break; } }
              /* The above loop stops at first * or _ ; if it's m and length>0 then ok */
              if(close && close>q+1){ buf_appendn(&tmp,q+1,(size_t)(close-(q+1))); q=close+1; continue; }
            }
          }
          buf_appendc(&tmp,*q++);
        }
        free(cur); cur=buf_steal(&tmp); buf_free(&tmp);
        /* cur already has code stripped; skip further b append for plain code pass */
        /* For plain code pass, we already handled ` above; break to avoid double */
        break;
      }
    }
    free(cur); cur=buf_steal(&b); buf_free(&b);
    /* for ansi pass 2 is code; for plain pass 2 is code+em combined — handled */
    if(!ansi && pass==2) break;
  }
  return cur;
}

char *inline_render(const char *text, int ansi){
  char *a=replace_autolinks(text);
  char *b=replace_images(a); free(a);
  char *c=replace_links(b); free(b);
  char *d=repl_bold_strike_code(c,ansi); free(c);
  return d;
}

/* table */

/* ---------- table ---------- */
typedef struct { strvec *rows; int nrows; int cap; } table_rows;
static void tr_push(table_rows *t, strvec *row){
  if(t->nrows>=t->cap){int nc=t->cap?t->cap*2:8; strvec *p=realloc(t->rows,(size_t)nc*sizeof(strvec)); if(!p) abort(); t->rows=p; t->cap=nc;}
  t->rows[t->nrows++]=*row;
}

static void fit_widths(int *widths, int n, int avail){
  if(avail<1) avail=1;
  int sum=0; for(int i=0;i<n;i++) sum+=widths[i];
  while(sum>avail){
    int widest=0;
    for(int i=1;i<n;i++) if(widths[i]>widths[widest]) widest=i;
    /* Python max by (widths[i], -i) => first max on tie; our > keeps first */
    if(widths[widest]<=1) break;
    widths[widest]--; sum--;
  }
}

static char *pad_cell(const char *text, int width, const char *align){
  int gap=width-visible_len(text);
  if(gap<0) gap=0;
  buf_t b; buf_init(&b);
  if(!strcmp(align,"right")){ for(int i=0;i<gap;i++) buf_appendc(&b,' '); buf_append(&b,text); }
  else if(!strcmp(align,"center")){ int l=gap/2; for(int i=0;i<l;i++) buf_appendc(&b,' '); buf_append(&b,text); for(int i=0;i<gap-l;i++) buf_appendc(&b,' '); }
  else { buf_append(&b,text); for(int i=0;i<gap;i++) buf_appendc(&b,' '); }
  return buf_steal(&b);
}

static char *render_table(strvec *header, char **aligns, int nalign, table_rows *body, int width, int ansi){
  int count = header->n;
  if(nalign>count) count=nalign;
  if(count<1) count=1;
  /* normalize header/aligns/body to count */
  strvec h={0};
  for(int i=0;i<count;i++) sv_push(&h, xstrdup(i<header->n?header->cells[i]:""));
  char **al=malloc((size_t)count*sizeof(char*));
  for(int i=0;i<count;i++) al[i]=xstrdup(i<nalign?aligns[i]:"left");
  int nrows = body->nrows+1;
  char ***rendered=malloc((size_t)nrows*sizeof(char**));
  for(int i=0;i<nrows;i++){
    rendered[i]=malloc((size_t)count*sizeof(char*));
    for(int j=0;j<count;j++){
      const char *cell="";
      if(i==0) cell=h.cells[j];
      else {
        strvec *r=&body->rows[i-1];
        if(j<r->n) cell=r->cells[j];
      }
      rendered[i][j]=inline_render(cell,ansi);
    }
  }
  int *nat=malloc((size_t)count*sizeof(int));
  for(int j=0;j<count;j++) nat[j]=1;
  for(int i=0;i<nrows;i++) for(int j=0;j<count;j++){
    int v=visible_len(rendered[i][j]);
    if(v>nat[j]) nat[j]=v;
  }
  int avail = width - (3*count+1);
  if(avail<count) avail=count;
  if(avail<1) avail=1;
  int *widths=malloc((size_t)count*sizeof(int));
  for(int j=0;j<count;j++) widths[j]=nat[j];
  fit_widths(widths,count,avail);
  /* wrap each cell */
  char ****wrapped=malloc((size_t)nrows*sizeof(char***));
  int **wn=malloc((size_t)nrows*sizeof(int*));
  for(int i=0;i<nrows;i++){
    wrapped[i]=malloc((size_t)count*sizeof(char**));
    wn[i]=malloc((size_t)count*sizeof(int));
    for(int j=0;j<count;j++){
      int nn=0;
      wrapped[i][j]=wrap_ansi(rendered[i][j], widths[j], &nn);
      wn[i][j]=nn;
    }
  }
  /* build lines */
  line_vec out={0};
  /* top */
  {
    buf_t b; buf_init(&b); buf_append(&b,"┌");
    for(int j=0;j<count;j++){ for(int k=0;k<widths[j]+2;k++) buf_append(&b,"─"); buf_append(&b, j+1<count?"┬":"┐"); }
    lv_push(&out, buf_steal(&b));
  }
  /* helper to append a row */
  for(int i=0;i<nrows;i++){
    /* header bold when ansi */
    char ***row=wrapped[i]; int *rn=wn[i];
    int h=1; for(int j=0;j<count;j++) if(rn[j]>h) h=rn[j];
    for(int d=0;d<h;d++){
      buf_t b; buf_init(&b); buf_append(&b,"│");
      for(int j=0;j<count;j++){
        const char *chunk = d<rn[j] ? row[j][d] : "";
        /* bold header */
        char *owned=NULL; const char *use=chunk;
        if(ansi && i==0 && visible_len(chunk)>0){
          buf_t bb; buf_init(&bb); buf_append(&bb,ANSI_BOLD); buf_append(&bb,chunk); buf_append(&bb,ANSI_RESET);
          owned=buf_steal(&bb); use=owned;
        }
        char *padded=pad_cell(use, widths[j], al[j]);
        buf_append(&b," "); buf_append(&b,padded); buf_append(&b," ");
        free(padded); if(owned) free(owned);
        buf_append(&b, j+1<count?"│":"│");
      }
      /* fix trailing: built with │ separators; ensure final char is │ (we appended one per col, last also │) */
      lv_push(&out, buf_steal(&b));
    }
    if(i+1<nrows){
      buf_t b; buf_init(&b); buf_append(&b,"├");
      for(int j=0;j<count;j++){ for(int k=0;k<widths[j]+2;k++) buf_append(&b,"─"); buf_append(&b, j+1<count?"┼":"┤"); }
      lv_push(&out, buf_steal(&b));
    }
  }
  /* bottom */
  {
    buf_t b; buf_init(&b); buf_append(&b,"└");
    for(int j=0;j<count;j++){ for(int k=0;k<widths[j]+2;k++) buf_append(&b,"─"); buf_append(&b, j+1<count?"┴":"┘"); }
    lv_push(&out, buf_steal(&b));
  }
  buf_t res; buf_init(&res);
  for(int i=0;i<out.n;i++){ if(i) buf_appendc(&res,'\n'); buf_append(&res,out.lines[i]); }
  char *ret=buf_steal(&res);
  /* cleanup */
  lv_free(&out);
  sv_free(&h);
  for(int j=0;j<count;j++) free(al[j]);
  free(al);
  for(int i=0;i<nrows;i++){ for(int j=0;j<count;j++) free(rendered[i][j]); free(rendered[i]); }
  free(rendered); free(nat); free(widths);
  for(int i=0;i<nrows;i++){ for(int j=0;j<count;j++) free_lines(wrapped[i][j], wn[i][j]); free(wrapped[i]); free(wn[i]); }
  free(wrapped); free(wn);
  return ret;
}

static int parse_table(char **lines, int n, int pos, strvec *header, char ***aligns, int *nalign, table_rows *body, int *next){
  if(pos+1>=n) return 0;
  if(!strchr(lines[pos],'|')) return 0;
  strvec h={0}, d={0};
  split_table_row(lines[pos],&h);
  split_table_row(lines[pos+1],&d);
  if(!is_delim_row(&d) || h.n!=d.n){ sv_free(&h); sv_free(&d); return 0; }
  *header=h;
  char **al=NULL; int na=0; delim_aligns(&d,&al,&na);
  *aligns=al; *nalign=na;
  sv_free(&d);
  body->rows=NULL; body->nrows=0; body->cap=0;
  int p=pos+2;
  while(p<n){
    const char *line=lines[p];
    char *t=xstrdup(line); char *a,*b; trim(t,&a,&b);
    if(a[0]=='\0'){ free(t); break; }
    if(!strchr(line,'|')){ free(t); break; }
    if(starts_with(a,"```")){ free(t); break; }
    free(t);
    strvec row={0};
    split_table_row(line,&row);
    if(is_delim_row(&row)){ sv_free(&row); break; }
    tr_push(body,&row);
    p++;
  }
  *next=p;
  return 1;
}

/* ---------- regex helpers (no lib) ---------- */
static int is_hline(const char *line){
  char *t=xstrdup(line); char *a,*b; trim(t,&a,&b);
  int ok = a[0]=='-' && a[1]=='-' && a[2]=='-';
  /* Python ^---+\s*$ after strip: need >=3 dashes only */
  if(ok){
    for(char *p=a; *p; p++) if(*p!='-'){ ok=0; break; }
  }
  free(t); return ok;
}
static int parse_heading(const char *line, int *level, const char **text){
  int lvl=0; while(line[lvl]=='#' && lvl<7) lvl++;
  if(lvl==0||lvl>6) return 0;
  if(lvl>=7) return 0;
  if(line[lvl]!=' ' && line[lvl]!='\t') return 0;
  const char *p=line+lvl;
  while(*p==' '||*p=='\t') p++;
  if(!*p) return 0;
  *level=lvl; *text=p; return 1;
}
static int parse_bullet(const char *line, char **marker, const char **rest){
  /* ^(\s*(?:[-*+]|\d+\.)\s+)(.*) */
  const char *p=line;
  while(*p==' '||*p=='\t') p++;
  if(*p=='-'||*p=='*'||*p=='+'){ p++; }
  else if(isdigit((unsigned char)*p)){
    const char *q=p;
    while(isdigit((unsigned char)*q)) q++;
    if(*q!='.') return 0;
    p=q+1;
  } else return 0;
  if(*p!=' '&&*p!='\t') return 0;
  const char *m=p;
  while(*m==' '||*m=='\t'){
    /* marker includes trailing spaces: first run */
    m++;
    /* but bullet regex \s+ then (.*) — marker is prefix up to last \s of run? Actually group1 is \s*marker\s+ greedy. It captures up to all trailing spaces before content. */
    break;
  }
  /* compute marker as line up to start of content (all spaces after symbol) */
  const char *cnt=p;
  while(*cnt==' '||*cnt=='\t') cnt++;
  size_t mlen=(size_t)(cnt-line);
  *marker=xstrdup(line); (*marker)[mlen]='\0';
  *rest=cnt;
  return 1;
}
static int parse_quote(const char *line, const char **rest){
  /* ^(>\s*)+(.*) */
  const char *p=line;
  if(*p!='>') return 0;
  while(*p=='>'){ p++; while(*p==' '||*p=='\t') p++; }
  *rest=p; return 1;
}

/* ---------- main render ---------- */
char *render_text(const char *text, int width, int ansi){
  if(width<1) width=1;
  /* split lines */
  line_vec all={0};
  {
    const char *p=text?text:"";
    const char *start=p;
    for(;;){
      const char *nl=strchr(start,'\n');
      if(!nl){ lv_push(&all, xstrdup(start)); break; }
      size_t len=(size_t)(nl-start);
      /* strip trailing \r */
      if(len>0 && start[len-1]=='\r') len--;
      lv_push(&all, xstrndup(start,len));
      start=nl+1;
      if(*start=='\0'){ /* trailing newline: Python splitlines drops last empty; we already pushed line before nl. If text ends with \n, splitlines has no extra "". Our loop pushed that last line; break without extra. */ break; }
    }
    /* Edge: text=="" -> splitlines [] ; our code pushes [""] . Match Python: "".splitlines()==[] . Handle: */
    if(text && text[0]=='\0'){ lv_free(&all); }
  }
  line_vec out={0};
  int in_fence=0;
  line_vec fence={0};
  char fence_lang[64]="";

  for(int pos=0; pos<all.n; ){
    const char *line=all.lines[pos];
    char *t=xstrdup(line); char *a,*b; trim(t,&a,&b);
    if(starts_with(a,"```")){
      if(in_fence){
        highlight_out h=highlight_block(fence.lines, fence.n, fence_lang, ansi);
        for(int i=0;i<h.n;i++) lv_push(&out, h.data[i]);
        free(h.data);
        lv_free(&fence);
      } else {
        const char *info=a+3;
        while(*info==' '||*info=='\t') info++;
        int k=0;
        while(info[k] && !isspace((unsigned char)info[k]) && k<63){ fence_lang[k]=tolower((unsigned char)info[k]); k++; }
        fence_lang[k]=0;
      }
      in_fence=!in_fence;
      free(t); pos++; continue;
    }
    free(t);
    if(in_fence){
      lv_push(&fence, xstrdup(line)); pos++; continue;
    }
    int level; const char *ht=NULL;
    if(parse_heading(line,&level,&ht)){
      /* ht may have trailing spaces; inline needs original without trailing? Python uses heading.group(2).strip() */
      char *hcopy=xstrdup(ht); char *x,*y; trim(hcopy,&x,&y);
      char *inl=inline_render(x,ansi);
      /* plain for rule len: strip ansi */
      buf_t plain; buf_init(&plain);
      {
        const char *p=inl; const char *e=inl+strlen(inl);
        while(p<e){
          if(p[0]=='\x1b' && p+1<e && p[1]=='['){
            const char *q=p+2;
            while(q<e && *q!='m') q++;
            if(q<e){ p=q+1; continue; }
          }
          buf_appendc(&plain,*p++);
        }
      }
      char *ps=buf_steal(&plain);
      int plen=utf8_codepoints(ps);
      buf_t h; buf_init(&h);
      if(ansi){ buf_append(&h,ANSI_HEADING); buf_append(&h,inl); buf_append(&h,ANSI_RESET); } else buf_append(&h,inl);
      lv_push(&out, buf_steal(&h));
      int rulelen = plen<width?plen:width;
      if(rulelen<0) rulelen=0;
      buf_t r; buf_init(&r); char rc = (level==1)?'=':'-';
      for(int i=0;i<rulelen;i++) buf_appendc(&r,rc);
      lv_push(&out, buf_steal(&r));
      free(ps); free(inl); free(hcopy); pos++; continue;
    }
    if(is_hline(line)){
      buf_t r; buf_init(&r); for(int i=0;i<width;i++) buf_append(&r,"─");
      lv_push(&out, buf_steal(&r)); pos++; continue;
    }
    {
      char *tt=xstrdup(line); char *aa,*bb; trim(tt,&aa,&bb);
      if(aa[0]=='\0'){ lv_push(&out, xstrdup("")); free(tt); pos++; continue; }
      free(tt);
    }
    {
      strvec hdr={0}; char **al=NULL; int na=0; table_rows body={0}; int nxt=0;
      if(parse_table(all.lines, all.n, pos, &hdr,&al,&na,&body,&nxt)){
        char *tbl=render_table(&hdr,al,na,&body,width,ansi);
        /* split tbl by \n into out lines (render_table returns \n joined) */
        char *tc=xstrdup(tbl);
        char *start=tc;
        for(char *p=tc; ; p++){
          if(*p=='\n'||*p=='\0'){
            int last = (*p=='\0');
            *p='\0';
            lv_push(&out, xstrdup(start));
            if(last) break;
            start=p+1;
          }
        }
        free(tc); free(tbl);
        sv_free(&hdr);
        for(int i=0;i<na;i++) free(al[i]);
        free(al);
        for(int i=0;i<body.nrows;i++) sv_free(&body.rows[i]);
        free(body.rows);
        pos=nxt; continue;
      }
      sv_free(&hdr);
      if(al) { for(int i=0;i<na;i++) free(al[i]); free(al); }
      if(body.rows) { for(int i=0;i<body.nrows;i++) sv_free(&body.rows[i]); free(body.rows); }
    }
    {
      char *marker=NULL; const char *rest=NULL;
      if(parse_bullet(line,&marker,&rest)){
        const char *raw=rest;
        /* task list ^\[([ xX])\]\s+(.*) */
        if(raw[0]=='[' && (raw[1]==' '||raw[1]=='x'||raw[1]=='X') && raw[2]==']' && (raw[3]==' '||raw[3]=='\t')){
          const char *box = (raw[1]=='x'||raw[1]=='X')?"☑":"☐";
          const char *q=raw+3; while(*q==' '||*q=='\t') q++;
          buf_t nb; buf_init(&nb); buf_append(&nb,box); buf_appendc(&nb,' '); buf_append(&nb,q);
          char *nr=buf_steal(&nb);
          char *inl=inline_render(nr,ansi);
          int mlen=utf8_codepoints(marker);
          int eff=width-mlen; if(eff<1) eff=1;
          int nn=0; char **ws=wrap_ansi(inl,eff,&nn);
          buf_t first; buf_init(&first); buf_append(&first,marker); buf_append(&first, ws[0]);
          lv_push(&out, buf_steal(&first));
          for(int i=1;i<nn;i++){
            buf_t bb; buf_init(&bb);
            for(int k=0;k<mlen;k++) buf_appendc(&bb,' ');
            buf_append(&bb,ws[i]);
            lv_push(&out, buf_steal(&bb));
          }
          free_lines(ws,nn); free(inl); free(nr); free(marker); pos++; continue;
        } else {
          char *inl=inline_render(raw,ansi);
          int mlen=utf8_codepoints(marker);
          int eff=width-mlen; if(eff<1) eff=1;
          int nn=0; char **ws=wrap_ansi(inl,eff,&nn);
          buf_t first; buf_init(&first); buf_append(&first,marker); buf_append(&first, ws[0]);
          lv_push(&out, buf_steal(&first));
          for(int i=1;i<nn;i++){
            buf_t bb; buf_init(&bb);
            for(int k=0;k<mlen;k++) buf_appendc(&bb,' ');
            buf_append(&bb,ws[i]);
            lv_push(&out, buf_steal(&bb));
          }
          free_lines(ws,nn); free(inl); free(marker); pos++; continue;
        }
      }
    }
    {
      const char *qr=NULL;
      if(parse_quote(line,&qr)){
        char *inl=inline_render(qr,ansi);
        int eff=width-2; if(eff<1) eff=1;
        int nn=0; char **ws=wrap_ansi(inl,eff,&nn);
        for(int i=0;i<nn;i++){
          buf_t bb; buf_init(&bb); buf_append(&bb,"│ "); buf_append(&bb,ws[i]);
          lv_push(&out, buf_steal(&bb));
        }
        free_lines(ws,nn); free(inl); pos++; continue;
      }
    }
    {
      char *inl=inline_render(line,ansi);
      int nn=0; char **ws=wrap_ansi(inl,width,&nn);
      for(int i=0;i<nn;i++) lv_push(&out, ws[i]);
      free(ws); free(inl); pos++; continue;
    }
  }
  if(in_fence){
    highlight_out h=highlight_block(fence.lines, fence.n, fence_lang, ansi);
    for(int i=0;i<h.n;i++) lv_push(&out, h.data[i]);
    free(h.data);
  }
  lv_free(&fence);
  lv_free(&all);
  buf_t res; buf_init(&res);
  for(int i=0;i<out.n;i++){ buf_append(&res,out.lines[i]); buf_appendc(&res,'\n'); }
  lv_free(&out);
  /* rstrip like Python: return "\n".join(out).rstrip()+"\n" . Our res ends with \n per line; rstrip trailing newlines/spaces? Python rstrip strips whitespace including spaces. Then adds one \n. So strip trailing \n, spaces, tabs, etc. but keep internal. */
  {
    size_t L=res.len;
    while(L>0 && (res.data[L-1]=='\n' || res.data[L-1]==' ' || res.data[L-1]=='\t' || res.data[L-1]=='\r')) res.data[--L]='\0', res.len=L;
    buf_appendc(&res,'\n');
  }
  return buf_steal(&res);
}
