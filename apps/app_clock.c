#define _POSIX_C_SOURCE 200809L
#include "app_clock.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void clock_init(Clock*c,const char*cfg){
  memset(c,0,sizeof*c);
  c->alarm_h=7;c->alarm_m=0;c->alarm_fired_min=-1;
  c->timer_total_ms=5*60*1000;c->timer_left_ms=c->timer_total_ms;
  if(cfg&&*cfg)snprintf(c->cfg_path,sizeof c->cfg_path,"%s",cfg);
  else{
    const char*h=getenv("LUZ_HOME");
    snprintf(c->cfg_path,sizeof c->cfg_path,"%s/relogio.cfg",h?h:".");
  }
  FILE*f=fopen(c->cfg_path,"r");
  if(f){
    int h,m,on;
    if(fscanf(f,"alarme=%d:%d %d",&h,&m,&on)==3){
      c->alarm_h=luz_clamp(h,0,23);c->alarm_m=luz_clamp(m,0,59);c->alarm_on=!!on;
    }
    fclose(f);
  }
}
void clock_save(const Clock*c){
  char tmp[560];snprintf(tmp,sizeof tmp,"%s.tmp",c->cfg_path);
  FILE*f=fopen(tmp,"w");if(!f)return;
  fprintf(f,"alarme=%02d:%02d %d\n",c->alarm_h,c->alarm_m,c->alarm_on);
  fclose(f);rename(tmp,c->cfg_path);
}
long clock_sw_elapsed(const Clock*c,long now){
  return c->sw_accum_ms+(c->sw_running?now-c->sw_start_ms:0);
}
long clock_timer_left(const Clock*c,long now){
  if(c->timer_running){long l=c->timer_end_ms-now;return l>0?l:0;}
  return c->timer_left_ms;
}
int clock_tick(Clock*c,long now,int wall_sod){
  int redraw=0;
  if(now-c->last_now_ms>=90)redraw=1;
  c->last_now_ms=now;
  if(c->timer_running&&now>=c->timer_end_ms){
    c->timer_running=0;c->timer_left_ms=0;c->timer_done=1;redraw=1;
  }
  if(wall_sod>=0&&c->alarm_on&&!c->alarm_ringing){
    int cur_min=wall_sod/60;
    if(cur_min==c->alarm_h*60+c->alarm_m&&c->alarm_fired_min!=cur_min){
      c->alarm_ringing=1;c->alarm_fired_min=cur_min;redraw=1;
    }
  }
  if(c->alarm_ringing||c->timer_done)redraw=1;
  return redraw;
}
static void fmt_ms(long ms,char*buf,size_t n,int centi){
  long s=ms/1000;
  if(centi)snprintf(buf,n,"%02ld:%02ld.%02ld",s/60,s%60,(ms%1000)/10);
  else if(s>=3600)snprintf(buf,n,"%ld:%02ld:%02ld",s/3600,(s/60)%60,s%60);
  else snprintf(buf,n,"%02ld:%02ld",s/60,s%60);
}
/* botoes por aba: ids 0.. */
static int tab_buttons(const Clock*c,LuzBtn*b,const char**labels){
  int y=700;
  if(c->tab==0){
    b[0]=(LuzBtn){36,y,176,72,0};labels[0]="HORA -";
    b[1]=(LuzBtn){232,y,176,72,1};labels[1]="HORA +";
    b[2]=(LuzBtn){428,y,176,72,2};labels[2]="MIN +";
    b[3]=(LuzBtn){36,y+92,568,72,3};
    labels[3]=c->alarm_ringing?"PARAR":(c->alarm_on?"DESLIGAR ALARME":"LIGAR ALARME");
    return 4;
  }
  if(c->tab==1){
    b[0]=(LuzBtn){36,y,272,80,0};labels[0]=c->sw_running?"PAUSAR":"INICIAR";
    b[1]=(LuzBtn){332,y,272,80,1};labels[1]="VOLTA";
    b[2]=(LuzBtn){36,y+100,568,72,2};labels[2]="ZERAR";
    return 3;
  }
  b[0]=(LuzBtn){36,y,176,72,0};labels[0]="-1 MIN";
  b[1]=(LuzBtn){232,y,176,72,1};labels[1]="+1 MIN";
  b[2]=(LuzBtn){428,y,176,72,2};labels[2]="+5 MIN";
  b[3]=(LuzBtn){36,y+92,568,72,3};
  labels[3]=c->timer_done?"OK":(c->timer_running?"PAUSAR":"INICIAR TIMER");
  return 4;
}
static void press(Clock*c,int id,long now){
  if(c->tab==0){
    if(id==0)c->alarm_h=(c->alarm_h+23)%24;
    else if(id==1)c->alarm_h=(c->alarm_h+1)%24;
    else if(id==2)c->alarm_m=(c->alarm_m+5)%60;
    else if(id==3){
      if(c->alarm_ringing)c->alarm_ringing=0;
      else{c->alarm_on=!c->alarm_on;c->alarm_fired_min=-1;}
      clock_save(c);return;
    }
    clock_save(c);
  }else if(c->tab==1){
    if(id==0){
      if(c->sw_running){c->sw_accum_ms+=now-c->sw_start_ms;c->sw_running=0;}
      else{c->sw_start_ms=now;c->sw_running=1;}
    }else if(id==1){
      if((c->sw_running||c->sw_accum_ms)&&c->n_laps<8)
        c->laps[c->n_laps++]=clock_sw_elapsed(c,now);
    }else{c->sw_running=0;c->sw_accum_ms=0;c->n_laps=0;}
  }else{
    if(id==3){
      if(c->timer_done){c->timer_done=0;c->timer_left_ms=c->timer_total_ms;}
      else if(c->timer_running){
        c->timer_left_ms=clock_timer_left(c,now);c->timer_running=0;
      }else{
        if(c->timer_left_ms<=0)c->timer_left_ms=c->timer_total_ms;
        c->timer_end_ms=now+c->timer_left_ms;c->timer_running=1;
      }
      return;
    }
    long d=id==0?-60000:id==1?60000:300000;
    if(!c->timer_running){
      c->timer_total_ms=luz_clamp((int)(c->timer_total_ms+d),60000,12*3600*1000);
      c->timer_left_ms=c->timer_total_ms;c->timer_done=0;
    }
  }
}
void clock_key(Clock*c,int key){
  long now=c->last_now_ms;
  if(key==LUZ_KEY_LEFT)c->tab=(c->tab+2)%3;
  else if(key==LUZ_KEY_RIGHT)c->tab=(c->tab+1)%3;
  else if(key==LUZ_KEY_UP)press(c,1,now);
  else if(key==LUZ_KEY_DOWN)press(c,0,now);
  else if(key==LUZ_KEY_ENTER)press(c,c->tab==1?0:3,now);
  else if(key==' '&&c->tab==1)press(c,1,now);
}
void clock_touch(Clock*c,int x,int y,int phase,long now){
  if(phase!=LUZ_TOUCH_DOWN)return;
  c->last_now_ms=now;
  const char*tabs[]={"ALARME","CRONOMETRO","TIMER"};
  (void)tabs;
  for(int i=0;i<3;i++){
    LuzBtn tb={36+i*196,240,180,60,i};
    if(luz_btn_hit(&tb,x,y)){c->tab=i;return;}
  }
  LuzBtn b[4];const char*labels[4];
  int n=tab_buttons(c,b,labels);
  for(int i=0;i<n;i++)if(luz_btn_hit(&b[i],x,y)){press(c,b[i].id,now);return;}
}
void clock_draw(const Clock*c,const LuzDraw*d){
  luz_header(d,"Relogio","LUZOS - ALARME, CRONOMETRO, TIMER",LUZ_AMBER);
  const char*tabs[]={"ALARME","CRONOMETRO","TIMER"};
  for(int i=0;i<3;i++){
    LuzBtn tb={36+i*196,240,180,60,i};
    luz_btn_draw(d,&tb,tabs[i],i==c->tab?LUZ_AMBER:LUZ_PANEL,
                 i==c->tab?0x241A08u:LUZ_FG2,2);
  }
  char big[32];
  if(c->tab==0){
    snprintf(big,sizeof big,"%02d:%02d",c->alarm_h,c->alarm_m);
    luz_text_c(d,LUZ_W/2,380,big,16,c->alarm_on?LUZ_FG:LUZ_MUTED,255,1);
    luz_text_c(d,LUZ_W/2,540,c->alarm_ringing?"ACORDA! (SEM SOM AINDA)":
               c->alarm_on?"ALARME LIGADO":"ALARME DESLIGADO",3,
               c->alarm_ringing?LUZ_RED:LUZ_FG2,255,1);
    if(c->alarm_ringing&&(c->last_now_ms/400)%2==0)
      d->ring(d->ctx,LUZ_W/2,470,190,10,LUZ_RED,255);
    luz_text_c(d,LUZ_W/2,590,"SOM DEPENDE DO AUDIO (CS42L59)",2,LUZ_MUTED,255,0);
    luz_text_c(d,LUZ_W/2,624,"AINDA NAO PROVADO NO APARELHO",2,LUZ_MUTED,255,0);
  }else if(c->tab==1){
    fmt_ms(clock_sw_elapsed(c,c->last_now_ms),big,sizeof big,1);
    luz_text_c(d,LUZ_W/2,380,big,11,LUZ_FG,255,1);
    for(int i=0;i<c->n_laps;i++){
      char lb[48],fb[32];fmt_ms(c->laps[i],fb,sizeof fb,1);
      snprintf(lb,sizeof lb,"VOLTA %d   %s",i+1,fb);
      luz_text_c(d,LUZ_W/2,500+i*34,lb,3,LUZ_FG2,255,0);
    }
    if(!c->n_laps)luz_text_c(d,LUZ_W/2,520,"SEM VOLTAS",2,LUZ_MUTED,255,0);
  }else{
    fmt_ms(clock_timer_left(c,c->last_now_ms),big,sizeof big,0);
    luz_text_c(d,LUZ_W/2,380,big,16,c->timer_done?LUZ_RED:LUZ_FG,255,1);
    long total=c->timer_total_ms,left=clock_timer_left(c,c->last_now_ms);
    d->rrect(d->ctx,90,540,460,18,9,LUZ_PANEL2,255);
    if(total>0)d->rrect(d->ctx,90,540,(int)(460*left/total),18,9,LUZ_AMBER,255);
    luz_text_c(d,LUZ_W/2,590,c->timer_done?"TEMPO ESGOTADO! (SEM SOM)":
               c->timer_running?"CONTANDO...":"PRONTO",3,LUZ_FG2,255,1);
  }
  LuzBtn b[4];const char*labels[4];
  int n=tab_buttons(c,b,labels);
  for(int i=0;i<n;i++)
    luz_btn_draw(d,&b[i],labels[i],
                 (i==n-1&&(c->tab!=1))?LUZ_GREEN:LUZ_PANEL,
                 (i==n-1&&(c->tab!=1))?0x10240Fu:LUZ_FG,3);
}
