#include "buf.h"
#include "browser.h"
#include "render.h"
#include "util.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static void usage(FILE *out){
  fputs("md - pretty terminal markdown viewer: tables, syntax highlighting, pager, directory browser.\n", out);
  fputs("\n", out);
  fputs("examples:\n", out);
  fputs("  md README.md\n", out);
  fputs("  md .                          # browse directory\n", out);
  fputs("  cat file.md | md\n", out);
  fputs("  md --plain README.md | pandoc -s -f markdown -t html -o README.html\n", out);
  fputs("\n", out);
  fputs("usage:\n", out);
  fputs("  md [OPTIONS] [FILE]\n", out);
  fputs("\n", out);
  fputs("arguments:\n", out);
  fputs("  FILE                  markdown file, directory, or -/omitted for stdin\n", out);
  fputs("\n", out);
  fputs("options:\n", out);
  fputs("  --plain               plain text, no ANSI\n", out);
  fputs("  --width N             wrap width (0 = auto)\n", out);
  fputs("  --no-pager            never page output\n", out);
  fputs("  -h, --help            show this help\n", out);
}

static int is_dir(const char *p){
  struct stat st;
  if(stat(p,&st)==-1) return 0;
  return S_ISDIR(st.st_mode);
}

static char *read_stdin_all(size_t *out_len){
  buf_t b; buf_init(&b);
  char buf[8192]; size_t n;
  size_t total=0;
  while((n=fread(buf,1,sizeof buf,stdin))>0){ buf_appendn(&b,buf,n); total+=n; }
  if(out_len) *out_len=total;
  return buf_steal(&b);
}

static char *read_file_all(const char *path){
  FILE *f=fopen(path,"rb");
  if(!f) return NULL;
  buf_t b; buf_init(&b);
  char buf[8192]; size_t n;
  while((n=fread(buf,1,sizeof buf,f))>0) buf_appendn(&b,buf,n);
  fclose(f);
  return buf_steal(&b);
}

static void run_pager_text(const char *text){
  const char *pg=getenv("PAGER");
  if(!pg||!*pg) pg="less -R";
  int pipefd[2];
  if(pipe(pipefd)==-1){ fputs(text,stdout); return; }
  pid_t pid=fork();
  if(pid==-1){ close(pipefd[0]); close(pipefd[1]); fputs(text,stdout); return; }
  if(pid==0){
    close(pipefd[1]); dup2(pipefd[0],STDIN_FILENO); close(pipefd[0]);
    execl("/bin/sh","sh","-c",pg,(char*)NULL); _exit(127);
  }
  close(pipefd[0]);
  FILE *w=fdopen(pipefd[1],"w");
  if(w){ fputs(text,w); fclose(w); }
  int st=0; waitpid(pid,&st,0);
}

int main(int argc, char *argv[]){
  const char *file=NULL;
  int plain=0, no_pager=0, width=0;
  for(int i=1;i<argc;i++){
    const char *a=argv[i];
    if(!strcmp(a,"--plain")) plain=1;
    else if(!strcmp(a,"--no-pager")) no_pager=1;
    else if(!strcmp(a,"--width")){
      if(i+1>=argc){ fprintf(stderr,"md: --width requires a value\n"); return 2; }
      width=atoi(argv[++i]);
    } else if(strncmp(a,"--width=",8)==0){ width=atoi(a+8); }
    else if(!strcmp(a,"-h")||!strcmp(a,"--help")){ usage(stdout); return 0; }
    else if(a[0]=='-' && a[1]=='-' && a[2]){
      fprintf(stderr,"md: unknown option: %s\ntry `md --help` for usage\n",a);
      return 2;
    } else if(a[0]=='-' && a[1] && a[1]!='-'){
      /* unknown short */
      fprintf(stderr,"md: unknown option: %s\ntry `md --help` for usage\n",a);
      return 2;
    } else {
      if(file){ fprintf(stderr,"md: too many arguments\n"); return 2; }
      file=a;
    }
  }
  if(!file && isatty(STDIN_FILENO)){
    fprintf(stderr,"md: no input: pass a markdown file or directory, or pipe one on stdin\n");
    fprintf(stderr,"try `md --help` for usage\n");
    return 2;
  }
  if(file && is_dir(file)){
    int cols=0, lns=0; term_size(&cols,&lns);
    int w = width ? width : cols;
    int ansi = isatty(STDOUT_FILENO) && !plain;
    return browse_directory_cmd(file,w,ansi,!no_pager);
  }
  char *label=NULL, *text=NULL;
  int label_steal=0;
  if(!file || !strcmp(file,"-")){
    label=(char*)"<stdin>";
    text=read_stdin_all(NULL);
  } else {
    struct stat st;
    if(stat(file,&st)==-1){
      fprintf(stderr,"md: no such file: %s\n",file);
      return 1;
    }
    if(!S_ISREG(st.st_mode)){
      fprintf(stderr,"md: not a file: %s\n",file);
      return 1;
    }
    label=(char*)file;
    text=read_file_all(file);
    if(!text){
      fprintf(stderr,"md: cannot read %s: %s\n",file,strerror(errno));
      return 1;
    }
  }
  (void)label_steal;
  /* empty? */
  if(text){
    int allws=1;
    for(char *p=text; *p; p++) if(!isspace((unsigned char)*p)){ allws=0; break; }
    if(allws){ fprintf(stderr,"md: empty file: %s\n",label); free(text); return 1; }
  } else {
    fprintf(stderr,"md: empty file: %s\n",label);
    return 1;
  }
  int cols=0, lns=0; term_size(&cols,&lns);
  int w = width ? width : cols;
  int ansi = isatty(STDOUT_FILENO) && !plain;
  char *rendered=render_text(text,w,ansi);
  free(text);
  if(ansi && !no_pager){
    buf_t b; buf_init(&b);
    buf_append(&b,label); buf_appendc(&b,'\n');
    int rl=(int)strlen(label) < w ? (int)strlen(label) : w;
    for(int i=0;i<rl;i++) buf_append(&b,"─");
    buf_appendc(&b,'\n');
    buf_append(&b,rendered);
    free(rendered);
    char *disp=buf_steal(&b);
    int lines=0; for(char *p=disp; *p; p++) if(*p=='\n') lines++;
    if(lines > lns-2){
      run_pager_text(disp);
      free(disp);
      return 0;
    }
    fputs(disp,stdout);
    free(disp);
    return 0;
  }
  fputs(rendered,stdout);
  free(rendered);
  return 0;
}
