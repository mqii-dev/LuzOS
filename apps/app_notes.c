#define _POSIX_C_SOURCE 200809L
#include "app_notes.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int cmp_str(const void*a,const void*b){return strcmp((const char*)a,(const char*)b);}
static void path_of(const Notes*nt,const char*name,char*out,size_t n){
  snprintf(out,n,"%.400s/%.100s",nt->dir,name);
}
void notes_refresh(Notes*nt){
  nt->n=0;
  DIR*d=opendir(nt->dir); if(!d)return;
  struct dirent*e;
  while((e=readdir(d))&&nt->n<NOTES_MAX){
    size_t l=strlen(e->d_name);
    if(l>4&&!strcmp(e->d_name+l-4,".txt"))
      snprintf(nt->names[nt->n++],128,"%.120s",e->d_name);
  }
  closedir(d);
  qsort(nt->names,nt->n,128,cmp_str);
  if(nt->sel>=nt->n)nt->sel=nt->n?nt->n-1:0;
}
void notes_init(Notes*nt,const char*dir){
  memset(nt,0,sizeof*nt);
  if(dir&&*dir)snprintf(nt->dir,sizeof nt->dir,"%s",dir);
  else{
    const char*home=getenv("LUZ_HOME");
    if(home)snprintf(nt->dir,sizeof nt->dir,"%s/notas",home);
    else snprintf(nt->dir,sizeof nt->dir,"notas");
  }
  mkdir(nt->dir,0755);
  luz_kb_init(&nt->kb);
  notes_refresh(nt);
  snprintf(nt->status,sizeof nt->status,"%d nota(s) em %s",nt->n,nt->dir);
}
int notes_create(Notes*nt){
  for(int i=1;i<1000;i++){
    char name[64];snprintf(name,sizeof name,"nota-%03d.txt",i);
    char p[640];path_of(nt,name,p,sizeof p);
    FILE*f=fopen(p,"wx");
    if(f){fclose(f);
      notes_refresh(nt);
      for(int j=0;j<nt->n;j++)if(!strcmp(nt->names[j],name))nt->sel=j;
      return notes_open(nt,nt->sel);
    }
  }
  return 0;
}
int notes_open(Notes*nt,int idx){
  if(idx<0||idx>=nt->n)return 0;
  char p[640];path_of(nt,nt->names[idx],p,sizeof p);
  FILE*f=fopen(p,"rb"); if(!f)return 0;
  size_t n=fread(nt->text,1,NOTE_TEXT_MAX-1,f); fclose(f);
  nt->text[n]=0; nt->cursor=(int)n;
  snprintf(nt->cur,sizeof nt->cur,"%s",nt->names[idx]);
  nt->editing=1; nt->sel=idx;
  return 1;
}
int notes_save(Notes*nt){
  if(!nt->cur[0])return 0;
  char p[640],tmp[680];
  path_of(nt,nt->cur,p,sizeof p);
  snprintf(tmp,sizeof tmp,"%s.tmp",p);
  FILE*f=fopen(tmp,"wb"); if(!f)return 0;
  fwrite(nt->text,1,strlen(nt->text),f);
  if(fclose(f)!=0)return 0;
  if(rename(tmp,p)!=0){unlink(tmp);return 0;}
  snprintf(nt->status,sizeof nt->status,"Salvo: %s",nt->cur);
  return 1;
}
int notes_delete(Notes*nt,int idx){
  if(idx<0||idx>=nt->n)return 0;
  char p[640];path_of(nt,nt->names[idx],p,sizeof p);
  if(unlink(p)!=0)return 0;
  notes_refresh(nt);
  return 1;
}
static void insert_text(Notes*nt,const char*s){
  size_t len=strlen(nt->text),add=strlen(s);
  if(len+add>=NOTE_TEXT_MAX-1)return;
  memmove(nt->text+nt->cursor+add,nt->text+nt->cursor,len-nt->cursor+1);
  memcpy(nt->text+nt->cursor,s,add);
  nt->cursor+=(int)add;
}
static void backspace(Notes*nt){
  if(nt->cursor<=0)return;
  int start=nt->cursor-1;
  while(start>0&&((unsigned char)nt->text[start]&0xC0)==0x80)start--;
  memmove(nt->text+start,nt->text+nt->cursor,strlen(nt->text)-nt->cursor+1);
  nt->cursor=start;
}
static void title_of(const Notes*nt,int idx,char*out,size_t n){
  char p[640];path_of(nt,nt->names[idx],p,sizeof p);
  FILE*f=fopen(p,"rb");
  if(!f||!fgets(out,(int)n,f)){snprintf(out,n,"(vazia)");if(f)fclose(f);return;}
  fclose(f);
  out[strcspn(out,"\r\n")]=0;
  if(!out[0])snprintf(out,n,"(sem titulo)");
}
#define ROW_Y 330
#define ROW_H 76
#define ROW_VIS 7
void notes_draw(const Notes*nt,const LuzDraw*d){
  luz_header(d,"Notas","LUZOS - SALVA EM ARQUIVO",0xFFDC5Au);
  if(nt->editing==1){
    char buf[200];
    d->text(d->ctx,36,232,luz_fit(buf,sizeof buf,nt->cur,2,420),2,LUZ_MUTED,255,0);
    d->rrect(d->ctx,36,262,LUZ_W-72,352,24,LUZ_PANEL,255);
    /* quebra simples por largura, mostra o fim (cursor no fim na pratica) */
    int maxch=(LUZ_W-120)/(6*3), lines=0;
    const char*p=nt->text;
    char line[64];
    /* conta linhas p/ rolar ate o cursor */
    int total=0;{const char*q=nt->text;int col=0;
      while(*q){if(*q=='\n'||col>=maxch){total++;col=0;if(*q=='\n')q++;}else{q++;col++;}}}
    int skip=total>11?total-11:0, seen=0, col=0, li=0;
    while(*p&&lines<12){
      if(*p=='\n'||col>=maxch){
        line[li]=0;
        if(seen>=skip){d->text(d->ctx,60,286+lines*28,line,3,LUZ_FG,255,0);lines++;}
        seen++;li=0;col=0;if(*p=='\n')p++;continue;
      }
      if(li<60)line[li++]=*p;
      p++;col++;
    }
    line[li]=0;
    if(lines<12)d->text(d->ctx,60,286+lines*28,line[0]?line:"|",3,LUZ_FG,255,0);
    if(!nt->text[0])
      d->text(d->ctx,60,286,"Escreva aqui...",3,LUZ_MUTED,255,0);
    luz_kb_draw(&nt->kb,d);
    return;
  }
  LuzBtn nb={36,ROW_Y-64,220,52,0};
  luz_btn_draw(d,&nb,"+ NOVA",LUZ_GREEN,0x10240Fu,3);
  if(nt->n){
    LuzBtn db={LUZ_W-256,ROW_Y-64,220,52,1};
    luz_btn_draw(d,&db,"APAGAR",LUZ_PANEL2,LUZ_RED,3);
  }
  if(!nt->n)
    luz_text_c(d,LUZ_W/2,470,"NENHUMA NOTA AINDA",3,LUZ_MUTED,255,0);
  for(int vi=0;vi<ROW_VIS;vi++){
    int i=nt->scroll+vi; if(i>=nt->n)break;
    int y=ROW_Y+vi*(ROW_H+10);
    d->rrect(d->ctx,36,y,LUZ_W-72,ROW_H,22,i==nt->sel?LUZ_PANEL2:LUZ_PANEL,255);
    if(i==nt->sel)d->rect(d->ctx,36,y+10,6,ROW_H-20,0xFFDC5Au,255);
    char title[128],buf[200];
    title_of(nt,i,title,sizeof title);
    d->text(d->ctx,64,y+14,luz_fit(buf,sizeof buf,title,3,LUZ_W-160),3,LUZ_FG,255,1);
    d->text(d->ctx,64,y+48,nt->names[i],2,LUZ_MUTED,255,0);
  }
  char buf[200];
  d->text(d->ctx,36,LUZ_H-84,luz_fit(buf,sizeof buf,nt->status,2,LUZ_W-72),2,LUZ_MUTED,255,0);
  if(nt->editing==2){
    d->rect(d->ctx,0,0,LUZ_W,LUZ_H,0x000000,170);
    d->rrect(d->ctx,70,360,LUZ_W-140,250,32,LUZ_PANEL,255);
    luz_text_c(d,LUZ_W/2,396,"APAGAR NOTA?",4,LUZ_FG,255,1);
    char t[128],b2[200];title_of(nt,nt->sel,t,sizeof t);
    luz_text_c(d,LUZ_W/2,452,luz_fit(b2,sizeof b2,t,2,LUZ_W-200),2,LUZ_FG2,255,0);
    LuzBtn cancel={100,512,190,64,0},del={LUZ_W-290,512,190,64,1};
    luz_btn_draw(d,&cancel,"CANCELAR",LUZ_PANEL2,LUZ_FG,3);
    luz_btn_draw(d,&del,"APAGAR",LUZ_RED,LUZ_FG,3);
  }
}
void notes_key(Notes*nt,int key){
  if(nt->editing==2){
    if(key==LUZ_KEY_ENTER||key=='s'||key=='S'){notes_delete(nt,nt->sel);nt->editing=0;}
    else if(key==LUZ_KEY_ESC||key=='n'||key=='N')nt->editing=0;
    return;
  }
  if(nt->editing==1){
    if(key==LUZ_KEY_ESC){notes_save(nt);nt->editing=0;notes_refresh(nt);}
    else if(key==LUZ_KEY_BACKSPACE)backspace(nt);
    else if(key==LUZ_KEY_ENTER||key=='\n')insert_text(nt,"\n");
    else if(key>=32&&key<127){char s[2]={(char)key,0};insert_text(nt,s);}
    return;
  }
  if(key==LUZ_KEY_DOWN&&nt->sel<nt->n-1)nt->sel++;
  else if(key==LUZ_KEY_UP&&nt->sel>0)nt->sel--;
  else if(key==LUZ_KEY_ENTER)notes_open(nt,nt->sel);
  else if(key=='n'||key=='N'||key=='+')notes_create(nt);
  else if(key=='d'||key=='D'){if(nt->n)nt->editing=2;}
  if(nt->sel<nt->scroll)nt->scroll=nt->sel;
  if(nt->sel>=nt->scroll+ROW_VIS)nt->scroll=nt->sel-ROW_VIS+1;
}
void notes_touch(Notes*nt,int x,int y,int phase,long now_ms){
  (void)now_ms;
  if(phase!=LUZ_TOUCH_DOWN)return;
  if(nt->editing==2){
    LuzBtn cancel={100,512,190,64,0},del={LUZ_W-290,512,190,64,1};
    if(luz_btn_hit(&del,x,y)){notes_delete(nt,nt->sel);nt->editing=0;}
    else if(luz_btn_hit(&cancel,x,y))nt->editing=0;
    return;
  }
  if(nt->editing==1){
    if(y>=LUZ_KB_Y-12){
      char out[8];int a=luz_kb_touch(&nt->kb,x,y,out);
      if(a==LUZ_KB_CHAR)insert_text(nt,out);
      else if(a==LUZ_KB_SPACE)insert_text(nt," ");
      else if(a==LUZ_KB_BACKSPACE)backspace(nt);
      else if(a==LUZ_KB_ENTER){notes_save(nt);nt->editing=0;notes_refresh(nt);}
    }
    return;
  }
  LuzBtn nb={36,ROW_Y-64,220,52,0},db={LUZ_W-256,ROW_Y-64,220,52,1};
  if(luz_btn_hit(&nb,x,y)){notes_create(nt);return;}
  if(nt->n&&luz_btn_hit(&db,x,y)){nt->editing=2;return;}
  for(int vi=0;vi<ROW_VIS;vi++){
    int i=nt->scroll+vi;if(i>=nt->n)break;
    int ry=ROW_Y+vi*(ROW_H+10);
    if(y>=ry&&y<ry+ROW_H&&x>=36&&x<LUZ_W-36){nt->sel=i;notes_open(nt,i);return;}
  }
}
