#define _POSIX_C_SOURCE 200809L
#include "app_music.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sys/wait.h>

/* ---- ID3 + frames MPEG ---- */
static void copy_text(char*dst,size_t n,const unsigned char*src,size_t len,int enc){
  size_t o=0;
  if(enc==1||enc==2){ /* UTF-16 com/sem BOM: pega byte baixo (latim) */
    size_t i=(len>=2&&src[0]==0xFF&&src[1]==0xFE)?2:0;
    int le=!(len>=2&&src[0]==0xFE&&src[1]==0xFF);
    for(;i+1<len&&o<n-1;i+=2){
      unsigned cp=le?(src[i]|(src[i+1]<<8)):(src[i+1]|(src[i]<<8));
      if(!cp)break;
      if(cp<0x80)dst[o++]=(char)cp;
      else if(cp<0x800){if(o+2>=n)break;dst[o++]=(char)(0xC0|(cp>>6));dst[o++]=(char)(0x80|(cp&63));}
      else{if(o+3>=n)break;dst[o++]=(char)(0xE0|(cp>>12));dst[o++]=(char)(0x80|((cp>>6)&63));dst[o++]=(char)(0x80|(cp&63));}
    }
  }else{
    for(size_t i=0;i<len&&src[i]&&o<n-1;i++)dst[o++]=(char)src[i];
  }
  while(o>0&&dst[o-1]==' ')o--;
  dst[o]=0;
}
static const int br_v1_l3[]={0,32,40,48,56,64,80,96,112,128,160,192,224,256,320,0};
static const int br_v2_l3[]={0,8,16,24,32,40,48,56,64,80,96,112,128,144,160,0};
static const int sr_tab[4][3]={{11025,12000,8000},{0,0,0},{22050,24000,16000},{44100,48000,32000}};
int music_probe_file(const char*path,Track*out){
  memset(out,0,sizeof*out);
  snprintf(out->path,sizeof out->path,"%s",path);
  const char*base=strrchr(path,'/');base=base?base+1:path;
  snprintf(out->title,sizeof out->title,"%.90s",base);
  char*dot=strrchr(out->title,'.');if(dot)*dot=0;
  FILE*f=fopen(path,"rb");if(!f)return 0;
  fseek(f,0,SEEK_END);long fsize=ftell(f);fseek(f,0,SEEK_SET);
  long audio_start=0;
  unsigned char head[10];
  if(fread(head,1,10,f)==10&&!memcmp(head,"ID3",3)){
    int ver=head[3];
    long tag_size=((long)(head[6]&127)<<21)|((head[7]&127)<<14)|
                  ((head[8]&127)<<7)|(head[9]&127);
    audio_start=10+tag_size;
    long pos=10,end=10+tag_size;
    if(end>fsize)end=fsize;
    while(pos+10<=end){
      fseek(f,pos,SEEK_SET);
      unsigned char fh[10];
      if(fread(fh,1,10,f)!=10)break;
      if(!fh[0])break;
      char id[5]={0};memcpy(id,fh,4);
      long fsz;
      if(ver>=4)fsz=((long)(fh[4]&127)<<21)|((fh[5]&127)<<14)|((fh[6]&127)<<7)|(fh[7]&127);
      else fsz=((long)fh[4]<<24)|((long)fh[5]<<16)|((long)fh[6]<<8)|fh[7];
      if(fsz<=0||pos+10+fsz>end+10)break;
      if(!strcmp(id,"TIT2")||!strcmp(id,"TPE1")||!strcmp(id,"TALB")){
        unsigned char*buf=malloc(fsz);
        if(fread(buf,1,fsz,f)==(size_t)fsz&&fsz>1){
          char*dst=!strcmp(id,"TIT2")?out->title:
                   !strcmp(id,"TPE1")?out->artist:out->album;
          copy_text(dst,96,buf+1,fsz-1,buf[0]);
        }
        free(buf);
      }
      pos+=10+fsz;
    }
  }
  /* ID3v1 como reserva */
  if(fsize>128&&!out->artist[0]){
    unsigned char tag[128];
    fseek(f,fsize-128,SEEK_SET);
    if(fread(tag,1,128,f)==128&&!memcmp(tag,"TAG",3)){
      if(!out->title[0])copy_text(out->title,96,tag+3,30,0);
      copy_text(out->artist,96,tag+33,30,0);
      copy_text(out->album,96,tag+63,30,0);
    }
  }
  /* frames MPEG Layer III: duracao e bitrate */
  fseek(f,audio_start,SEEK_SET);
  long frames=0;int sr=0,br_sum=0;
  unsigned char buf[8192];
  long pos=audio_start;
  /* varredura simples: le cabecalho, pula o frame */
  while(pos+4<fsize){
    fseek(f,pos,SEEK_SET);
    unsigned char h[4];
    if(fread(h,1,4,f)!=4)break;
    if(h[0]!=0xFF||(h[1]&0xE0)!=0xE0){pos++;continue;}
    int version=(h[1]>>3)&3, layer=(h[1]>>1)&3;
    int bri=(h[2]>>4)&15, sri=(h[2]>>2)&3, pad=(h[2]>>1)&1;
    if(version==1||layer!=1||bri==0||bri==15||sri==3){pos++;continue;}
    int br=(version==3?br_v1_l3:br_v2_l3)[bri];
    int srate=sr_tab[version][sri];
    if(!br||!srate){pos++;continue;}
    int frame_len=(version==3?144:72)*br*1000/srate+pad;
    if(frame_len<4){pos++;continue;}
    frames++;sr=srate;br_sum+=br;
    pos+=frame_len;
    (void)buf;
  }
  fclose(f);
  if(!frames)return 0;
  int samples_per_frame=1152; /* Layer III: v1=1152, v2/v2.5=576 */
  /* aproxima pelo samplerate: <32k costuma ser v2 */
  if(sr<32000)samples_per_frame=576;
  out->samplerate=sr;
  out->bitrate_kbps=(int)(br_sum/frames);
  out->duration_s=(int)((double)frames*samples_per_frame/sr+0.5);
  return 1;
}
/* ---- biblioteca ---- */
static int has_mp3(const char*n){
  size_t l=strlen(n);
  return l>4&&(!strcmp(n+l-4,".mp3")||!strcmp(n+l-4,".MP3"));
}
static void scan_dir(Music*m,const char*dir,int depth){
  if(depth>6||m->n>=MUSIC_MAX)return;
  DIR*d=opendir(dir);if(!d)return;
  struct dirent*e;
  while((e=readdir(d))&&m->n<MUSIC_MAX){
    if(e->d_name[0]=='.')continue;
    char p[900];snprintf(p,sizeof p,"%.500s/%.150s",dir,e->d_name);
    struct stat st;
    if(stat(p,&st)!=0)continue;
    if(S_ISDIR(st.st_mode))scan_dir(m,p,depth+1);
    else if(has_mp3(e->d_name)){
      Track t;
      if(music_probe_file(p,&t))m->tracks[m->n++]=t;
    }
  }
  closedir(d);
}
static int cmp_track(const void*a,const void*b){
  const Track*x=a,*y=b;
  int c=strcmp(x->artist,y->artist);
  return c?c:strcmp(x->title,y->title);
}
static const char*find_in_path(const char*name){
  static char found[512];
  const char*path=getenv("PATH");if(!path)return NULL;
  char buf[2048];snprintf(buf,sizeof buf,"%s",path);
  for(char*tok=strtok(buf,":");tok;tok=strtok(NULL,":")){
    snprintf(found,sizeof found,"%s/%s",tok,name);
    if(access(found,X_OK)==0)return found;
  }
  return NULL;
}
void music_init(Music*m,const char*dir){
  memset(m,0,sizeof*m);
  m->cur=-1;m->rng=987654321u;
  if(dir&&*dir)snprintf(m->dir,sizeof m->dir,"%s",dir);
  else{
    const char*h=getenv("LUZ_HOME");
    snprintf(m->dir,sizeof m->dir,"%s/musica",h?h:".");
  }
  const char*eng=find_in_path("mpg123");
  if(!eng)eng=find_in_path("ffmpeg");
  if(eng)snprintf(m->backend,sizeof m->backend,"%s",eng);
  else snprintf(m->backend,sizeof m->backend,"nenhum");
  music_scan(m);
}
int music_scan(Music*m){
  m->n=0;
  scan_dir(m,m->dir,0);
  qsort(m->tracks,m->n,sizeof(Track),cmp_track);
  snprintf(m->status,sizeof m->status,
    m->n?"%d faixa(s) em %s":"Nenhum MP3 em %s",m->n,m->dir);
  if(!m->n)snprintf(m->status,sizeof m->status,"Nenhum MP3 em %s",m->dir);
  return m->n;
}
static unsigned rng_next(unsigned*r){*r=*r*1664525u+1013904223u;return *r>>16;}
static void build_queue(Music*m,int start){
  m->q_len=0;
  for(int i=0;i<m->n;i++)m->queue[m->q_len++]=i;
  if(m->shuffle){
    for(int i=m->q_len-1;i>0;i--){
      int j=rng_next(&m->rng)%(i+1);
      int t=m->queue[i];m->queue[i]=m->queue[j];m->queue[j]=t;
    }
    /* faixa escolhida vai p/ frente */
    for(int i=0;i<m->q_len;i++)if(m->queue[i]==start){
      int t=m->queue[0];m->queue[0]=start;m->queue[i]=t;break;
    }
    m->q_pos=0;
  }else m->q_pos=start;
}
void music_play_index(Music*m,int idx,long now){
  if(idx<0||idx>=m->n)return;
  build_queue(m,idx);
  m->cur=m->queue[m->q_pos];
  m->playing=1;m->started_ms=now;m->paused_accum_ms=0;m->view=1;
  snprintf(m->status,sizeof m->status,
    !strcmp(m->backend,"nenhum")?
    "Sem motor MP3 (mpg123/ffmpeg) e sem audio provado: nao toca ainda":
    "Motor %s; som depende do audio CS42L59 (nao provado)",m->backend);
}
long music_position_ms(const Music*m,long now){
  if(m->cur<0)return 0;
  long pos=now-m->started_ms-m->paused_accum_ms;
  if(!m->playing)pos=m->pause_start_ms-m->started_ms-m->paused_accum_ms;
  return pos<0?0:pos;
}
void music_toggle_pause(Music*m,long now){
  if(m->cur<0)return;
  if(m->playing){m->playing=0;m->pause_start_ms=now;}
  else{m->playing=1;m->paused_accum_ms+=now-m->pause_start_ms;}
}
void music_next(Music*m,long now){
  if(!m->q_len)return;
  if(m->repeat==2&&m->cur>=0){ /* repete a mesma */
    m->started_ms=now;m->paused_accum_ms=0;m->playing=1;return;
  }
  m->q_pos++;
  if(m->q_pos>=m->q_len){
    if(m->repeat==1)m->q_pos=0;
    else{m->q_pos=m->q_len-1;m->playing=0;
      snprintf(m->status,sizeof m->status,"Fim da fila");return;}
  }
  m->cur=m->queue[m->q_pos];
  m->started_ms=now;m->paused_accum_ms=0;m->playing=1;
}
void music_prev(Music*m,long now){
  if(!m->q_len)return;
  if(music_position_ms(m,now)>3000){ /* volta ao inicio da faixa */
    m->started_ms=now;m->paused_accum_ms=0;m->playing=1;return;
  }
  if(m->q_pos>0)m->q_pos--;
  m->cur=m->queue[m->q_pos];
  m->started_ms=now;m->paused_accum_ms=0;m->playing=1;
}
int music_tick(Music*m,long now){
  if(m->cur<0||!m->playing)return 0;
  long dur=(long)m->tracks[m->cur].duration_s*1000;
  if(dur>0&&music_position_ms(m,now)>=dur){music_next(m,now);return 1;}
  return 1; /* progresso anda */
}
long music_decode_probe(const char*path){
  const char*eng=find_in_path("ffmpeg");
  int is_ffmpeg=eng!=NULL;
  if(!eng)eng=find_in_path("mpg123");
  if(!eng)return -1;
  char eng_copy[512];snprintf(eng_copy,sizeof eng_copy,"%s",eng);
  int pipefd[2];
  if(pipe(pipefd)!=0)return -1;
  pid_t pid=fork();
  if(pid==0){
    dup2(pipefd[1],1);
    FILE*devnull=fopen("/dev/null","w");
    if(devnull)dup2(fileno(devnull),2);
    close(pipefd[0]);close(pipefd[1]);
    if(is_ffmpeg)
      execl(eng_copy,eng_copy,"-v","error","-i",path,
            "-f","s16le","-ac","2","-ar","44100","-",(char*)NULL);
    else
      execl(eng_copy,eng_copy,"-q","-s",path,(char*)NULL);
    _exit(127);
  }
  close(pipefd[1]);
  long total=0;char buf[8192];ssize_t r;
  while((r=read(pipefd[0],buf,sizeof buf))>0)total+=r;
  close(pipefd[0]);
  int status=0;waitpid(pid,&status,0);
  if(!WIFEXITED(status)||WEXITSTATUS(status)!=0)return -1;
  return total;
}
/* ---- UI ---- */
#define ROW_Y 300
#define ROW_H 72
#define ROW_VIS 7
static void fmt_time(int s,char*buf,size_t n){
  snprintf(buf,n,"%d:%02d",s/60,s%60);
}
void music_draw(const Music*m,const LuzDraw*d){
  luz_header(d,"Musica","LUZOS - MP3 LOCAL",LUZ_PINK);
  char buf[260];
  if(m->view==1&&m->cur>=0){
    const Track*t=&m->tracks[m->cur];
    d->rrect(d->ctx,120,250,400,340,40,LUZ_PANEL,255);
    d->circle(d->ctx,320,420,120,LUZ_PINK,255);
    d->circle(d->ctx,320,420,44,LUZ_BG,255);
    luz_text_c(d,320,622,luz_fit(buf,sizeof buf,t->title,4,LUZ_W-80),4,LUZ_FG,255,1);
    luz_text_c(d,320,668,luz_fit(buf,sizeof buf,
      t->artist[0]?t->artist:"Artista desconhecido",3,LUZ_W-80),3,LUZ_FG2,255,0);
    long pos=music_position_ms(m,0); /* posicao real vem do tick da UI */
    (void)pos;
    d->rrect(d->ctx,70,716,500,12,6,LUZ_PANEL2,255);
    char tb[64],d1[16],d2[16];
    fmt_time(t->duration_s,d2,sizeof d2);
    snprintf(tb,sizeof tb,"0:00 / %s  %d kbps",d2,t->bitrate_kbps);
    (void)d1;
    luz_text_c(d,320,738,tb,2,LUZ_MUTED,255,0);
    LuzBtn prev={70,782,120,72,0},play={260,782,120,72,1},next={450,782,120,72,2};
    luz_btn_draw(d,&prev,"|<",LUZ_PANEL,LUZ_FG,4);
    luz_btn_draw(d,&play,m->playing?"||":">",LUZ_PINK,LUZ_FG,4);
    luz_btn_draw(d,&next,">|",LUZ_PANEL,LUZ_FG,4);
    char mode[96];
    snprintf(mode,sizeof mode,"FILA %d/%d  %s  %s",m->q_pos+1,m->q_len,
             m->shuffle?"ALEATORIO":"ORDEM",
             m->repeat==2?"REPETE 1":m->repeat==1?"REPETE FILA":"SEM REPETIR");
    luz_text_c(d,320,872,mode,2,LUZ_MUTED,255,0);
    luz_text_c(d,320,900,"SOM: AGUARDANDO AUDIO CS42L59",2,LUZ_AMBER,255,1);
    return;
  }
  d->text(d->ctx,36,240,luz_fit(buf,sizeof buf,m->status,2,LUZ_W-72),2,LUZ_MUTED,255,0);
  if(!m->n){
    luz_text_c(d,LUZ_W/2,500,"BIBLIOTECA VAZIA",4,LUZ_MUTED,255,1);
    luz_text_c(d,LUZ_W/2,556,"PONHA MP3 NA PASTA MUSICA",2,LUZ_MUTED,255,0);
  }
  for(int vi=0;vi<ROW_VIS;vi++){
    int i=m->scroll+vi;if(i>=m->n)break;
    const Track*t=&m->tracks[i];
    int y=ROW_Y+vi*(ROW_H+8);
    d->rrect(d->ctx,36,y,LUZ_W-72,ROW_H,18,
             i==m->cur?LUZ_PANEL2:(i==m->sel?LUZ_PANEL2:LUZ_PANEL),255);
    d->circle(d->ctx,78,y+ROW_H/2,24,i==m->cur?LUZ_PINK:LUZ_PANEL2,255);
    if(i==m->cur&&m->playing)
      luz_text_c(d,78,y+ROW_H/2-10,"||",2,LUZ_FG,255,1);
    d->text(d->ctx,118,y+10,luz_fit(buf,sizeof buf,t->title,3,LUZ_W-250),3,LUZ_FG,255,1);
    char sub[200];
    snprintf(sub,sizeof sub,"%s%s%s",t->artist[0]?t->artist:"?",
             t->album[0]?" - ":"",t->album);
    d->text(d->ctx,118,y+42,luz_fit(buf,sizeof buf,sub,2,LUZ_W-250),2,LUZ_MUTED,255,0);
    char tb[16];fmt_time(t->duration_s,tb,sizeof tb);
    d->text(d->ctx,LUZ_W-64-luz_text_w(tb,2),y+26,tb,2,LUZ_FG2,255,0);
  }
  char foot[160];
  snprintf(foot,sizeof foot,"MOTOR: %s",m->backend);
  d->text(d->ctx,36,LUZ_H-84,luz_fit(buf,sizeof buf,foot,2,LUZ_W-72),2,LUZ_MUTED,255,0);
}
void music_key(Music*m,int key,long now){
  if(m->view==1){
    if(key==LUZ_KEY_LEFT)music_prev(m,now);
    else if(key==LUZ_KEY_RIGHT)music_next(m,now);
    else if(key==' '||key==LUZ_KEY_ENTER)music_toggle_pause(m,now);
    else if(key==LUZ_KEY_ESC)m->view=0;
    else if(key=='s'||key=='S')m->shuffle=!m->shuffle;
    else if(key=='r'||key=='R')m->repeat=(m->repeat+1)%3;
    return;
  }
  if(key==LUZ_KEY_DOWN&&m->sel<m->n-1)m->sel++;
  else if(key==LUZ_KEY_UP&&m->sel>0)m->sel--;
  else if(key==LUZ_KEY_ENTER)music_play_index(m,m->sel,now);
  else if(key=='s'||key=='S')m->shuffle=!m->shuffle;
  else if(key=='r'||key=='R')m->repeat=(m->repeat+1)%3;
  if(m->sel<m->scroll)m->scroll=m->sel;
  if(m->sel>=m->scroll+ROW_VIS)m->scroll=m->sel-ROW_VIS+1;
}
void music_touch(Music*m,int x,int y,int phase,long now){
  if(phase!=LUZ_TOUCH_DOWN)return;
  if(m->view==1){
    LuzBtn prev={70,782,120,72,0},play={260,782,120,72,1},next={450,782,120,72,2};
    if(luz_btn_hit(&prev,x,y))music_prev(m,now);
    else if(luz_btn_hit(&play,x,y))music_toggle_pause(m,now);
    else if(luz_btn_hit(&next,x,y))music_next(m,now);
    else if(y<240)m->view=0;
    return;
  }
  for(int vi=0;vi<ROW_VIS;vi++){
    int i=m->scroll+vi;if(i>=m->n)break;
    int ry=ROW_Y+vi*(ROW_H+8);
    if(y>=ry&&y<ry+ROW_H&&x>=36&&x<LUZ_W-36){
      m->sel=i;music_play_index(m,i,now);return;
    }
  }
}
