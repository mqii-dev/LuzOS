#define _POSIX_C_SOURCE 200809L
#include "app_files.h"
#include "luz_zip.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

static int cmp_entry(const void*a,const void*b){
  const FileEntry*x=a,*y=b;
  if(x->is_dir!=y->is_dir)return y->is_dir-x->is_dir;
  return strcmp(x->name,y->name);
}
static void join_path(const char*dir,const char*name,char*out,size_t n){
  if(!strcmp(dir,"/"))snprintf(out,n,"/%s",name);
  else snprintf(out,n,"%.500s/%.140s",dir,name);
}
void files_refresh(Files*f){
  f->n=0;
  DIR*d=opendir(f->cwd);
  if(!d){snprintf(f->status,sizeof f->status,"Sem acesso: %s",f->cwd);return;}
  struct dirent*e;
  while((e=readdir(d))&&f->n<FILES_MAX){
    if(!strcmp(e->d_name,".")||!strcmp(e->d_name,".."))continue;
    if(e->d_name[0]=='.')continue; /* oculta dotfiles (incl. .luzpos) */
    char p[900];join_path(f->cwd,e->d_name,p,sizeof p);
    struct stat st;
    FileEntry*en=&f->entries[f->n];
    snprintf(en->name,sizeof en->name,"%.150s",e->d_name);
    en->is_dir=(stat(p,&st)==0&&S_ISDIR(st.st_mode));
    en->size=en->is_dir?0:(stat(p,&st)==0?(long)st.st_size:0);
    f->n++;
  }
  closedir(d);
  qsort(f->entries,f->n,sizeof(FileEntry),cmp_entry);
  if(f->sel>=f->n)f->sel=f->n?f->n-1:0;
  if(f->sel<0)f->sel=0;
}
void files_init(Files*f,const char*root){
  memset(f,0,sizeof*f);
  if(root&&*root)snprintf(f->root,sizeof f->root,"%s",root);
  else{
    const char*h=getenv("LUZ_HOME");
    snprintf(f->root,sizeof f->root,"%s",h?h:".");
  }
  snprintf(f->cwd,sizeof f->cwd,"%s",f->root);
  reader_init(&f->reader);
  luz_kb_init(&f->kb);
  files_refresh(f);
  snprintf(f->status,sizeof f->status,"%d itens",f->n);
}
void files_free(Files*f){reader_free(&f->reader);free(f->img);f->img=NULL;}
static int has_ext_ci(const char*p,const char*ext){
  size_t a=strlen(p),b=strlen(ext);
  if(a<=b)return 0;
  const char*s=p+a-b;
  for(size_t i=0;i<b;i++)if(tolower((unsigned char)s[i])!=ext[i])return 0;
  return 1;
}
int files_enter(Files*f,int idx){
  if(idx<0||idx>=f->n)return 0;
  FileEntry*en=&f->entries[idx];
  char p[900];join_path(f->cwd,en->name,p,sizeof p);
  if(en->is_dir){
    snprintf(f->cwd,sizeof f->cwd,"%.630s",p);
    f->sel=0;f->scroll=0;files_refresh(f);
    snprintf(f->status,sizeof f->status,"%d itens",f->n);
    return 1;
  }
  if(has_ext_ci(en->name,".txt")||has_ext_ci(en->name,".md")||
     has_ext_ci(en->name,".epub")||has_ext_ci(en->name,".log")){
    if(reader_open(&f->reader,p)){f->mode=1;return 1;}
    snprintf(f->status,sizeof f->status,"%s",f->reader.status);
    return 0;
  }
  if(has_ext_ci(en->name,".ppm")||has_ext_ci(en->name,".bmp")||
     has_ext_ci(en->name,".png")){
    free(f->img);
    f->img=files_decode_image(p,LUZ_W-72,560,&f->img_w,&f->img_h);
    if(f->img){
      snprintf(f->img_name,sizeof f->img_name,"%s",en->name);
      f->mode=2;return 1;
    }
    snprintf(f->status,sizeof f->status,"Imagem nao suportada: %s",en->name);
    return 0;
  }
  snprintf(f->status,sizeof f->status,"Sem app p/ abrir: %s",en->name);
  return 0;
}
int files_up(Files*f){
  if(!strcmp(f->cwd,f->root))return 0;
  char*sl=strrchr(f->cwd,'/');
  if(!sl||sl==f->cwd)snprintf(f->cwd,sizeof f->cwd,"/");
  else *sl=0;
  if(strlen(f->cwd)<strlen(f->root))snprintf(f->cwd,sizeof f->cwd,"%s",f->root);
  f->sel=0;f->scroll=0;files_refresh(f);
  return 1;
}
int files_delete_sel(Files*f){
  if(f->sel<0||f->sel>=f->n)return 0;
  FileEntry*en=&f->entries[f->sel];
  char p[900];join_path(f->cwd,en->name,p,sizeof p);
  if(!strcmp(p,f->root)||!strcmp(en->name,".."))return 0;
  int ok=en->is_dir?(rmdir(p)==0):(unlink(p)==0);
  snprintf(f->status,sizeof f->status,ok?"Apagado: %s":
           "Nao apagou (pasta cheia?): %s",en->name);
  files_refresh(f);
  return ok;
}
int files_rename_sel(Files*f,const char*new_name){
  if(f->sel<0||f->sel>=f->n||!new_name||!*new_name)return 0;
  if(strchr(new_name,'/'))return 0;
  char from[900],to[900];
  join_path(f->cwd,f->entries[f->sel].name,from,sizeof from);
  join_path(f->cwd,new_name,to,sizeof to);
  struct stat st;
  if(stat(to,&st)==0){snprintf(f->status,sizeof f->status,"Ja existe: %s",new_name);return 0;}
  int ok=rename(from,to)==0;
  snprintf(f->status,sizeof f->status,ok?"Renomeado p/ %s":"Falhou renomear",new_name);
  files_refresh(f);
  for(int i=0;i<f->n;i++)if(!strcmp(f->entries[i].name,new_name))f->sel=i;
  return ok;
}
/* ---- imagem: PPM P6 / BMP 24-32 / PNG 8-bit ---- */
static unsigned char*read_all2(const char*path,long*len){
  FILE*fp=fopen(path,"rb");if(!fp)return NULL;
  fseek(fp,0,SEEK_END);long n=ftell(fp);fseek(fp,0,SEEK_SET);
  if(n<=0||n>32L*1024*1024){fclose(fp);return NULL;}
  unsigned char*buf=malloc(n);
  if(fread(buf,1,n,fp)!=(size_t)n){free(buf);fclose(fp);return NULL;}
  fclose(fp);*len=n;return buf;
}
static uint32_t*scale_down(const uint32_t*src,int sw,int sh,int max_w,int max_h,
                            int*out_w,int*out_h){
  double sc=(double)max_w/sw<(double)max_h/sh?(double)max_w/sw:(double)max_h/sh;
  if(sc>1)sc=1;
  int dw=(int)(sw*sc),dh=(int)(sh*sc);
  if(dw<1)dw=1;if(dh<1)dh=1;
  uint32_t*dst=malloc(sizeof(uint32_t)*dw*dh);
  for(int y=0;y<dh;y++)for(int x=0;x<dw;x++)
    dst[y*dw+x]=src[(int)(y/sc)*sw+(int)(x/sc)];
  *out_w=dw;*out_h=dh;return dst;
}
static uint32_t*decode_ppm(const unsigned char*b,long n,int*sw,int*sh){
  char tok[4][32];long pos=0;int nt=0;
  while(nt<4&&pos<n){
    while(pos<n&&(isspace(b[pos])||b[pos]=='#')){
      if(b[pos]=='#')while(pos<n&&b[pos]!='\n')pos++;else pos++;
    }
    int k=0;while(pos<n&&!isspace(b[pos])&&k<31)tok[nt][k++]=b[pos++];
    tok[nt][k]=0;nt++;
  }
  if(nt<4||strcmp(tok[0],"P6"))return NULL;
  int w=atoi(tok[1]),h=atoi(tok[2]),maxv=atoi(tok[3]);
  if(w<1||h<1||w>4096||h>4096||maxv<1||maxv>255)return NULL;
  pos++;
  if(pos+(long)w*h*3>n)return NULL;
  uint32_t*px=malloc(sizeof(uint32_t)*w*h);
  for(long i=0;i<(long)w*h;i++){
    const unsigned char*p=b+pos+i*3;
    px[i]=((uint32_t)(p[0]*255/maxv)<<16)|((uint32_t)(p[1]*255/maxv)<<8)|(p[2]*255/maxv);
  }
  *sw=w;*sh=h;return px;
}
static uint32_t*decode_bmp(const unsigned char*b,long n,int*sw,int*sh){
  if(n<54||b[0]!='B'||b[1]!='M')return NULL;
  long off=b[10]|(b[11]<<8)|(b[12]<<16)|((long)b[13]<<24);
  int w=b[18]|(b[19]<<8)|(b[20]<<16)|(b[21]<<24);
  int h=b[22]|(b[23]<<8)|(b[24]<<16)|(b[25]<<24);
  int bpp=b[28]|(b[29]<<8);
  if(w<1||w>4096||h==0||h>4096||h<-4096||(bpp!=24&&bpp!=32))return NULL;
  int flip=h>0;if(h<0)h=-h;
  int stride=((w*bpp/8)+3)&~3;
  if(off+(long)stride*h>n)return NULL;
  uint32_t*px=malloc(sizeof(uint32_t)*w*h);
  for(int y=0;y<h;y++){
    int sy=flip?(h-1-y):y;
    const unsigned char*row=b+off+(long)sy*stride;
    for(int x=0;x<w;x++){
      const unsigned char*p=row+x*(bpp/8);
      px[y*w+x]=((uint32_t)p[2]<<16)|((uint32_t)p[1]<<8)|p[0];
    }
  }
  *sw=w;*sh=h;return px;
}
static int paeth(int a,int b,int c){
  int p=a+b-c,pa=abs(p-a),pb=abs(p-b),pc=abs(p-c);
  return pa<=pb&&pa<=pc?a:pb<=pc?b:c;
}
static uint32_t*decode_png(const unsigned char*b,long n,int*sw,int*sh){
  static const unsigned char sig[8]={137,80,78,71,13,10,26,10};
  if(n<8||memcmp(b,sig,8))return NULL;
  long pos=8;int w=0,h=0,depth=0,ctype=-1,interlace=0;
  unsigned char palette[256][3];int n_pal=0;
  unsigned char*idat=NULL;size_t idat_len=0,idat_cap=0;
  while(pos+12<=n){
    unsigned len=((unsigned)b[pos]<<24)|((unsigned)b[pos+1]<<16)|
                 ((unsigned)b[pos+2]<<8)|b[pos+3];
    const unsigned char*type=b+pos+4,*data=b+pos+8;
    if(pos+12+(long)len>n)break;
    if(!memcmp(type,"IHDR",4)&&len>=13){
      w=(data[0]<<24)|(data[1]<<16)|(data[2]<<8)|data[3];
      h=(data[4]<<24)|(data[5]<<16)|(data[6]<<8)|data[7];
      depth=data[8];ctype=data[9];interlace=data[12];
    }else if(!memcmp(type,"PLTE",4)){
      n_pal=len/3;if(n_pal>256)n_pal=256;
      memcpy(palette,data,n_pal*3);
    }else if(!memcmp(type,"IDAT",4)){
      if(idat_len+len>idat_cap){
        idat_cap=(idat_len+len)*2+1024;
        idat=realloc(idat,idat_cap);
      }
      memcpy(idat+idat_len,data,len);idat_len+=len;
    }else if(!memcmp(type,"IEND",4))break;
    pos+=12+len;
  }
  if(w<1||h<1||w>4096||h>4096||interlace||(depth!=8&&depth!=16)||!idat){
    free(idat);return NULL;
  }
  int ch=ctype==0?1:ctype==2?3:ctype==3?1:ctype==4?2:ctype==6?4:0;
  if(!ch){free(idat);return NULL;}
  int bpp=ch*(depth/8);
  size_t raw_cap=(size_t)h*(1+(size_t)w*bpp);
  if(raw_cap>64u*1024*1024){free(idat);return NULL;}
  unsigned char*raw=malloc(raw_cap);
  /* zlib: pula 2 bytes de cabecalho, inflate cru */
  long got=idat_len>2?luz_inflate(idat+2,idat_len-2,raw,raw_cap):-1;
  free(idat);
  if(got!=(long)raw_cap){free(raw);return NULL;}
  uint32_t*px=malloc(sizeof(uint32_t)*w*h);
  unsigned char*prev=calloc((size_t)w*bpp,1);
  for(int y=0;y<h;y++){
    unsigned char*row=raw+(size_t)y*(1+(size_t)w*bpp);
    int filter=row[0];unsigned char*cur=row+1;
    for(int x=0;x<w*bpp;x++){
      int a=x>=bpp?cur[x-bpp]:0,bb=prev[x],c=x>=bpp?prev[x-bpp]:0;
      int v=cur[x];
      switch(filter){
      case 0:break;
      case 1:v+=a;break;
      case 2:v+=bb;break;
      case 3:v+=(a+bb)/2;break;
      case 4:v+=paeth(a,bb,c);break;
      default:free(raw);free(prev);free(px);return NULL;
      }
      cur[x]=(unsigned char)v;
    }
    for(int x=0;x<w;x++){
      const unsigned char*p=cur+(size_t)x*bpp;
      int step=depth/8;
      uint32_t col;
      if(ctype==0)col=((uint32_t)p[0]<<16)|((uint32_t)p[0]<<8)|p[0];
      else if(ctype==3){
        int idx=p[0]<n_pal?p[0]:0;
        col=((uint32_t)palette[idx][0]<<16)|((uint32_t)palette[idx][1]<<8)|palette[idx][2];
      }else if(ctype==4)col=((uint32_t)p[0]<<16)|((uint32_t)p[0]<<8)|p[0];
      else col=((uint32_t)p[0]<<16)|((uint32_t)p[step]<<8)|p[2*step];
      px[y*w+x]=col;
    }
    memcpy(prev,cur,(size_t)w*bpp);
  }
  free(raw);free(prev);
  *sw=w;*sh=h;return px;
}
uint32_t*files_decode_image(const char*path,int max_w,int max_h,int*out_w,int*out_h){
  long n=0;unsigned char*b=read_all2(path,&n);
  if(!b)return NULL;
  int sw=0,sh=0;uint32_t*px=NULL;
  if(has_ext_ci(path,".ppm"))px=decode_ppm(b,n,&sw,&sh);
  else if(has_ext_ci(path,".bmp"))px=decode_bmp(b,n,&sw,&sh);
  else if(has_ext_ci(path,".png"))px=decode_png(b,n,&sw,&sh);
  free(b);
  if(!px)return NULL;
  uint32_t*small=scale_down(px,sw,sh,max_w,max_h,out_w,out_h);
  free(px);
  return small;
}
/* ---- UI ---- */
#define ROW_Y 330
#define ROW_H 68
#define ROW_VIS 7
static void fmt_size(long sz,char*buf,size_t n){
  if(sz<1024)snprintf(buf,n,"%ld B",sz);
  else if(sz<1024*1024)snprintf(buf,n,"%.1f KB",sz/1024.0);
  else snprintf(buf,n,"%.1f MB",sz/1048576.0);
}
void files_draw(const Files*f,const LuzDraw*d){
  if(f->mode==1){reader_draw(&f->reader,d);return;}
  luz_header(d,"Arquivos","LUZOS - PASTAS DE VERDADE",0xFFBE46u);
  char buf[260];
  d->text(d->ctx,36,238,luz_fit(buf,sizeof buf,f->cwd,2,LUZ_W-72),2,LUZ_MUTED,255,0);
  if(f->mode==2){
    d->text(d->ctx,36,268,luz_fit(buf,sizeof buf,f->img_name,3,LUZ_W-72),3,LUZ_FG,255,1);
    int ox=(LUZ_W-f->img_w)/2,oy=320;
    for(int y=0;y<f->img_h;y++)
      for(int x=0;x<f->img_w;x++)
        d->rect(d->ctx,ox+x,oy+y,1,1,f->img[y*f->img_w+x],255);
    luz_text_c(d,LUZ_W/2,oy+f->img_h+24,"ESC VOLTA P/ LISTA",2,LUZ_MUTED,255,0);
    return;
  }
  if(f->mode==4){
    d->text(d->ctx,36,280,"RENOMEAR PARA:",3,LUZ_FG2,255,1);
    d->rrect(d->ctx,36,330,LUZ_W-72,76,20,LUZ_PANEL,255);
    d->text(d->ctx,60,352,luz_fit(buf,sizeof buf,f->rename_buf,3,LUZ_W-140),3,LUZ_FG,255,0);
    luz_kb_draw(&f->kb,d);
    return;
  }
  LuzBtn up={36,ROW_Y-62,150,50,0},ren={200,ROW_Y-62,200,50,1},del={414,ROW_Y-62,190,50,2};
  luz_btn_draw(d,&up,"< VOLTAR",LUZ_PANEL2,LUZ_FG,2);
  luz_btn_draw(d,&ren,"RENOMEAR",LUZ_PANEL2,LUZ_FG,2);
  luz_btn_draw(d,&del,"APAGAR",LUZ_PANEL2,LUZ_RED,2);
  if(!f->n)luz_text_c(d,LUZ_W/2,540,"PASTA VAZIA",3,LUZ_MUTED,255,0);
  for(int vi=0;vi<ROW_VIS;vi++){
    int i=f->scroll+vi;if(i>=f->n)break;
    const FileEntry*en=&f->entries[i];
    int y=ROW_Y+vi*(ROW_H+8);
    d->rrect(d->ctx,36,y,LUZ_W-72,ROW_H,18,i==f->sel?LUZ_PANEL2:LUZ_PANEL,255);
    if(en->is_dir){
      d->rrect(d->ctx,56,y+22,44,30,6,0xFFBE46u,255);
      d->rrect(d->ctx,56,y+14,24,14,5,0xFFBE46u,255);
    }else{
      d->rrect(d->ctx,62,y+12,34,46,6,LUZ_FG2,255);
      d->rect(d->ctx,70,y+26,18,4,LUZ_MUTED,255);
      d->rect(d->ctx,70,y+36,18,4,LUZ_MUTED,255);
    }
    d->text(d->ctx,120,y+12,luz_fit(buf,sizeof buf,en->name,3,LUZ_W-260),3,LUZ_FG,255,1);
    char sz[32];
    if(en->is_dir)snprintf(sz,sizeof sz,"pasta");
    else fmt_size(en->size,sz,sizeof sz);
    d->text(d->ctx,120,y+42,sz,2,LUZ_MUTED,255,0);
    if(en->is_dir)d->text(d->ctx,LUZ_W-84,y+20,">",4,LUZ_MUTED,255,1);
  }
  d->text(d->ctx,36,LUZ_H-84,luz_fit(buf,sizeof buf,f->status,2,LUZ_W-72),2,LUZ_MUTED,255,0);
  if(f->mode==3&&f->n){
    d->rect(d->ctx,0,0,LUZ_W,LUZ_H,0x000000,170);
    d->rrect(d->ctx,60,350,LUZ_W-120,270,32,LUZ_PANEL,255);
    luz_text_c(d,LUZ_W/2,388,"APAGAR DE VERDADE?",4,LUZ_FG,255,1);
    luz_text_c(d,LUZ_W/2,446,luz_fit(buf,sizeof buf,f->entries[f->sel].name,2,LUZ_W-200),2,LUZ_FG2,255,0);
    luz_text_c(d,LUZ_W/2,482,"SEM LIXEIRA NESTA VERSAO",2,LUZ_AMBER,255,0);
    LuzBtn cancel={90,528,200,64,0},delb={LUZ_W-290,528,200,64,1};
    luz_btn_draw(d,&cancel,"CANCELAR",LUZ_PANEL2,LUZ_FG,3);
    luz_btn_draw(d,&delb,"APAGAR",LUZ_RED,LUZ_FG,3);
  }
}
static void fix_scroll(Files*f){
  if(f->sel<f->scroll)f->scroll=f->sel;
  if(f->sel>=f->scroll+ROW_VIS)f->scroll=f->sel-ROW_VIS+1;
}
void files_key(Files*f,int key){
  if(f->mode==1){
    if(key==LUZ_KEY_ESC)f->mode=0;
    else reader_key(&f->reader,key);
    return;
  }
  if(f->mode==2){if(key==LUZ_KEY_ESC)f->mode=0;return;}
  if(f->mode==3){
    if(key==LUZ_KEY_ENTER||key=='s'||key=='S'){files_delete_sel(f);f->mode=0;}
    else if(key==LUZ_KEY_ESC||key=='n'||key=='N')f->mode=0;
    return;
  }
  if(f->mode==4){
    if(key==LUZ_KEY_ESC)f->mode=0;
    else if(key==LUZ_KEY_ENTER||key=='\n'){
      files_rename_sel(f,f->rename_buf);f->mode=0;
    }else if(key==LUZ_KEY_BACKSPACE){
      size_t n=strlen(f->rename_buf);
      if(n){n--;while(n>0&&((unsigned char)f->rename_buf[n]&0xC0)==0x80)n--;
        f->rename_buf[n]=0;}
    }else if(key>=32&&key<127&&strlen(f->rename_buf)<150){
      size_t n=strlen(f->rename_buf);
      f->rename_buf[n]=(char)key;f->rename_buf[n+1]=0;
    }
    return;
  }
  if(key==LUZ_KEY_DOWN&&f->sel<f->n-1)f->sel++;
  else if(key==LUZ_KEY_UP&&f->sel>0)f->sel--;
  else if(key==LUZ_KEY_ENTER||key==LUZ_KEY_RIGHT)files_enter(f,f->sel);
  else if(key==LUZ_KEY_LEFT||key==LUZ_KEY_BACKSPACE)files_up(f);
  else if(key=='d'||key=='D'){if(f->n)f->mode=3;}
  else if(key=='r'||key=='R'){
    if(f->n){snprintf(f->rename_buf,sizeof f->rename_buf,"%s",f->entries[f->sel].name);f->mode=4;}
  }
  fix_scroll(f);
}
void files_touch(Files*f,int x,int y,int phase,long now_ms){
  if(f->mode==1){reader_touch(&f->reader,x,y,phase,now_ms);return;}
  if(phase!=LUZ_TOUCH_DOWN)return;
  if(f->mode==2){f->mode=0;return;}
  if(f->mode==3){
    LuzBtn cancel={90,528,200,64,0},delb={LUZ_W-290,528,200,64,1};
    if(luz_btn_hit(&delb,x,y)){files_delete_sel(f);f->mode=0;}
    else if(luz_btn_hit(&cancel,x,y))f->mode=0;
    return;
  }
  if(f->mode==4){
    if(y>=LUZ_KB_Y-12){
      char out[8];int a=luz_kb_touch(&f->kb,x,y,out);
      if(a==LUZ_KB_CHAR&&strlen(f->rename_buf)+strlen(out)<150)
        strcat(f->rename_buf,out);
      else if(a==LUZ_KB_SPACE)strcat(f->rename_buf," ");
      else if(a==LUZ_KB_BACKSPACE)files_key(f,LUZ_KEY_BACKSPACE);
      else if(a==LUZ_KB_ENTER)files_key(f,LUZ_KEY_ENTER);
    }
    return;
  }
  LuzBtn up={36,ROW_Y-62,150,50,0},ren={200,ROW_Y-62,200,50,1},del={414,ROW_Y-62,190,50,2};
  if(luz_btn_hit(&up,x,y)){files_up(f);return;}
  if(f->n&&luz_btn_hit(&ren,x,y)){files_key(f,'r');return;}
  if(f->n&&luz_btn_hit(&del,x,y)){f->mode=3;return;}
  for(int vi=0;vi<ROW_VIS;vi++){
    int i=f->scroll+vi;if(i>=f->n)break;
    int ry=ROW_Y+vi*(ROW_H+8);
    if(y>=ry&&y<ry+ROW_H&&x>=36&&x<LUZ_W-36){
      if(f->sel==i)files_enter(f,i);
      else f->sel=i;
      return;
    }
  }
}
