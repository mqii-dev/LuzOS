#define _POSIX_C_SOURCE 200809L
#include "app_recorder.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>

void recorder_init(Recorder*r,const char*dir){
  memset(r,0,sizeof*r);
  if(dir&&*dir)snprintf(r->dir,sizeof r->dir,"%s",dir);
  else{
    const char*h=getenv("LUZ_HOME");
    snprintf(r->dir,sizeof r->dir,"%s/gravacoes",h?h:".");
  }
  DIR*d=opendir(r->dir);
  if(d){
    struct dirent*e;
    while((e=readdir(d))&&r->n<32){
      size_t l=strlen(e->d_name);
      if(l>4&&!strcmp(e->d_name+l-4,".wav"))
        snprintf(r->files[r->n++],128,"%.120s",e->d_name);
    }
    closedir(d);
  }
}
void recorder_draw(const Recorder*r,const LuzDraw*d){
  luz_header(d,"Gravador","LUZOS - VOZ",LUZ_RED);
  d->circle(d->ctx,LUZ_W/2,430,120,LUZ_PANEL,255);
  d->ring(d->ctx,LUZ_W/2,430,120,6,LUZ_MUTED,255);
  /* microfone desenhado, cinza = desabilitado */
  d->rrect(d->ctx,LUZ_W/2-26,350,52,110,26,LUZ_MUTED,255);
  d->ring(d->ctx,LUZ_W/2,440,52,8,LUZ_MUTED,255);
  d->rect(d->ctx,LUZ_W/2-5,492,10,34,LUZ_MUTED,255);
  d->rect(d->ctx,LUZ_W/2-40,526,80,10,LUZ_MUTED,255);
  luz_text_c(d,LUZ_W/2,592,"AGUARDANDO AUDIO",5,LUZ_AMBER,255,1);
  luz_text_c(d,LUZ_W/2,652,"O MICROFONE DEPENDE DO CODEC",2,LUZ_FG2,255,0);
  luz_text_c(d,LUZ_W/2,684,"CS42L59 (I2C/I2S), DRIVER AINDA",2,LUZ_FG2,255,0);
  luz_text_c(d,LUZ_W/2,716,"NAO PROVADO NO APARELHO.",2,LUZ_FG2,255,0);
  luz_text_c(d,LUZ_W/2,756,"NADA E GRAVADO NESTA VERSAO.",2,LUZ_MUTED,255,0);
  LuzBtn rec={LUZ_W/2-110,796,220,68,0};
  luz_btn_draw(d,&rec,"GRAVAR",LUZ_PANEL2,LUZ_MUTED,3);
  d->line(d->ctx,rec.x+16,rec.y+rec.h-12,rec.x+rec.w-16,rec.y+12,6,LUZ_RED,255);
  if(r->tried)
    luz_text_c(d,LUZ_W/2,884,"AINDA NAO: FALTA O DRIVER DE AUDIO",2,LUZ_RED,255,1);
  else if(r->n){
    char buf[96];
    snprintf(buf,sizeof buf,"%d GRAVACAO(OES) NA PASTA",r->n);
    luz_text_c(d,LUZ_W/2,884,buf,2,LUZ_MUTED,255,0);
  }
}
void recorder_key(Recorder*r,int key){
  if(key==LUZ_KEY_ENTER||key==' ')r->tried=1;
}
void recorder_touch(Recorder*r,int x,int y,int phase,long now_ms){
  (void)now_ms;
  if(phase!=LUZ_TOUCH_DOWN)return;
  LuzBtn rec={LUZ_W/2-110,796,220,68,0};
  if(luz_btn_hit(&rec,x,y))r->tried=1;
}
