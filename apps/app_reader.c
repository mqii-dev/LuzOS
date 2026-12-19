#define _POSIX_C_SOURCE 200809L
#include "app_reader.h"
#include "luz_zip.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define TEXT_CAP (2*1024*1024)
#define PAGE_TOP 300
#define PAGE_BOTTOM 860

void reader_init(Reader*r){memset(r,0,sizeof*r);r->scale=3;
  snprintf(r->status,sizeof r->status,"Abra um .txt ou .epub em Arquivos");}
void reader_free(Reader*r){free(r->text);free(r->line_off);
  r->text=NULL;r->line_off=NULL;r->n_lines=r->cap_lines=0;}
int reader_progress_pct(const Reader*r){
  if(!r->n_lines)return 0;
  int end=r->page+r->lines_per_page;
  if(end>r->n_lines)end=r->n_lines;
  return end*100/r->n_lines;
}
static int chars_per_line(int scale){return (LUZ_W-72)/(6*scale);}
static void rewrap(Reader*r){
  r->n_lines=0;
  int maxch=chars_per_line(r->scale);
  r->lines_per_page=(PAGE_BOTTOM-PAGE_TOP)/(9*r->scale+8);
  long i=0;
  while(i<r->text_len){
    if(r->n_lines>=r->cap_lines){
      r->cap_lines=r->cap_lines?r->cap_lines*2:1024;
      r->line_off=realloc(r->line_off,sizeof(long)*r->cap_lines);
    }
    r->line_off[r->n_lines++]=i;
    int col=0; long last_space=-1;
    while(i<r->text_len&&col<maxch){
      unsigned char ch=(unsigned char)r->text[i];
      if(ch=='\n'){i++;goto next_line;}
      if(ch==' ')last_space=i;
      if((ch&0xC0)!=0x80)col++;
      i++;
    }
    if(i<r->text_len&&r->text[i]!='\n'&&last_space>r->line_off[r->n_lines-1])
      i=last_space+1;
    next_line:;
  }
  if(r->page>=r->n_lines)r->page=r->n_lines>r->lines_per_page?
    r->n_lines-r->lines_per_page:0;
  if(r->page<0)r->page=0;
}
static void pos_path(const Reader*r,char*out,size_t n){
  const char*slash=strrchr(r->path,'/');
  if(slash)snprintf(out,n,"%.*s/.%s.luzpos",(int)(slash-r->path),r->path,slash+1);
  else snprintf(out,n,".%s.luzpos",r->path);
}
static void save_pos(const Reader*r){
  char p[700];pos_path(r,p,sizeof p);
  FILE*f=fopen(p,"w");if(!f)return;
  long off=r->n_lines?r->line_off[r->page]:0;
  fprintf(f,"%ld %d\n",off,r->scale);fclose(f);
}
static void load_pos(Reader*r){
  char p[700];pos_path(r,p,sizeof p);
  FILE*f=fopen(p,"r");if(!f)return;
  long off=0;int sc=3;
  if(fscanf(f,"%ld %d",&off,&sc)==2){
    r->scale=luz_clamp(sc,2,4);
    rewrap(r);
    int best=0;
    for(int i=0;i<r->n_lines;i++)if(r->line_off[i]<=off)best=i;
    r->page=best;
  }
  fclose(f);
}

/* ---- EPUB ---- */
static char*attr_val(const char*tag,const char*attr,char*out,size_t n){
  char pat[32];snprintf(pat,sizeof pat,"%s=\"",attr);
  const char*p=strstr(tag,pat);
  if(!p){snprintf(pat,sizeof pat,"%s='",attr);p=strstr(tag,pat);if(!p)return NULL;}
  p+=strlen(pat);
  const char*e=strchr(p,pat[strlen(pat)-1]);
  if(!e)return NULL;
  size_t len=(size_t)(e-p);if(len>=n)len=n-1;
  memcpy(out,p,len);out[len]=0;return out;
}
static void xml_unescape(char*s){
  char*r=s,*w=s;
  while(*r){
    if(*r=='&'){
      if(!strncmp(r,"&amp;",5)){*w++='&';r+=5;continue;}
      if(!strncmp(r,"&lt;",4)){*w++='<';r+=4;continue;}
      if(!strncmp(r,"&gt;",4)){*w++='>';r+=4;continue;}
      if(!strncmp(r,"&quot;",6)){*w++='"';r+=6;continue;}
      if(!strncmp(r,"&apos;",6)){*w++='\'';r+=6;continue;}
      if(!strncmp(r,"&nbsp;",6)){*w++=' ';r+=6;continue;}
      if(r[1]=='#'){
        long cp=strtol(r+2,NULL,10);
        const char*semi=strchr(r,';');
        if(semi&&cp>0&&cp<0x110000){
          if(cp<0x80)*w++=(char)cp;
          else if(cp<0x800){*w++=(char)(0xC0|(cp>>6));*w++=(char)(0x80|(cp&63));}
          else{*w++=(char)(0xE0|(cp>>12));*w++=(char)(0x80|((cp>>6)&63));
               *w++=(char)(0x80|(cp&63));}
          r=(char*)semi+1;continue;
        }
      }
    }
    *w++=*r++;
  }
  *w=0;
}
/* XHTML -> texto: blocos viram paragrafo, tags somem, espacos colapsam. */
static long xhtml_to_text(const char*in,char*out,long cap,long used){
  long o=used; int in_tag=0, last_space=1;
  char tag[64]; int ti=0;
  for(const char*p=in;*p&&o<cap-4;p++){
    if(in_tag){
      if(*p=='>'){
        in_tag=0;tag[ti]=0;
        char name[32]={0};int ni=0;
        const char*t=tag; if(*t=='/')t++;
        while(*t&&!isspace((unsigned char)*t)&&*t!='/'&&ni<31)
          name[ni++]=tolower((unsigned char)*t++);
        if(!strcmp(name,"p")||!strcmp(name,"div")||!strcmp(name,"br")||
           !strcmp(name,"h1")||!strcmp(name,"h2")||!strcmp(name,"h3")||
           !strcmp(name,"li")||!strcmp(name,"tr")){
          if(o>used&&out[o-1]!='\n'){out[o++]='\n';out[o++]='\n';}
          last_space=1;
        }
      }else if(ti<63)tag[ti++]=*p;
      continue;
    }
    if(*p=='<'){in_tag=1;ti=0;continue;}
    if(isspace((unsigned char)*p)){
      if(!last_space){out[o++]=' ';last_space=1;}
      continue;
    }
    out[o++]=*p;last_space=0;
  }
  if(o>used&&out[o-1]!='\n'){out[o++]='\n';out[o++]='\n';}
  out[o]=0;
  return o;
}
char*reader_epub_extract(const unsigned char*zip,long zip_len,
                         char*title,size_t title_n,long*out_len){
  size_t clen=0;
  unsigned char*cont=luz_zip_extract(zip,zip_len,"META-INF/container.xml",&clen);
  if(!cont)return NULL;
  char*conts=malloc(clen+1);memcpy(conts,cont,clen);conts[clen]=0;free(cont);
  char opf_path[512];
  if(!attr_val(conts,"full-path",opf_path,sizeof opf_path)){free(conts);return NULL;}
  free(conts);
  size_t olen=0;
  unsigned char*opf=luz_zip_extract(zip,zip_len,opf_path,&olen);
  if(!opf)return NULL;
  char*opfs=malloc(olen+1);memcpy(opfs,opf,olen);opfs[olen]=0;free(opf);
  if(title&&title_n){
    title[0]=0;
    const char*t=strstr(opfs,"<dc:title");
    if(t){t=strchr(t,'>');if(t){const char*e=strstr(t,"</dc:title");
      if(e){size_t len=(size_t)(e-t-1);if(len>=title_n)len=title_n-1;
        memcpy(title,t+1,len);title[len]=0;xml_unescape(title);}}}
  }
  /* diretorio do OPF p/ hrefs relativos */
  char base[512];snprintf(base,sizeof base,"%s",opf_path);
  char*sl=strrchr(base,'/');if(sl)sl[1]=0;else base[0]=0;
  /* manifest: id -> href */
  typedef struct{char id[96];char href[512];} Item;
  Item items[256];int n_items=0;
  const char*p=opfs;
  while((p=strstr(p,"<item "))&&n_items<256){
    const char*e=strchr(p,'>');if(!e)break;
    char tag[1024];size_t len=(size_t)(e-p);if(len>1023)len=1023;
    memcpy(tag,p,len);tag[len]=0;
    if(attr_val(tag,"id",items[n_items].id,96)&&
       attr_val(tag,"href",items[n_items].href,512)){
      xml_unescape(items[n_items].href);n_items++;
    }
    p=e+1;
  }
  char*text=malloc(TEXT_CAP);long used=0;text[0]=0;
  p=opfs;int chapters=0;
  while((p=strstr(p,"<itemref"))){
    const char*e=strchr(p,'>');if(!e)break;
    char tag[512];size_t len=(size_t)(e-p);if(len>511)len=511;
    memcpy(tag,p,len);tag[len]=0;
    char idref[96];
    if(attr_val(tag,"idref",idref,sizeof idref)){
      for(int i=0;i<n_items;i++)if(!strcmp(items[i].id,idref)){
        char full[1024];
        if(items[i].href[0]=='/')snprintf(full,sizeof full,"%s",items[i].href+1);
        else snprintf(full,sizeof full,"%.400s%.500s",base,items[i].href);
        /* remove fragmento #... */
        char*hash=strchr(full,'#');if(hash)*hash=0;
        size_t xlen=0;
        unsigned char*x=luz_zip_extract(zip,zip_len,full,&xlen);
        if(x){
          char*xs=malloc(xlen+1);memcpy(xs,x,xlen);xs[xlen]=0;free(x);
          /* pula head/style/script grosseiramente */
          char*body=strstr(xs,"<body");
          used=xhtml_to_text(body?body:xs,text,TEXT_CAP,used);
          free(xs);chapters++;
        }
        break;
      }
    }
    p=e+1;
    if(used>=TEXT_CAP-1024)break;
  }
  free(opfs);
  if(!chapters){free(text);return NULL;}
  xml_unescape(text);
  if(out_len)*out_len=(long)strlen(text);
  return text;
}
static unsigned char*read_all(const char*path,long*len){
  FILE*f=fopen(path,"rb");if(!f)return NULL;
  fseek(f,0,SEEK_END);long n=ftell(f);fseek(f,0,SEEK_SET);
  if(n<0||n>64L*1024*1024){fclose(f);return NULL;}
  unsigned char*buf=malloc(n?n:1);
  if(fread(buf,1,n,f)!=(size_t)n){free(buf);fclose(f);return NULL;}
  fclose(f);*len=n;return buf;
}
static int has_ext(const char*p,const char*ext){
  size_t a=strlen(p),b=strlen(ext);
  if(a<=b)return 0;
  const char*s=p+a-b;
  for(size_t i=0;i<b;i++)if(tolower((unsigned char)s[i])!=ext[i])return 0;
  return 1;
}
int reader_open(Reader*r,const char*path){
  long len=0;unsigned char*data=read_all(path,&len);
  if(!data){snprintf(r->status,sizeof r->status,"Nao abriu: %s",path);return 0;}
  reader_free(r);
  snprintf(r->path,sizeof r->path,"%s",path);
  const char*base=strrchr(path,'/');base=base?base+1:path;
  snprintf(r->title,sizeof r->title,"%s",base);
  r->page=0;r->is_epub=has_ext(path,".epub");
  if(r->is_epub){
    char title[128]={0};
    r->text=reader_epub_extract(data,len,title,sizeof title,&r->text_len);
    free(data);
    if(!r->text){snprintf(r->status,sizeof r->status,"EPUB invalido ou sem texto");return 0;}
    if(title[0])snprintf(r->title,sizeof r->title,"%s",title);
  }else{
    if(len>TEXT_CAP)len=TEXT_CAP;
    r->text=malloc(len+1);memcpy(r->text,data,len);r->text[len]=0;
    r->text_len=len;free(data);
    /* normaliza CRLF */
    char*w=r->text;for(char*q=r->text;*q;q++)if(*q!='\r')*w++=*q;
    *w=0;r->text_len=w-r->text;
  }
  rewrap(r);
  load_pos(r);
  snprintf(r->status,sizeof r->status,"%s - %d linhas%s",r->title,r->n_lines,
           r->is_epub?" (EPUB: so texto)":"");
  return 1;
}
static void page_by(Reader*r,int delta){
  r->page+=delta*r->lines_per_page;
  int maxp=r->n_lines>r->lines_per_page?r->n_lines-r->lines_per_page:0;
  r->page=luz_clamp(r->page,0,maxp);
  save_pos(r);
}
void reader_key(Reader*r,int key){
  if(!r->text)return;
  if(key==LUZ_KEY_RIGHT||key==LUZ_KEY_DOWN||key==' ')page_by(r,1);
  else if(key==LUZ_KEY_LEFT||key==LUZ_KEY_UP)page_by(r,-1);
  else if(key=='+'||key==LUZ_KEY_VOLUP){
    if(r->scale<4){long off=r->line_off[r->page];r->scale++;rewrap(r);
      int best=0;for(int i=0;i<r->n_lines;i++)if(r->line_off[i]<=off)best=i;
      r->page=best;save_pos(r);}
  }else if(key=='-'||key==LUZ_KEY_VOLDOWN){
    if(r->scale>2){long off=r->line_off[r->page];r->scale--;rewrap(r);
      int best=0;for(int i=0;i<r->n_lines;i++)if(r->line_off[i]<=off)best=i;
      r->page=best;save_pos(r);}
  }
}
void reader_touch(Reader*r,int x,int y,int phase,long now_ms){
  (void)now_ms;
  if(phase!=LUZ_TOUCH_DOWN||!r->text)return;
  if(y>PAGE_BOTTOM){ /* barra inferior: A- A+ */
    if(x<LUZ_W/2)reader_key(r,'-');else reader_key(r,'+');
  }else if(x>LUZ_W*2/3)page_by(r,1);
  else if(x<LUZ_W/3)page_by(r,-1);
}
void reader_draw(const Reader*r,const LuzDraw*d){
  luz_header(d,"Leitor","LUZOS - TXT E EPUB (TEXTO)",LUZ_BLUE);
  char buf[220];
  d->text(d->ctx,36,238,luz_fit(buf,sizeof buf,r->status,2,LUZ_W-72),2,LUZ_MUTED,255,0);
  d->rrect(d->ctx,20,282,LUZ_W-40,600,24,LUZ_PANEL,255);
  if(!r->text){
    luz_text_c(d,LUZ_W/2,520,"NENHUM LIVRO ABERTO",3,LUZ_MUTED,255,1);
    luz_text_c(d,LUZ_W/2,566,"ABRA PELO APP ARQUIVOS",2,LUZ_MUTED,255,0);
    return;
  }
  int lh=9*r->scale+8;
  for(int i=0;i<r->lines_per_page;i++){
    int li=r->page+i;if(li>=r->n_lines)break;
    long off=r->line_off[li];
    long end=(li+1<r->n_lines)?r->line_off[li+1]:r->text_len;
    char line[128];long len=end-off;
    if(len>120)len=120;
    memcpy(line,r->text+off,len);line[len]=0;
    line[strcspn(line,"\n")]=0;
    if(line[0])d->text(d->ctx,44,PAGE_TOP+i*lh,line,r->scale,LUZ_FG,255,0);
  }
  /* progresso + fonte */
  int pct=reader_progress_pct(r);
  d->rrect(d->ctx,36,896,420,12,6,LUZ_PANEL2,255);
  d->rrect(d->ctx,36,896,420*pct/100,12,6,LUZ_BLUE,255);
  char pb[32];snprintf(pb,sizeof pb,"%d%%  A%d",pct,r->scale);
  d->text(d->ctx,472,892,pb,2,LUZ_FG2,255,1);
  d->text(d->ctx,36,866,"< PAGINA    A- / A+ EMBAIXO    PAGINA >",2,LUZ_MUTED,255,0);
}
