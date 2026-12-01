#include "browser.h"
#include "buf.h"
#include "render.h"
#include "util.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/wait.h>

typedef struct { char *path; char *name; char *title; } entry_t;

static char *xstrdup(const char *s){ char *p=strdup(s?s:""); if(!p) abort(); return p; }

/* list markdown files sorted by basename lower */
static int has_md_ext(const char *name){
  const char *dot = strrchr(name,'.');
  if(!dot) return 0;
  if(!strcasecmp(dot,".md")) return 1;
  if(!strcasecmp(dot,".markdown")) return 1;
  if(!strcasecmp(dot,".mdown")) return 1;
  if(!strcasecmp(dot,".mkd")) return 1;
  return 0;
}

static int cmp_entry(const void *a, const void *b){
  const entry_t *ea=(const entry_t*)a, *eb=(const entry_t*)b;
  /* case-insensitive compare basename lower like Python: sort key basename lower */
  char lb1[512], lb2[512];
  size_t n1=strlen(ea->name), n2=strlen(eb->name);
  if(n1>=sizeof lb1) n1=sizeof lb1-1;
  if(n2>=sizeof lb2) n2=sizeof lb2-1;
  for(size_t i=0;i<n1;i++) lb1[i]=tolower((unsigned char)ea->name[i]);
  lb1[n1]=0;
  for(size_t i=0;i<n2;i++) lb2[i]=tolower((unsigned char)eb->name[i]);
  lb2[n2]=0;
  return strcmp(lb1,lb2);
}

static char *read_file_title(const char *path){
  FILE *f=fopen(path,"r");
  if(!f) goto fallback;
  {
    char line[4096];
    for(int i=0;i<30;i++){
      if(!fgets(line,sizeof line,f)) break;
      /* strip newline */
      size_t L=strlen(line);
      while(L>0 && (line[L-1]=='\n'||line[L-1]=='\r')) line[--L]=0;
      /* trim */
      char *p=line;
      while(*p==' '||*p=='\t'||*p=='\r'||*p=='\n') p++;
      if(!*p) continue;
      if((p[0]=='#' && p[1] && p[1]!='#') || (p[0]=='#')){
        /* require #{1,6} + space */
        int lvl=0; while(p[lvl]=='#' && lvl<7) lvl++;
        if(lvl>=1 && lvl<=6 && (p[lvl]==' '||p[lvl]=='\t')){
          const char *t=p+lvl;
          while(*t==' '||*t=='\t') t++;
          /* inline plain */
          char *inl=inline_render(t,0);
          /* collapse spaces, strip */
          /* split and join */
          buf_t b; buf_init(&b);
          int need_space=0;
          const char *q=inl;
          while(*q){
            while(*q==' '||*q=='\t'||*q=='\n') q++;
            if(!*q) break;
            if(need_space) buf_appendc(&b,' ');
            while(*q && *q!=' ' && *q!='\t' && *q!='\n'){ buf_appendc(&b,*q++); }
            need_space=1;
          }
          fclose(f); free(inl);
          char *t2=buf_steal(&b);
          if(t2[0]){
            if(strlen(t2)>100){ t2[100]=0; /* truncate bytes; ok for ASCII titles (Python truncates chars) */ }
            return t2;
          }
          free(t2); goto fallback;
        }
      }
    }
    fclose(f);
  }
fallback:;
  const char *base=strrchr(path,'/');
  base = base ? base+1 : path;
  const char *dot=strrchr(base,'.');
  if(dot && dot!=base) return strndup(base,(size_t)(dot-base));
  return xstrdup(base);
}

/* render menu text like Python render_menu */
static char *render_menu(const char *label, entry_t *e, int n, int sel, int top, int visible, int width, int ansi){
  if(width<20) width=20;
  buf_t b; buf_init(&b);
  char hdr[1024];
  snprintf(hdr,sizeof hdr,"%s (%d %s)", label, n, n==1?"file":"files");
  if(ansi){ buf_append(&b,ANSI_BOLD); buf_append(&b,hdr); buf_append(&b,ANSI_RESET); }
  else buf_append(&b,hdr);
  buf_appendc(&b,'\n');
  int rulelen = (int)strlen(hdr) < width ? (int)strlen(hdr) : width;
  for(int i=0;i<rulelen;i++) buf_append(&b,"─");
  int end = top + (visible>0?visible:1);
  if(end>n) end=n;
  for(int i=top;i<end;i++){
    buf_appendc(&b,'\n');
    char suffix[600];
    snprintf(suffix,sizeof suffix," (%s)", e[i].name);
    int budget=width-4;
    char text[1024];
    const char *title=e[i].title;
    const char *fname=e[i].name;
    int tlen=utf8_codepoints(title), flen=utf8_codepoints(suffix);
    (void)flen;
    char *tcopy=xstrdup(title);
    /* budget logic on codepoints (Python uses len()) */
    int total = tlen + (int)strlen(suffix); /* suffix ascii */
    if(budget<1){ text[0]=0; }
    else if(total<=budget){
      snprintf(text,sizeof text,"%s%s",tcopy,suffix);
    } else if(budget>(int)strlen(suffix)+4){
      int keep=budget-(int)strlen(suffix)-1;
      /* truncate title to keep codepoints */
      char *tr=xstrdup(tcopy);
      if((int)strlen(tr)>keep){
        /* utf8-aware truncate to keep codepoints */
        int c2=0; size_t bytepos=0;
        const unsigned char *u=(const unsigned char*)tr;
        while(u[bytepos] && c2<keep){ if((u[bytepos]&0xC0)!=0x80) c2++; bytepos++; }
        tr[bytepos]=0;
      }
      {
        size_t tl=strlen(tr);
        if(tl>800) tl=800;
        memcpy(text,tr,tl);
        text[tl]=0;
        strcat(text,"…");
        strcat(text,suffix);
      }
      free(tr);
    } else {
      if((int)strlen(fname)<=budget) snprintf(text,sizeof text,"%.1023s",fname);
      else {
        /* truncate fname to budget-1 + … */
        char tmp[512]; snprintf(tmp,sizeof tmp,"%s",fname);
        int c2=0; size_t bp=0;
        const unsigned char *u=(const unsigned char*)tmp;
        while(u[bp] && c2<budget-1){ if((u[bp]&0xC0)!=0x80) c2++; bp++; }
        tmp[bp]=0;
        snprintf(text,sizeof text,"%s…",tmp);
      }
    }
    free(tcopy);
    const char *marker = (i==sel)?"▸":" ";
    buf_t row; buf_init(&row);
    buf_append(&row,marker); buf_appendc(&row,' '); buf_append(&row,text);
    if(ansi && i==sel){ buf_append(&b,"\x1b[7m"); buf_append(&b,row.data?row.data:""); buf_append(&b,ANSI_RESET); }
    else buf_append(&b,row.data?row.data:"");
    buf_free(&row);
  }
  buf_appendc(&b,'\n'); buf_appendc(&b,'\n');
  const char *hint="↑↓ navigate · Enter open · q quit";
  if(ansi){ buf_append(&b,ANSI_DIM); buf_append(&b,hint); buf_append(&b,ANSI_RESET); }
  else buf_append(&b,hint);
  return buf_steal(&b);
}

static int menu_adjust(int sel, int top, int visible){
  if(visible<=0) return 0;
  if(sel<top) return sel;
  if(sel>=top+visible) return sel-visible+1;
  return top;
}

/* key parsing like Python _parse_key_bytes */
int key_parse(const char *first1, const char *rest, char *out, int n){
  /* first1: single char string or "" for EOF; rest: bytes after ESC */
  if(!first1 || !first1[0]){ snprintf(out,n,"quit"); return 0; }
  if(first1[0]=='\x1b'){
    if(!rest || !rest[0]){ snprintf(out,n,"quit"); return 0; }
    if(!strcmp(rest,"[A")||!strcmp(rest,"OA")){ snprintf(out,n,"up"); return 0; }
    if(!strcmp(rest,"[B")||!strcmp(rest,"OB")){ snprintf(out,n,"down"); return 0; }
    if(!strcmp(rest,"[H")||!strcmp(rest,"[1~")||!strcmp(rest,"[7~")||!strcmp(rest,"OH")){ snprintf(out,n,"home"); return 0; }
    if(!strcmp(rest,"[F")||!strcmp(rest,"[4~")||!strcmp(rest,"[8~")||!strcmp(rest,"OF")){ snprintf(out,n,"end"); return 0; }
    if(!strcmp(rest,"[5~")){ snprintf(out,n,"pageup"); return 0; }
    if(!strcmp(rest,"[6~")){ snprintf(out,n,"pagedown"); return 0; }
    if(rest[0]=='[' && rest[1]=='5'){ snprintf(out,n,"pageup"); return 0; }
    if(rest[0]=='[' && rest[1]=='6'){ snprintf(out,n,"pagedown"); return 0; }
    if(rest[0]=='[' && (rest[1]=='1'||rest[1]=='7')){ snprintf(out,n,"home"); return 0; }
    if(rest[0]=='[' && (rest[1]=='4'||rest[1]=='8')){ snprintf(out,n,"end"); return 0; }
    if(!strcmp(rest,"[C")||!strcmp(rest,"[D")||!strcmp(rest,"OC")||!strcmp(rest,"OD")){ snprintf(out,n,"unknown"); return 0; }
    if(strlen(rest)==1){ snprintf(out,n,"quit"); return 0; }
    snprintf(out,n,"unknown"); return 0;
  }
  if(first1[0]=='\r' || first1[0]=='\n'){ snprintf(out,n,"enter"); return 0; }
  if(first1[0]=='q'||first1[0]=='Q'||first1[0]=='\x03'||first1[0]=='\x04'){ snprintf(out,n,"quit"); return 0; }
  if(first1[0]=='k'||first1[0]=='K'){ snprintf(out,n,"up"); return 0; }
  if(first1[0]=='j'||first1[0]=='J'){ snprintf(out,n,"down"); return 0; }
  if(first1[0]==' '){ snprintf(out,n,"pagedown"); return 0; }
  if(first1[0]=='g'){ snprintf(out,n,"home"); return 0; }
  if(first1[0]=='G'){ snprintf(out,n,"end"); return 0; }
  snprintf(out,n,"unknown"); return 0;
}

static int read_menu_key_raw(char *out, size_t outsz){
  struct termios oldt, newt;
  int fd=STDIN_FILENO;
  if(tcgetattr(fd,&oldt)==-1) return -1;
  newt=oldt;
  /* tty.setraw approx: disable ICANON, ECHO, ISIG, IEXTEN etc. Use cfmakeraw */
  cfmakeraw(&newt);
  if(tcsetattr(fd,TCSADRAIN,&newt)==-1) return -1;
  int rc=-1;
  unsigned char first=0;
  ssize_t r=read(fd,&first,1);
  if(r<=0){ key_parse("", "", out, (int)outsz); rc=0; }
  else if(first!='\x1b'){
    char f[2]={(char)first,0};
    key_parse(f,"",out,(int)outsz); rc=0;
  } else {
    /* select 150ms */
    fd_set rf; FD_ZERO(&rf); FD_SET(fd,&rf);
    struct timeval tv={0,150000};
    int s=select(fd+1,&rf,NULL,NULL,&tv);
    if(s<=0){ key_parse("\x1b","",out,(int)outsz); rc=0; }
    else {
      char rest[32]; memset(rest,0,sizeof rest);
      ssize_t n=read(fd,rest,16);
      if(n<0) n=0;
      /* gather continued like Python: while len<8 and [digit without ~ */
      while(n>=2 && n<8 && rest[0]=='[' && isdigit((unsigned char)rest[1]) && !(n>0 && rest[n-1]=='~')){
        FD_ZERO(&rf); FD_SET(fd,&rf);
        struct timeval tv2={0,100000};
        if(select(fd+1,&rf,NULL,NULL,&tv2)<=0) break;
        char more[16]; memset(more,0,sizeof more);
        ssize_t m=read(fd,more,8);
        if(m<=0) break;
        if((size_t)n+(size_t)m>=sizeof rest) break;
        memcpy(rest+n,more,(size_t)m);
        n+=m; rest[n]=0;
      }
      rest[n]=0;
      key_parse("\x1b",rest,out,(int)outsz); rc=0;
    }
  }
  tcsetattr(fd,TCSADRAIN,&oldt);
  return rc;
}

static void run_pager(const char *text){
  const char *pg=getenv("PAGER");
  if(!pg||!*pg) pg="less -R";
  /* emulate pydoc.pager: pipe to less with -R equivalent */
  /* Use fmem? Write to temp? Simpler: pipe + execlp less */
  int pipefd[2];
  if(pipe(pipefd)==-1){
    fputs(text,stdout);
    return;
  }
  pid_t pid=fork();
  if(pid==-1){
    close(pipefd[0]); close(pipefd[1]);
    fputs(text,stdout);
    return;
  }
  if(pid==0){
    close(pipefd[1]);
    dup2(pipefd[0],STDIN_FILENO);
    close(pipefd[0]);
    /* parse pg simply: take first token as command */
    /* Use /bin/sh -c "$PAGER" */
    char cmd[512];
    snprintf(cmd,sizeof cmd,"%s",pg);
    execl("/bin/sh","sh","-c",cmd,(char*)NULL);
    _exit(127);
  }
  close(pipefd[0]);
  FILE *w=fdopen(pipefd[1],"w");
  if(w){ fputs(text,w); fclose(w); }
  int st=0; waitpid(pid,&st,0);
}

static void view_file_paused(const char *path, int width, int ansi, int use_pager){
  FILE *f=fopen(path,"rb");
  if(!f){ fprintf(stderr,"md: %s: %s\n",path,strerror(errno)); return; }
  buf_t content; buf_init(&content);
  char buf[8192]; size_t n;
  while((n=fread(buf,1,sizeof buf,f))>0) buf_appendn(&content,buf,n);
  fclose(f);
  if(!content.data || !content.data[0] || strlen(content.data)==0){
    /* empty check: all whitespace? Python checks text.strip() */
    char *p=content.data?content.data:"";
    int allws=1;
    for(;*p;p++) if(!isspace((unsigned char)*p)){ allws=0; break; }
    if(allws){ fprintf(stderr,"md: empty file: %s\n",path); buf_free(&content); return; }
  }
  {
    int tw=0, th=0; term_size(&tw,&th);
    int rw = width ? width : tw;
    char *rendered=render_text(content.data?content.data:"", rw, ansi);
    buf_t disp; buf_init(&disp);
    if(ansi){
      buf_append(&disp,path); buf_appendc(&disp,'\n');
      int rl=(int)strlen(path) < rw ? (int)strlen(path) : rw;
      for(int i=0;i<rl;i++) buf_append(&disp,"─");
      buf_appendc(&disp,'\n');
    }
    buf_append(&disp,rendered); free(rendered);
    int lines=0;
    if(disp.data) for(char *p=disp.data; *p; p++) if(*p=='\n') lines++;
    if(ansi && use_pager && lines > th-2){
      char *s=buf_steal(&disp);
      run_pager(s); free(s); buf_free(&content); return;
    }
    fputs("\x1b[2J\x1b[H",stdout);
    fputs(disp.data?disp.data:"",stdout);
    buf_free(&disp);
    const char *hint="— Press q or Enter to return —";
    fputs("\n",stdout);
    if(ansi) fprintf(stdout,"%s%s%s\n",ANSI_DIM,hint,ANSI_RESET);
    else fprintf(stdout,"%s\n",hint);
    fflush(stdout);
    char key[16];
    if(isatty(STDIN_FILENO)){
      if(read_menu_key_raw(key,sizeof key)!=0){
        char line[128];
        if(!fgets(line,sizeof line,stdin)){ }
      }
    } else {
      char line[128];
      if(!fgets(line,sizeof line,stdin)){ }
    }
    buf_free(&content);
  }
}

int browse_directory_cmd(const char *dir, int width, int ansi, int use_pager){
  DIR *d=opendir(dir);
  if(!d){
    fprintf(stderr,"md: cannot list %s: %s\n",dir,strerror(errno));
    return 1;
  }
  entry_t *ent=NULL; int n=0, cap=0;
  struct dirent *de;
  while((de=readdir(d))!=NULL){
    if(!strcmp(de->d_name,".")||!strcmp(de->d_name,"..")) continue;
    if(!has_md_ext(de->d_name)) continue;
    char full[1024];
    snprintf(full,sizeof full,"%s/%s",dir,de->d_name);
    struct stat st;
    if(stat(full,&st)==-1) continue;
    if(!S_ISREG(st.st_mode)) continue;
    if(n>=cap){ int nc=cap?cap*2:16; ent=realloc(ent,(size_t)nc*sizeof(entry_t)); if(!ent) abort(); cap=nc; }
    ent[n].path=xstrdup(full);
    ent[n].name=xstrdup(de->d_name);
    ent[n].title=read_file_title(full);
    n++;
  }
  closedir(d);
  if(n==0){
    fprintf(stderr,"md: no markdown files in %s\n",dir);
    free(ent);
    return 1;
  }
  qsort(ent,(size_t)n,sizeof(entry_t),cmp_entry);
  if(!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)){
    for(int i=0;i<n;i++) fprintf(stdout,"%s — %s\n",ent[i].title,ent[i].name);
    for(int i=0;i<n;i++){ free(ent[i].path); free(ent[i].name); free(ent[i].title); }
    free(ent);
    return 0;
  }
  /* interactive */
  int sel=0, top=0;
  fputs("\x1b[?25l",stdout); fflush(stdout);
  for(;;){
    int cols=0, lns=0; term_size(&cols,&lns);
    int rw = width ? width : cols;
    int visible = lns-6; if(visible<1) visible=1;
    top=menu_adjust(sel,top,visible);
    char *menu=render_menu(dir,ent,n,sel,top,visible,rw,ansi);
    fputs("\x1b[2J\x1b[H",stdout);
    fputs(menu,stdout); free(menu);
    fputs("\n",stdout); fflush(stdout);
    char key[16];
    if(read_menu_key_raw(key,sizeof key)!=0) break;
    if(!strcmp(key,"up")) sel=(sel-1+n)%n;
    else if(!strcmp(key,"down")) sel=(sel+1)%n;
    else if(!strcmp(key,"pageup")){ sel-=visible; if(sel<0) sel=0; }
    else if(!strcmp(key,"pagedown")){ sel+=visible; if(sel>=n) sel=n-1; }
    else if(!strcmp(key,"home")) sel=0;
    else if(!strcmp(key,"end")) sel=n-1;
    else if(!strcmp(key,"enter")){
      fputs("\x1b[?25h",stdout); fflush(stdout);
      view_file_paused(ent[sel].path,width,ansi,use_pager);
      fputs("\x1b[?25l",stdout); fflush(stdout);
    }
    else if(!strcmp(key,"quit")) break;
  }
  fputs("\x1b[?25h",stdout); fflush(stdout);
  for(int i=0;i<n;i++){ free(ent[i].path); free(ent[i].name); free(ent[i].title); }
  free(ent);
  return 0;
}
