/* n81-ui v6 (LuzOS v8.0, frente A): home enxuta com poucos apps
 * essenciais grandes + gaveta de apps com barra de pesquisa
 * (18 apps no total; a grade compacta de 18 icones foi REJEITADA
 * pela mantenedora em 2026-12-19: "diminui a quantidade de icones e
 * cria uma gaveta com barra de pesquisa"), widgets na home (relogio,
 * bateria, musica), modo noturno automatico por horario, tela de
 * bloqueio viva (relogio personalizavel, notificacoes, atalhos),
 * boas-vindas na primeira abertura (Wi-Fi/tema/nome), acessibilidade
 * (fonte maior, contraste alto), captura Power+Volume (PNG/PPM) e
 * lanterna via tela branca em brilho maximo da UI. Sobre a v5;
 * v5 intacta ao lado. Touch/Wi-Fi/brilho real AINDA NAO provados no
 * aparelho (v7.2 nao testada): tudo host-side, dependencias rotuladas.
 * n81-ui v5 (LuzOS): gestos estilo iOS atual (barra, recentes,
 * central de controle, voltar da borda, toque longo) sobre a v4.
 * Touch ainda NAO provado no aparelho; entrada evdev MT + simulacao
 * no host (--touch/--gesture). v4 intacta ao lado.
 * n81-ui v3 (LuzOS): icones escuros proprios, botoes reais
 * (Home/Power/Volume), Ajustes/Sobre, sprites cacheados, dirty-rect,
 * transicoes e --bench; base v2 abaixo.
 * n81-ui v2: interface de TESTE para o Linux no iPod touch 4 (n81ap).
 * v2 (2026-12-13): wallpaper PPM P6 importavel (CLI --wallpaper ou
 * chave "wallpaper" no tema JSON) com paleta dinamica + blur cacheado,
 * troca de tema/wallpaper dentro do app Temas (setas/Enter/W, sem
 * reiniciar) e fonte de traco suavizada desenhada por codigo
 * (anti-aliasing, mesmas metricas 5x7 da fonte pixel anterior).
 * O binario v1 (src/n81_ui.c) continua intacto ao lado deste.
 *
 * Renderer proprio em C, sem dependencias alem da libc: o mesmo codigo
 * gera previas PNG no host (--preview) e desenha em /dev/fb0 no alvo
 * (--fb). Escolha deliberada: 256 MB de RAM, sem GPU utilizavel no
 * inicio e LVGL nao estava disponivel na arvore; um renderer 640x960
 * com blur fraco pre-calculado/cacheado cabe folgado e e auditavel.
 *
 * Entrada: teclado (setas/Enter/Esc) no host e no alvo via stdin/evdev
 * se existir. Touch e TODO: depende do driver multitouch futuro
 * (ver ../drivers-prep/research/touch.md). Nada aqui afirma funcionar
 * no iPod: tela/touch/Wi-Fi/BT ainda nao tem drivers validados.
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <ctype.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <poll.h>
#include <dirent.h>
#ifdef __linux__
#include <linux/fb.h>
#include <linux/input.h>
#endif

#define W 640
#define H 960
typedef uint32_t px; /* 0x00RRGGBB */
#define RGB(r,g,b) ((px)(((r)&255)<<16|((g)&255)<<8|((b)&255)))
static int clampi(int v,int a,int b){return v<a?a:v>b?b:v;}
static px mixc(px a,px b,int t){ /* t 0..255 */
  int r=((a>>16)&255)+((((b>>16)&255)-((a>>16)&255))*t)/255;
  int g=((a>>8)&255)+((((b>>8)&255)-((a>>8)&255))*t)/255;
  int bl=(a&255)+(((b&255)-(a&255))*t)/255;
  return RGB(r,g,bl);
}
static px alpha_over(px dst,px src,int a){return mixc(dst,src,a);}

/* ---------- tema ---------- */
typedef struct{
  char name[64];
  px bg1,bg2,bg3,accent; /* accent=0 => derivar do wallpaper */
  int dark;
  int clock_scale; /* 12..18 */
  char wallpaper[256]; /* v2: caminho PPM opcional (relativo ao tema ou ao cwd) */
} Theme;
static Theme theme={"Aurora",RGB(18,52,86),RGB(64,32,110),RGB(232,120,72),0,1,16,""};
static char theme_path_cur[512]="";
static char themes_dir[512]="themes", wallpapers_dir[512]="wallpapers";
static int wallpaper_pinned=0; /* --wallpaper da CLI vence o do tema */
static char wallpaper_cur_name[128]="gerado pelo tema";
/* v6 acessibilidade: fonte maior amplia escalas <=3 em +1 (text/text_w
 * consistentes); contraste alto endurece fg/fg2/veu. */
static int a11y_large_font=0, a11y_high_contrast=0;
static int font_scale(int scale){return (a11y_large_font&&scale<=3)?scale+1:scale;}
static void make_wallpaper(void);
static int load_wallpaper_ppm(const char*path);
static const char*base_name(const char*path){
  const char*b=strrchr(path,'/'); return b?b+1:path;
}

static int hexval(const char*s,px*out){
  if(!s) return 0; if(*s=='#')s++;
  char *e; long v=strtol(s,&e,16); if(e==s) return 0; *out=(px)(v&0xffffff); return 1;
}
/* Parser JSON minimo e tolerante: procura chaves conhecidas. Nao e um
 * parser JSON geral; temas sao arquivos simples gerados/editados a mao. */
static int json_str(const char*buf,const char*key,char*out,size_t n){
  char pat[80]; snprintf(pat,sizeof pat,"\"%s\"",key);
  const char*p=strstr(buf,pat); if(!p)return 0; p=strchr(p+strlen(pat),':'); if(!p)return 0;
  p=strchr(p,'"'); if(!p)return 0; p++; const char*e=strchr(p,'"'); if(!e)return 0;
  size_t len=(size_t)(e-p); if(len>=n)len=n-1; memcpy(out,p,len); out[len]=0; return 1;
}
static int json_int(const char*buf,const char*key,int*out){
  char pat[80]; snprintf(pat,sizeof pat,"\"%s\"",key);
  const char*p=strstr(buf,pat); if(!p)return 0; p=strchr(p+strlen(pat),':'); if(!p)return 0;
  *out=(int)strtol(p+1,NULL,10); return 1;
}
static int parse_theme_file(const char*path,Theme*out){
  FILE*f=fopen(path,"rb"); if(!f){perror(path);return 0;}
  char buf[8192]; size_t n=fread(buf,1,sizeof buf-1,f); fclose(f); buf[n]=0;
  Theme def={"Aurora",RGB(18,52,86),RGB(64,32,110),RGB(232,120,72),0,1,16,""};
  *out=def;
  char s[256]; px c; int v;
  if(json_str(buf,"name",s,sizeof s)) snprintf(out->name,sizeof out->name,"%.60s",s);
  if(json_str(buf,"bg1",s,sizeof s)&&hexval(s,&c)) out->bg1=c;
  if(json_str(buf,"bg2",s,sizeof s)&&hexval(s,&c)) out->bg2=c;
  if(json_str(buf,"bg3",s,sizeof s)&&hexval(s,&c)) out->bg3=c;
  if(json_str(buf,"accent",s,sizeof s)&&hexval(s,&c)) out->accent=c;
  if(json_int(buf,"dark",&v)) out->dark=!!v;
  if(json_int(buf,"clock_scale",&v)) out->clock_scale=clampi(v,10,18);
  if(json_str(buf,"wallpaper",s,sizeof s)) snprintf(out->wallpaper,sizeof out->wallpaper,"%s",s);
  return 1;
}
static int export_theme(const char*path){
  FILE*f=fopen(path,"w"); if(!f){perror(path);return 0;}
  fprintf(f,"{\n  \"name\": \"%s\",\n  \"bg1\": \"#%06x\",\n  \"bg2\": \"#%06x\",\n  \"bg3\": \"#%06x\",\n  \"accent\": \"#%06x\",\n  \"dark\": %d,\n  \"clock_scale\": %d",
    theme.name,theme.bg1,theme.bg2,theme.bg3,theme.accent,theme.dark,theme.clock_scale);
  if(theme.wallpaper[0])fprintf(f,",\n  \"wallpaper\": \"%s\"",theme.wallpaper);
  fprintf(f,"\n}\n");
  fclose(f); return 1;
}

/* ---------- fonte de traco suavizada, desenhada por codigo ----------
 * v2: cada glifo e um conjunto de polilinhas numa grade 8x12 (x 0..8,
 * y 0..12; y=10/11/12 escritos a/b/c), desenhadas com distancia ao
 * segmento + anti-aliasing e pontas redondas. Dados proprios, escritos
 * a mao para este projeto (nenhuma fonte baixada/embutida). Metricas
 * iguais as da fonte pixel anterior (caixa 5x7*scale, avanco 6*scale),
 * entao nenhum layout muda; so a legibilidade melhora. Maiusculas
 * apenas, como antes (acentos sao dobrados por fold_char). */
static const char *stroke_glyph(char c){
  switch(toupper((unsigned char)c)){
  case 'A':return "0c 40 8c;18 78";
  case 'B':return "00 0c;00 50 72 74 56 06;06 66 88 8a 6c 0c";
  case 'C':return "71 40 12 06 1a 4c 7b 89";
  case 'D':return "00 0c;00 50 73 79 5c 0c";
  case 'E':return "80 00 0c 8c;06 66";
  case 'F':return "80 00 0c;06 66";
  case 'G':return "82 50 12 06 1a 4c 7b 89 87 57";
  case 'H':return "00 0c;80 8c;06 86";
  case 'I':return "10 70;40 4c;1c 7c";
  case 'J':return "80 8a 6c 2c 0a";
  case 'K':return "00 0c;80 16;26 8c";
  case 'L':return "00 0c 8c";
  case 'M':return "0c 00 46 80 8c";
  case 'N':return "0c 00 8c 80";
  case 'O':return "40 71 83 89 7b 4c 1b 09 03 11 40";
  case 'P':return "0c 00 60 83 85 66 06";
  case 'Q':return "40 71 83 89 7b 4c 1b 09 03 11 40;59 8c";
  case 'R':return "0c 00 60 83 85 66 06;46 8c";
  case 'S':return "81 40 12 04 26 66 88 8a 4c 0b";
  case 'T':return "00 80;40 4c";
  case 'U':return "00 09 2c 6c 89 80";
  case 'V':return "00 4c 80";
  case 'W':return "00 2c 46 6c 80";
  case 'X':return "00 8c;80 0c";
  case 'Y':return "00 46 80;46 4c";
  case 'Z':return "00 80 0c 8c";
  case '0':return "40 71 83 89 7b 4c 1b 09 03 11 40;1a 72";
  case '1':return "23 40 4c;1c 7c";
  case '2':return "12 40 71 83 86 0c 8c";
  case '3':return "12 50 72 64 46;46 76 88 8a 5c 1b";
  case '4':return "60 06 86;60 6c";
  case '5':return "80 00 06 66 88 8a 5c 0b";
  case '6':return "73 41 12 06 1a 4c 7b 89 86 56 26 06";
  case '7':return "00 80 3c";
  case '8':return "40 61 72 64 46 24 12 21 40;46 76 88 8a 6c 2c 0a 08 26 46";
  case '9':return "16 26 56 87 83 71 40 12 04 16;87 89 7b 4c 1a";
  case ':':return "43 44;48 49";
  case '.':return "4b 4c";
  case ',':return "4a 3c";
  case '/':return "0c 80";
  case '-':return "06 86";
  case '+':return "06 86;43 49";
  case '%':return "0c 80;20 41 44 25 04 01 20;67 88 8b 6c 4b 48 67";
  case '(':return "60 33 26 39 6c";
  case ')':return "20 53 66 59 2c";
  case '!':return "40 48;4b 4c";
  case '?':return "12 40 71 83 46 47;4b 4c";
  case '\'':return "40 42";
  case '>':return "03 86 09";
  case '<':return "83 06 89";
  case '=':return "03 83;09 89";
  case '_':return "0c 8c";
  case '$':return "81 40 12 04 26 66 88 8a 4c 0b;40 4c";
  case '|':return "40 4c";
  case ';':return "43 44;48 3c";
  case '&':return "62 41 21 44 68 8a 6c 2c 09 26 56 88";
  case '*':return "40 4c;03 83;09 89";
  case '~':return "08 26 46 68 88";
  case '"':return "23 25;63 65";
  case '[':return "62 22 2a 6a";
  case ']':return "22 62 6a 2a";
  case '{':return "62 32 34 14 34 36 32 3a 62 3c";
  case '}':return "22 52 54 74 54 56 52 5a 22 5c";
  case '\\':return "00 8c";
  case '`':return "40 22";
  case '^':return "06 40 86";
  case '#':return "23 2a;63 6a;04 84;08 88";
  case '@':return "81 40 12 06 1a 4c 7b 89 87 57;46 43 63 66 46";
  default: return "";
  }
}
/* Remove acentos UTF-8 comuns para caber na fonte. */
static char fold_char(const unsigned char**pp){
  const unsigned char*p=*pp;
  if(p[0]<128){(*pp)++;return (char)p[0];}
  if(p[0]==0xC3&&p[1]){ unsigned char b=p[1]; *pp+=2;
    if((b>=0x80&&b<=0x85)||(b>=0xA0&&b<=0xA5))return 'A';
    if(b==0x87||b==0xA7)return 'C';
    if((b>=0x88&&b<=0x8B)||(b>=0xA8&&b<=0xAB))return 'E';
    if((b>=0x8C&&b<=0x8F)||(b>=0xAC&&b<=0xAF))return 'I';
    if(b==0x91||b==0xB1)return 'N';
    if((b>=0x92&&b<=0x96)||(b>=0xB2&&b<=0xB6))return 'O';
    if((b>=0x99&&b<=0x9C)||(b>=0xB9&&b<=0xBC))return 'U';
    return ' ';
  }
  while(**pp&&(**pp&0xC0)==0x80)(*pp)++;
  if(**pp)(*pp)++;
  return ' ';
}
static int text_w(const char*s,int scale){
  scale=font_scale(scale);
  int n=0; const unsigned char*p=(const unsigned char*)s;
  while(*p){fold_char(&p);n++;}
  return n? n*6*scale-scale:0;
}

/* ---------- canvas ---------- */
typedef struct{ px *p; } Canvas;
static void put(Canvas*c,int x,int y,px col){
  if(x>=0&&x<W&&y>=0&&y<H)c->p[y*W+x]=col;
}
static void blend(Canvas*c,int x,int y,px col,int a){
  if(x>=0&&x<W&&y>=0&&y<H)c->p[y*W+x]=alpha_over(c->p[y*W+x],col,a);
}
static void rect(Canvas*c,int x,int y,int w,int h,px col,int a){
  for(int j=y;j<y+h;j++)for(int i=x;i<x+w;i++) a>=255?put(c,i,j,col):blend(c,i,j,col,a);
}
static void rrect(Canvas*c,int x,int y,int w,int h,int r,px col,int a){
  for(int j=y;j<y+h;j++)for(int i=x;i<x+w;i++){
    int dx=i<x+r?x+r-i:(i>=x+w-r?i-(x+w-r-1):0);
    int dy=j<y+r?y+r-j:(j>=y+h-r?j-(y+h-r-1):0);
    if(dx*dx+dy*dy<=r*r) a>=255?put(c,i,j,col):blend(c,i,j,col,a);
  }
}
static void circle(Canvas*c,int cx,int cy,int r,px col,int a){
  for(int j=cy-r;j<=cy+r;j++)for(int i=cx-r;i<=cx+r;i++){
    int dx=i-cx,dy=j-cy; if(dx*dx+dy*dy<=r*r) a>=255?put(c,i,j,col):blend(c,i,j,col,a);
  }
}
static void ring(Canvas*c,int cx,int cy,int r,int th,px col,int a){
  for(int j=cy-r;j<=cy+r;j++)for(int i=cx-r;i<=cx+r;i++){
    int d=(int)sqrt((double)((i-cx)*(i-cx)+(j-cy)*(j-cy)));
    if(d<=r&&d>r-th) a>=255?put(c,i,j,col):blend(c,i,j,col,a);
  }
}
static void line(Canvas*c,int x0,int y0,int x1,int y1,int th,px col,int a){
  int steps=abs(x1-x0)>abs(y1-y0)?abs(x1-x0):abs(y1-y0); if(!steps)steps=1;
  for(int i=0;i<=steps;i++){
    int x=x0+(x1-x0)*i/steps, y=y0+(y1-y0)*i/steps;
    circle(c,x,y,th/2,col,a);
  }
}
static double seg_dist(double px_,double py_,double x1,double y1,double x2,double y2){
  double dx=x2-x1, dy=y2-y1, len2=dx*dx+dy*dy;
  double t=len2>0?((px_-x1)*dx+(py_-y1)*dy)/len2:0;
  if(t<0)t=0;
  if(t>1)t=1;
  double ex=x1+t*dx-px_, ey=y1+t*dy-py_;
  return sqrt(ex*ex+ey*ey);
}
static void text_raw(Canvas*c,int x,int y,const char*s,int scale,px col,int a,int bold){
  const unsigned char*p=(const unsigned char*)s; int cx=x;
  double th=scale*0.55; if(th<1.5)th=1.5; if(th>10)th=10; if(bold)th*=1.35;
  double ux=5.0*scale/8.0, uy=7.0*scale/12.0; /* grade 8x12 -> caixa 5x7 */
  while(*p){
    char ch=fold_char(&p); const char*g=stroke_glyph(ch);
    double sx1[48],sy1[48],sx2[48],sy2[48]; int ns=0, have_prev=0;
    double pvx=0,pvy=0;
    for(int i=0;g[i];){
      if(g[i]==';'){have_prev=0;i++;continue;}
      if(g[i]==' '){i++;continue;}
      double gx=g[i]-'0';
      double gy=(g[i+1]>='a')?10+(g[i+1]-'a'):g[i+1]-'0';
      double vx=cx+gx*ux, vy=y+gy*uy; i+=2;
      if(have_prev&&ns<48){sx1[ns]=pvx;sy1[ns]=pvy;sx2[ns]=vx;sy2[ns]=vy;ns++;}
      else if(ns<48){sx1[ns]=vx;sy1[ns]=vy;sx2[ns]=vx;sy2[ns]=vy;ns++;} /* ponto */
      pvx=vx;pvy=vy;have_prev=1;
    }
    if(ns){
      int bx0=cx-(int)(th/2)-2, bx1=cx+5*scale+(int)(th/2)+2;
      int by0=y-(int)(th/2)-2,  by1=y+7*scale+(int)(th/2)+2;
      for(int j=by0;j<=by1;j++)for(int i=bx0;i<=bx1;i++){
        if(i<0||i>=W||j<0||j>=H)continue;
        double d=1e9;
        for(int k=0;k<ns;k++){double dd=seg_dist(i+0.5,j+0.5,sx1[k],sy1[k],sx2[k],sy2[k]);if(dd<d)d=dd;}
        double cov=th/2+0.5-d; if(cov<=0)continue; if(cov>1)cov=1;
        blend(c,i,j,col,(int)(a*cov));
      }
    }
    cx+=6*scale;
  }
}
static void text(Canvas*c,int x,int y,const char*s,int scale,px col,int a,int bold){
  scale=font_scale(scale);
  if(a11y_high_contrast&&a>180) /* sombra dura p/ legibilidade */
    text_raw(c,x+2,y+2,s,scale,RGB(0,0,0),200,1);
  text_raw(c,x,y,s,scale,col,a,bold||a11y_high_contrast);
}
static void text_c(Canvas*c,int cx,int y,const char*s,int scale,px col,int a,int bold){
  text(c,cx-text_w(s,scale)/2,y,s,scale,col,a,bold);
}

/* ---------- wallpaper + blur cacheado + paleta ---------- */
static px wallpaper_buf[W*H];
static px wallpaper_src[W*H]; /* wallpaper importado, ja 640x960 */
static int has_wallpaper_src=0;
static px blurred_buf[W*H];
static px accent_dyn, wallpaper_avg;
/* Blur fraco pre-calculado (downscale 4x + box blur, cache) e paleta
 * dinamica extraida do wallpaper vigente (gerado ou importado).
 * Custo unico na troca de tema/wallpaper; paineis so amostram o cache. */
static void build_blur_and_palette(void){
  enum{SW=W/4,SH=H/4};
  static px small[SW*SH], tmp[SW*SH];
  for(int y=0;y<SH;y++)for(int x=0;x<SW;x++){
    long r=0,g=0,b=0;
    for(int j=0;j<4;j++)for(int i=0;i<4;i++){px q=wallpaper_buf[(y*4+j)*W+x*4+i];r+=(q>>16)&255;g+=(q>>8)&255;b+=q&255;}
    small[y*SW+x]=RGB(r/16,g/16,b/16);
  }
  for(int pass=0;pass<2;pass++){
    for(int y=0;y<SH;y++)for(int x=0;x<SW;x++){
      long r=0,g=0,b=0;int n=0;
      for(int j=-2;j<=2;j++)for(int i=-2;i<=2;i++){
        int xx=clampi(x+i,0,SW-1),yy=clampi(y+j,0,SH-1);px q=small[yy*SW+xx];
        r+=(q>>16)&255;g+=(q>>8)&255;b+=q&255;n++;
      }
      tmp[y*SW+x]=RGB(r/n,g/n,b/n);
    }
    memcpy(small,tmp,sizeof small);
  }
  for(int y=0;y<H;y++)for(int x=0;x<W;x++)
    blurred_buf[y*W+x]=small[(y/4)*SW+(x/4)];
  /* paleta: media geral + media ponderada dos pixels saturados
   * (peso = saturacao^2), normalizada p/ brilho de destaque. */
  long r=0,g=0,b=0,n=0; double sr=0,sg=0,sb=0,sw=0;
  for(int i=0;i<W*H;i+=13){
    px q=wallpaper_buf[i]; int R=(q>>16)&255,G=(q>>8)&255,B=q&255;
    r+=R;g+=G;b+=B;n++;
    int mx=R>G?(R>B?R:B):(G>B?G:B), mn=R<G?(R<B?R:B):(G<B?G:B);
    int sat=mx-mn;
    if(sat>40&&mx>50){double w=(double)sat*sat;sr+=R*w;sg+=G*w;sb+=B*w;sw+=w;}
  }
  wallpaper_avg=RGB(r/n,g/n,b/n);
  long ar,ag,ab;
  if(sw>0){ar=(long)(sr/sw);ag=(long)(sg/sw);ab=(long)(sb/sw);}
  else{ar=r/n;ag=g/n;ab=b/n;}
  long mx=ar>ag?(ar>ab?ar:ab):(ag>ab?ag:ab);
  if(mx>0&&mx<235){ar=ar*235/mx;ag=ag*235/mx;ab=ab*235/mx;}
  accent_dyn=theme.accent?theme.accent:
    RGB(clampi((int)ar,30,255),clampi((int)ag,30,255),clampi((int)ab,30,255));
}
static void make_wallpaper(void){
  if(has_wallpaper_src){memcpy(wallpaper_buf,wallpaper_src,sizeof wallpaper_buf);}
  else for(int y=0;y<H;y++)for(int x=0;x<W;x++){
    double u=(double)x/W, v=(double)y/H;
    double t=clampi((int)((u*0.45+v*0.75)*255),0,255);
    px col=t<128?mixc(theme.bg1,theme.bg2,(int)t*2):mixc(theme.bg2,theme.bg3,(int)(t-128)*2);
    struct{int x,y,r;px c;int a;} blobs[]={
      {120,180,300,theme.bg3,90},{540,300,260,theme.bg2,80},
      {480,820,340,theme.bg1,90},{90,760,220,theme.bg3,60}};
    for(unsigned i=0;i<sizeof blobs/sizeof blobs[0];i++){
      int dx=x-blobs[i].x,dy=y-blobs[i].y;
      double d=sqrt((double)(dx*dx+dy*dy))/blobs[i].r;
      if(d<1) col=mixc(col,blobs[i].c,(int)((1-d)*(1-d)*blobs[i].a));
    }
    wallpaper_buf[y*W+x]=col;
  }
  build_blur_and_palette();
}
static void set_generated_wallpaper(void){
  has_wallpaper_src=0;
  snprintf(wallpaper_cur_name,sizeof wallpaper_cur_name,"gerado pelo tema");
  theme.wallpaper[0]=0;
  make_wallpaper();
}
/* Wallpaper importavel: PPM binario P6, maxval 1..255 (recomendado 255),
 * qualquer tamanho ate 4096x4096. Ajuste "cover": recorte central para
 * a proporcao 640x960 + reamostragem bilinear. Sem dependencias. */
static int load_wallpaper_ppm(const char*path){
  FILE*f=fopen(path,"rb"); if(!f){perror(path);return 0;}
  fseek(f,0,SEEK_END); long fsz=ftell(f); fseek(f,0,SEEK_SET);
  if(fsz<=0||fsz>64L*1024*1024){fprintf(stderr,"%s: tamanho invalido\n",path);fclose(f);return 0;}
  unsigned char*buf=malloc(fsz);
  if(fread(buf,1,fsz,f)!=(size_t)fsz){fclose(f);free(buf);return 0;}
  fclose(f);
  long pos=0; char tok[4][32]; int nt=0;
  while(nt<4&&pos<fsz){
    while(pos<fsz&&(isspace(buf[pos])||buf[pos]=='#')){
      if(buf[pos]=='#')while(pos<fsz&&buf[pos]!='\n')pos++;
      else pos++;
    }
    int k=0; while(pos<fsz&&!isspace(buf[pos])&&k<31)tok[nt][k++]=buf[pos++];
    tok[nt][k]=0; nt++;
  }
  if(nt<4||strcmp(tok[0],"P6")){
    fprintf(stderr,"%s: nao e PPM P6 (cabecalho '%s')\n",path,nt?tok[0]:"?");
    free(buf); return 0;
  }
  int sw=atoi(tok[1]), sh=atoi(tok[2]), maxv=atoi(tok[3]);
  if(sw<1||sh<1||sw>4096||sh>4096||maxv<1||maxv>255){
    fprintf(stderr,"%s: dimensoes/maxval fora do suportado (%dx%d maxval %d)\n",path,sw,sh,maxv);
    free(buf); return 0;
  }
  pos++; /* um unico whitespace apos maxval, conforme a especificacao */
  if(pos+(long)sw*sh*3>fsz){
    fprintf(stderr,"%s: dados truncados (%ld bytes, esperado %ld)\n",path,fsz-pos,(long)sw*sh*3);
    free(buf); return 0;
  }
  const unsigned char*data=buf+pos;
  /* cover-crop central + bilinear */
  double scale=(double)W/sw>(double)H/sh?(double)W/sw:(double)H/sh;
  double cropw=W/scale, croph=H/scale;
  double ox=(sw-cropw)/2, oy=(sh-croph)/2;
  for(int y=0;y<H;y++)for(int x=0;x<W;x++){
    double fx=ox+(x+0.5)/scale-0.5, fy=oy+(y+0.5)/scale-0.5;
    int x0=clampi((int)floor(fx),0,sw-1), y0=clampi((int)floor(fy),0,sh-1);
    int x1=clampi(x0+1,0,sw-1), y1=clampi(y0+1,0,sh-1);
    double tx=fx-x0; if(tx<0)tx=0; if(tx>1)tx=1;
    double ty=fy-y0; if(ty<0)ty=0; if(ty>1)ty=1;
    int ch[3];
    for(int cch=0;cch<3;cch++){
      double v00=data[((size_t)y0*sw+x0)*3+cch], v10=data[((size_t)y0*sw+x1)*3+cch];
      double v01=data[((size_t)y1*sw+x0)*3+cch], v11=data[((size_t)y1*sw+x1)*3+cch];
      double v=(v00*(1-tx)+v10*tx)*(1-ty)+(v01*(1-tx)+v11*tx)*ty;
      ch[cch]=clampi((int)(v*255/maxv+0.5),0,255);
    }
    wallpaper_src[y*W+x]=RGB(ch[0],ch[1],ch[2]);
  }
  free(buf);
  has_wallpaper_src=1;
  snprintf(wallpaper_cur_name,sizeof wallpaper_cur_name,"%s",base_name(path));
  make_wallpaper(); /* refaz blur cacheado + paleta a partir da imagem */
  fprintf(stderr,"n81-ui: wallpaper %s (%dx%d -> 640x960 cover), destaque #%06x\n",
          path,sw,sh,accent_dyn);
  return 1;
}

/* ---------- listas de temas/wallpapers + troca sem reiniciar ---------- */
typedef struct{char path[512];char name[64];px bg1,bg2,bg3,accent;} ThemeEntry;
static ThemeEntry theme_list[32]; static int n_themes=0, theme_sel=0, theme_cur_idx=-1;
typedef struct{char path[512];char name[128];} WallpaperEntry;
static WallpaperEntry wallpaper_list[32]; static int n_wallpapers=0, wp_sel=-1; /* -1=gerado */
static int cmp_str(const void*a,const void*b){return strcmp((const char*)a,(const char*)b);}
static int has_suffix(const char*s,const char*suf){
  size_t a=strlen(s),b=strlen(suf); return a>b&&!strcmp(s+a-b,suf);
}
static void scan_themes(void){
  n_themes=0;
  DIR*d=opendir(themes_dir);
  if(!d){snprintf(themes_dir,sizeof themes_dir,"/usr/share/n81-ui/themes");d=opendir(themes_dir);}
  if(!d)return;
  static char names[32][256]; int nn=0; struct dirent*e;
  while((e=readdir(d))&&nn<32)if(has_suffix(e->d_name,".json"))
    snprintf(names[nn++],256,"%s",e->d_name);
  closedir(d);
  qsort(names,nn,256,cmp_str);
  for(int i=0;i<nn;i++){
    ThemeEntry*te=&theme_list[n_themes];
    snprintf(te->path,sizeof te->path,"%.240s/%.240s",themes_dir,names[i]);
    Theme t; if(!parse_theme_file(te->path,&t))continue;
    snprintf(te->name,sizeof te->name,"%s",t.name);
    te->bg1=t.bg1;te->bg2=t.bg2;te->bg3=t.bg3;te->accent=t.accent;
    n_themes++;
  }
}
static void scan_wallpapers(void){
  n_wallpapers=0;
  DIR*d=opendir(wallpapers_dir);
  if(!d){snprintf(wallpapers_dir,sizeof wallpapers_dir,"/usr/share/n81-ui/wallpapers");d=opendir(wallpapers_dir);}
  if(!d)return;
  static char names[32][256]; int nn=0; struct dirent*e;
  while((e=readdir(d))&&nn<32)if(has_suffix(e->d_name,".ppm"))
    snprintf(names[nn++],256,"%s",e->d_name);
  closedir(d);
  qsort(names,nn,256,cmp_str);
  for(int i=0;i<nn;i++){
    WallpaperEntry*we=&wallpaper_list[n_wallpapers++];
    snprintf(we->path,sizeof we->path,"%.240s/%.240s",wallpapers_dir,names[i]);
    snprintf(we->name,sizeof we->name,"%.120s",names[i]);
  }
}
/* Aplica tema (e o wallpaper dele, se houver) sem reiniciar: relê o
 * JSON, troca a paleta e refaz wallpaper+blur cacheado. Wallpaper da
 * CLI (--wallpaper) fica fixo e vence o do tema. */
static int apply_theme_file(const char*path){
  Theme t; if(!parse_theme_file(path,&t))return 0;
  theme=t;
  snprintf(theme_path_cur,sizeof theme_path_cur,"%s",path);
  theme_cur_idx=-1;
  for(int i=0;i<n_themes;i++)
    if(!strcmp(theme_list[i].path,path)||!strcmp(base_name(theme_list[i].path),base_name(path)))
      theme_cur_idx=i;
  if(theme_cur_idx>=0)theme_sel=theme_cur_idx;
  if(wallpaper_pinned){make_wallpaper();return 1;}
  wp_sel=-1;
  if(theme.wallpaper[0]){
    char resolved[768];
    FILE*probe=fopen(theme.wallpaper,"rb");
    if(probe){fclose(probe);snprintf(resolved,sizeof resolved,"%s",theme.wallpaper);}
    else{ /* relativo a pasta do arquivo de tema */
      snprintf(resolved,sizeof resolved,"%s",path);
      char*slash=strrchr(resolved,'/');
      if(slash)snprintf(slash+1,sizeof resolved-(slash+1-resolved),"%s",theme.wallpaper);
      else snprintf(resolved,sizeof resolved,"%s",theme.wallpaper);
    }
    FILE*probe2=fopen(resolved,"rb");
    if(!probe2){ /* ultimo recurso: pasta de wallpapers pelo nome */
      char alt[768];
      snprintf(alt,sizeof alt,"%s/%s",wallpapers_dir,base_name(theme.wallpaper));
      FILE*probe3=fopen(alt,"rb");
      if(probe3){fclose(probe3);snprintf(resolved,sizeof resolved,"%s",alt);}
    }else fclose(probe2);
    if(load_wallpaper_ppm(resolved)){
      for(int i=0;i<n_wallpapers;i++)
        if(!strcmp(wallpaper_list[i].name,base_name(resolved)))wp_sel=i;
      return 1;
    }
    fprintf(stderr,"n81-ui: wallpaper do tema falhou (%s); usando o gerado\n",resolved);
  }
  set_generated_wallpaper();
  return 1;
}
static int apply_theme_index(int i){
  if(i<0||i>=n_themes)return 0;
  return apply_theme_file(theme_list[i].path);
}
static void cycle_wallpaper(void){
  wallpaper_pinned=0; /* escolha manual no app vence a da CLI */
  wp_sel++;
  if(wp_sel>=n_wallpapers)wp_sel=-1;
  if(wp_sel<0){set_generated_wallpaper();return;}
  if(load_wallpaper_ppm(wallpaper_list[wp_sel].path))
    snprintf(theme.wallpaper,sizeof theme.wallpaper,"%s",wallpaper_list[wp_sel].path);
  else set_generated_wallpaper();
}
static char clock_str[8], date_str[48]; /* definidos com inicializador abaixo */
/* ---------- estado v6 ---------- */
static long now_ms(void);
static void save_config(void);
static int night_auto=1, night_force=-1; /* -1 auto, 0 off, 1 on */
static int night_start_h=19, night_end_h=7, night_active=0;
static int welcomed=0, welcome_step=0, welcome_sel=0;
static char device_name[40]="Meu iPod";
static char config_path[512]="luzos-v6.cfg";
static int config_enabled=0; /* --config ou --fb: persiste; preview nao suja */
static char saved_theme_path[512]="";
static int lock_clock_style=0; /* 0 centro, 1 esquerda grande, 2 destaque */
static int battery_override=-1, battery_cached=82, battery_real=0;
static long battery_checked_ms=-100000;
static int music_playing=0;
static char toast_msg[64]=""; static long toast_until_ms=0;
static void toast(const char*msg){snprintf(toast_msg,sizeof toast_msg,"%s",msg);
  toast_until_ms=now_ms()+2200;}
typedef struct{int app;char title[40];char body[64];} Notif;
static Notif notifs[6]; static int n_notifs=0, notif_sel=-1;
static void push_notification(int app,const char*title,const char*body){
  if(n_notifs<6)n_notifs++;
  for(int i=n_notifs-1;i>0;i--)notifs[i]=notifs[i-1];
  notifs[0].app=app;
  snprintf(notifs[0].title,sizeof notifs[0].title,"%s",title);
  snprintf(notifs[0].body,sizeof notifs[0].body,"%s",body);
  notif_sel=-1;
}
static void remove_notification(int idx){
  for(int i=idx;i<n_notifs-1;i++)notifs[i]=notifs[i+1];
  if(n_notifs>0)n_notifs--;
  notif_sel=-1;
}
static int clock_hour(void){return atoi(clock_str);}
static void update_night_mode(void){
  int h=clock_hour();
  int by_hour=(night_start_h<=night_end_h)?(h>=night_start_h&&h<night_end_h)
                                          :(h>=night_start_h||h<night_end_h);
  night_active=(night_force>=0)?night_force:(night_auto&&by_hour);
}
static int effective_dark(void){return theme.dark||night_active;}
/* Bateria: /sys/class/power_supply se existir (cache 30 s, sem IO por
 * frame); senao 82% ESTIMADO e rotulado como tal na UI. */
static int battery_percent(void){
  if(battery_override>=0)return battery_override;
  long now=now_ms();
  if(now-battery_checked_ms<30000)return battery_cached;
  battery_checked_ms=now; battery_real=0;
  DIR*d=opendir("/sys/class/power_supply");
  if(d){struct dirent*e;
    while((e=readdir(d))){ if(e->d_name[0]=='.')continue;
      char path[512]; snprintf(path,sizeof path,
        "/sys/class/power_supply/%s/capacity",e->d_name);
      FILE*f=fopen(path,"r"); if(!f)continue;
      int v=-1; if(fscanf(f,"%d",&v)==1&&v>=0&&v<=100){
        battery_cached=v;battery_real=1;fclose(f);break;}
      fclose(f);
    } closedir(d);
  }
  return battery_cached;
}
static void draw_wallpaper(Canvas*c){memcpy(c->p,wallpaper_buf,sizeof wallpaper_buf);
  if(night_active) /* veu noturno quente/escuro sobre o wallpaper */
    rect(c,0,0,W,H,RGB(10,8,28),theme.dark?36:165);
  else if(a11y_high_contrast)
    rect(c,0,0,W,H,theme.dark?RGB(0,0,0):RGB(255,255,255),80);
}
/* Painel frosted: amostra o blur cacheado + veu translucido. */
static void frosted(Canvas*c,int x,int y,int w,int h,int r,int alpha){
  px veil=effective_dark()?RGB(20,22,34):RGB(245,246,250);
  if(a11y_high_contrast){veil=effective_dark()?RGB(0,0,0):RGB(255,255,255);
    if(alpha<205)alpha=205;}
  for(int j=y;j<y+h;j++)for(int i=x;i<x+w;i++){
    if(i<0||i>=W||j<0||j>=H)continue;
    int dx=i<x+r?x+r-i:(i>=x+w-r?i-(x+w-r-1):0);
    int dy=j<y+r?y+r-j:(j>=y+h-r?j-(y+h-r-1):0);
    if(dx*dx+dy*dy>r*r)continue;
    c->p[j*W+i]=mixc(blurred_buf[j*W+i],veil,alpha);
  }
}
static px fg(void){return effective_dark()?RGB(255,255,255):RGB(10,12,20);}
static px fg2(void){
  if(a11y_high_contrast)return effective_dark()?RGB(255,255,255):RGB(0,0,0);
  return effective_dark()?RGB(210,214,228):RGB(70,74,92);}

/* ---------- estado / apps de teste ---------- */
enum{SCR_LOCK,SCR_HOME,SCR_APP,SCR_SLEEP,SCR_WELCOME,SCR_FLASH,SCR_DRAWER};
static int screen_before_sleep=SCR_LOCK, screen_before_flash=SCR_LOCK, settings_sel=0;
typedef struct{const char*name;int icon;px glyph;int badge;} App;
enum{IC_GEAR,IC_MUSIC,IC_TERM,IC_WEB,IC_FILES,IC_PHOTOS,IC_CLOCK,IC_NOTES,IC_WIFI,IC_BT,IC_THEME,IC_SYS,IC_SPOT,
     IC_CALC,IC_READER,IC_SNAKE,IC_BLOCKS,IC_RECORDER};
/* Icones v3: fundo escuro uniforme, glifo colorido proprio desenhado
 * por codigo (identidade LuzOS; nao copia icones/nomes da Apple). */
static const App apps[]={
  {"Ajustes",IC_GEAR,RGB(200,205,220),0},
  {"Musica",IC_MUSIC,RGB(255,70,110),0},
  {"Terminal",IC_TERM,RGB(90,240,160),0},
  {"Navegador",IC_WEB,RGB(80,180,255),0},
  {"Arquivos",IC_FILES,RGB(255,190,70),0},
  {"Fotos",IC_PHOTOS,RGB(255,150,90),3},
  {"Relogio",IC_CLOCK,RGB(255,170,60),0},
  {"Notas",IC_NOTES,RGB(255,220,90),2},
  {"Wi-Fi",IC_WIFI,RGB(90,200,255),0},
  {"Bluetooth",IC_BT,RGB(110,150,255),0},
  {"Temas",IC_THEME,RGB(210,130,255),0},
  {"Sistema",IC_SYS,RGB(110,230,205),0},
  {"Spotify",IC_SPOT,RGB(30,215,96),0},
  /* apps novos da v8 (frente B, modulos em apps-v8/): indices
   * acrescentados ao fim para nao deslocar os existentes, que sao
   * referenciados por numero em widgets/atalhos/dock. Notas,
   * Relogio, Arquivos e Musica da frente B ja existiam na grade. */
  {"Calculadora",IC_CALC,RGB(255,200,80),0},
  {"Leitor",IC_READER,RGB(150,220,255),0},
  {"Snake",IC_SNAKE,RGB(110,235,140),0},
  {"Blocos",IC_BLOCKS,RGB(255,120,170),0},
  {"Gravador",IC_RECORDER,RGB(255,90,90),0},
};
#define NAPPS (int)(sizeof apps/sizeof apps[0])
/* Home enxuta + gaveta (decisao da mantenedora, 2026-12-19, corrigindo
 * a grade compacta): so 8 favoritos grandes (104 px, 4x2) na home,
 * dock com Musica/Fotos/Navegador + botao da gaveta, e TODOS os 18
 * apps na gaveta com barra de pesquisa (teclado na tela ao tocar na
 * barra; digitar filtra por nome). Abre deslizando p/ cima na home,
 * tocando no botao Apps do dock ou tecla G/Tab. Geometria unica p/
 * desenho e icon_at nao divergirem. */
static const int home_favs[]={12,2,4,7,6,10,8,0}; /* Spotify, Terminal,
  Arquivos, Notas, Relogio, Temas, Wi-Fi, Ajustes */
#define NHOME_FAV (int)(sizeof home_favs/sizeof home_favs[0])
static const int dock_apps[]={1,5,3}; /* Musica, Fotos, Navegador + gaveta */
#define HOME_COLS 4
#define HOME_GX 92
#define HOME_GY 408
#define HOME_DX 152
#define HOME_DY 196
#define HOME_ICON 104
#define DRAWER_COLS 4
#define DRAWER_GX 92
#define DRAWER_GY 232
#define DRAWER_DX 152
#define DRAWER_DY 102
#define DRAWER_ICON 72
static int screen=SCR_LOCK, selected=12, cur_app=0, home_sel=0;
static char drawer_query[32]=""; static int drawer_sel=0, drawer_kb=0;
static void open_drawer(void){screen=SCR_DRAWER;drawer_kb=0;drawer_sel=0;
  drawer_query[0]=0;}
static void push_recent(int app);
static int spot_tab=0; /* 0 conectar, 1 tocando, 2 downloads */
#include "../ui-test/src/term_v7.h"
static Term term; static int term_ready=0;
static void term_ensure(void){if(!term_ready){term_init(&term);
  term_puts_line(&term,"LuzOS Terminal - shell real (/bin/sh)");
  term_puts_line(&term,"Digite 'help'. Home volta; Esc volta.");
  term_ready=1;}}
static int volume=60; static long hud_until_ms=0;
static long now_ms(void){struct timespec ts;clock_gettime(CLOCK_MONOTONIC,&ts);return ts.tv_sec*1000L+ts.tv_nsec/1000000;}
static int hud_visible(void){return now_ms()<hud_until_ms;}
static char clock_str[8]="13:44", date_str[48]="DOM, 13 DE DEZEMBRO";

/* Sprite de icone cacheado: fundo escuro + glifo desenhados UMA vez
 * por (app,tamanho) e depois so copiados (blit com mascara).
 * Zero alocacao e zero desenho vetorial por frame na home. */
#define ICON_MAX_S 128
static px icon_cache[NAPPS][3][ICON_MAX_S*ICON_MAX_S];
static unsigned char icon_mask[NAPPS][3][ICON_MAX_S*ICON_MAX_S];
static int icon_cached[NAPPS][3]; /* tamanhos 104/96/72 (home/dock/gaveta) */

/* --- integracao apps-v8 (kit v8) --- */
#include "../apps-v8/src/luz_adapter_v5.h"
#include "../apps-v8/src/app_calc.h"
#include "../apps-v8/src/app_clock.h"
#include "../apps-v8/src/app_files.h"
#include "../apps-v8/src/app_games.h"
#include "../apps-v8/src/app_music.h"
#include "../apps-v8/src/app_notes.h"
#include "../apps-v8/src/app_reader.h"
#include "../apps-v8/src/app_recorder.h"
static Calc v8_calc; static Clock v8_clock; static Files v8_files;
static Snake v8_snake; static Breakout v8_blocks; static Music v8_music;
static Notes v8_notes; static Reader v8_reader; static Recorder v8_rec;
static int v8_ready=0;
static void v8_ensure(void){ if(v8_ready)return; v8_ready=1;
  calc_init(&v8_calc); clock_init(&v8_clock,NULL);
  files_init(&v8_files,"/root"); snake_init(&v8_snake,12345);
  breakout_init(&v8_blocks); music_init(&v8_music,NULL);
  notes_init(&v8_notes,NULL); reader_init(&v8_reader);
  recorder_init(&v8_rec,NULL); }
static int v8_is_app(int icon){ return icon==IC_CALC||icon==IC_READER||
  icon==IC_SNAKE||icon==IC_BLOCKS||icon==IC_RECORDER||icon==IC_NOTES||
  icon==IC_CLOCK||icon==IC_FILES||icon==IC_MUSIC; }
static void v8_draw(Canvas*c,int icon){ v8_ensure();
  LuzDraw d=luz_draw_from_canvas(c);
  switch(icon){
    case IC_CALC: calc_draw(&v8_calc,&d); break;
    case IC_READER: reader_draw(&v8_reader,&d); break;
    case IC_SNAKE: snake_draw(&v8_snake,&d); break;
    case IC_BLOCKS: breakout_draw(&v8_blocks,&d); break;
    case IC_RECORDER: recorder_draw(&v8_rec,&d); break;
    case IC_NOTES: notes_draw(&v8_notes,&d); break;
    case IC_CLOCK: clock_draw(&v8_clock,&d); break;
    case IC_FILES: files_draw(&v8_files,&d); break;
    case IC_MUSIC: music_draw(&v8_music,&d); break;
  } }
static void v8_key(int icon,int key,long now){ v8_ensure();
  int k=key;
  if(key=='A')k=LUZ_KEY_UP; else if(key=='B')k=LUZ_KEY_DOWN;
  else if(key=='C')k=LUZ_KEY_RIGHT; else if(key=='D')k=LUZ_KEY_LEFT;
  else if(key=='\n'||key=='\r')k=LUZ_KEY_ENTER;
  else if(key==127)k=LUZ_KEY_BACKSPACE;
  else if(key=='+')k=LUZ_KEY_VOLUP; else if(key=='-')k=LUZ_KEY_VOLDOWN;
  switch(icon){
    case IC_CALC: calc_key(&v8_calc,k); break;
    case IC_READER: reader_key(&v8_reader,k); break;
    case IC_SNAKE: snake_key(&v8_snake,k); break;
    case IC_BLOCKS: breakout_key(&v8_blocks,k); break;
    case IC_RECORDER: recorder_key(&v8_rec,k); break;
    case IC_NOTES: notes_key(&v8_notes,k); break;
    case IC_CLOCK: clock_key(&v8_clock,k); break;
    case IC_FILES: files_key(&v8_files,k); break;
    case IC_MUSIC: music_key(&v8_music,k,now); break;
  } }
static void v8_touch(int icon,int x,int y,int ph,long now){ v8_ensure();
  switch(icon){
    case IC_CALC: calc_touch(&v8_calc,x,y,ph,now); break;
    case IC_READER: reader_touch(&v8_reader,x,y,ph,now); break;
    case IC_SNAKE: snake_touch(&v8_snake,x,y,ph,now); break;
    case IC_BLOCKS: breakout_touch(&v8_blocks,x,y,ph,now); break;
    case IC_RECORDER: recorder_touch(&v8_rec,x,y,ph,now); break;
    case IC_NOTES: notes_touch(&v8_notes,x,y,ph,now); break;
    case IC_CLOCK: clock_touch(&v8_clock,x,y,ph,now); break;
    case IC_FILES: files_touch(&v8_files,x,y,ph,now); break;
    case IC_MUSIC: music_touch(&v8_music,x,y,ph,now); break;
  } }

static void draw_icon_uncached(Canvas*c,int cx,int cy,int s,const App*a){
  for(int j=cy-s/2;j<cy+s/2;j++)for(int i=cx-s/2;i<cx+s/2;i++){
    int r=s/4,dx=i<cx-s/2+r?cx-s/2+r-i:(i>=cx+s/2-r?i-(cx+s/2-r-1):0);
    int dy=j<cy-s/2+r?cy-s/2+r-j:(j>=cy+s/2-r?j-(cy+s/2-r-1):0);
    if(dx*dx+dy*dy<=r*r&&i>=0&&i<W&&j>=0&&j<H)
      c->p[j*W+i]=mixc(RGB(38,40,48),RGB(16,17,22),(j-(cy-s/2))*255/s);
  }
  ring(c,cx,cy,s/2-2,2,RGB(255,255,255),36);
  px wh=a->glyph; int u=s/10;
  switch(a->icon){
  case IC_GEAR:
    ring(c,cx,cy,3*u,u,wh,255); circle(c,cx,cy,u,wh,255);
    for(int k=0;k<8;k++){double t=k*3.14159/4;
      line(c,cx+(int)(cos(t)*3*u),cy+(int)(sin(t)*3*u),cx+(int)(cos(t)*4*u),cy+(int)(sin(t)*4*u),u,wh,255);}
    break;
  case IC_MUSIC:
    v8_draw(c,a->icon);
    break;
  case IC_TERM:
    text_c(c,cx-u,cy-3*u,">",4,wh,255,1);
    rect(c,cx,cy+2*u,3*u,u,wh,255);
    break;
  case IC_WEB: /* bussola propria: anel + agulha */
    ring(c,cx,cy,4*u,u,wh,255);
    line(c,cx-2*u,cy+2*u,cx+2*u,cy-2*u,u,RGB(255,90,90),255);
    line(c,cx+2*u,cy+2*u,cx-2*u,cy-2*u,u,wh,255);
    circle(c,cx,cy,u/2+1,RGB(255,255,255),255);
    break;
  case IC_FILES:
    rrect(c,cx-4*u,cy-2*u,8*u,5*u,u,wh,255);
    rrect(c,cx-4*u,cy-3*u,4*u,2*u,u,wh,255);
    break;
  case IC_PHOTOS: /* flor de petalas propria */
    for(int k=0;k<6;k++){double t=k*3.14159/3;
      circle(c,cx+(int)(cos(t)*2*u),cy+(int)(sin(t)*2*u),2*u,
        k%3==0?RGB(255,110,140):k%3==1?RGB(255,190,80):RGB(120,220,160),255);}
    circle(c,cx,cy,u+2,RGB(255,240,180),255);
    break;
  case IC_CLOCK:
    ring(c,cx,cy,4*u,u,wh,255);
    line(c,cx,cy,cx,cy-3*u,u,RGB(255,255,255),255);
    line(c,cx,cy,cx+2*u,cy+u,u,RGB(255,255,255),255);
    break;
  case IC_NOTES:
    rrect(c,cx-3*u,cy-4*u,6*u,8*u,u,wh,255);
    for(int i=0;i<3;i++)rect(c,cx-2*u,cy-2*u+i*2*u,4*u,u/2+1,RGB(60,50,20),255);
    break;
  case IC_WIFI:
    for(int r=2;r<=4;r++)
      for(int j=cy+2*u-r*u;j<=cy+2*u;j++)for(int i=cx-r*u;i<=cx+r*u;i++){
        int d=(int)sqrt((double)((i-cx)*(i-cx)+(j-(cy+2*u))*(j-(cy+2*u))));
        if(d<=r*u&&d>r*u-(u/2+1))put(c,i,j,wh);
      }
    circle(c,cx,cy+2*u,u,wh,255);
    break;
  case IC_BT: /* runa bluetooth desenhada */
    line(c,cx-u,cy-3*u,cx+2*u,cy-u,u,wh,255);
    line(c,cx+2*u,cy-u,cx-u,cy+u,u,wh,255);
    line(c,cx-u,cy+u,cx+2*u,cy+3*u,u,wh,255);
    line(c,cx-u,cy-3*u,cx-u,cy+3*u,u,wh,255);
    break;
  case IC_THEME:
    circle(c,cx-2*u,cy-u,2*u,RGB(255,110,110),255);
    circle(c,cx+2*u,cy-u,2*u,RGB(110,220,140),255);
    circle(c,cx,cy+2*u,2*u,RGB(110,160,255),255);
    break;
  case IC_SPOT: /* arcos sonoros proprios */
    for(int r=2;r<=4;r++)
      for(int j=cy-r*u;j<=cy+r*u;j++)for(int i=cx-r*u;i<=cx+r*u;i++){
        int d=(int)sqrt((double)((i-cx)*(i-cx)+(j-cy)*(j-cy)));
        if(j<cy&&d<=r*u&&d>r*u-(u/2+1))put(c,i,j,wh);
      }
    circle(c,cx,cy+2*u,u,wh,255);
    break;
  case IC_CALC: /* calculadora propria: visor + teclas */
    rrect(c,cx-3*u,cy-4*u,6*u,8*u,u,wh,255);
    rrect(c,cx-2*u,cy-3*u,4*u,2*u,u/2,RGB(30,34,26),255);
    for(int r=0;r<3;r++)for(int k=0;k<3;k++)
      circle(c,cx-2*u+k*2*u,cy+u/2+r*2*u,u/2+1,
             (r==2&&k==2)?RGB(255,120,90):RGB(40,36,24),255);
    break;
  case IC_READER: /* livro aberto proprio: duas paginas + lombada */
    rrect(c,cx-4*u,cy-3*u,4*u,6*u,u,wh,255);
    rrect(c,cx,cy-3*u,4*u,6*u,u,mixc(wh,RGB(255,255,255),90),255);
    line(c,cx,cy-3*u,cx,cy+3*u,u/2+1,RGB(40,60,80),255);
    for(int r=0;r<3;r++){
      rect(c,cx-3*u,cy-2*u+r*2*u,2*u,u/2+1,RGB(40,60,80),255);
      rect(c,cx+u,cy-2*u+r*2*u,2*u,u/2+1,RGB(40,60,80),255);
    }
    break;
  case IC_SNAKE: /* cobrinha em segmentos + comida */
    rrect(c,cx-3*u,cy+2*u,2*u,2*u,u/2,wh,255);
    rrect(c,cx-u,cy+2*u,2*u,2*u,u/2,mixc(wh,RGB(255,255,255),70),255);
    rrect(c,cx+u,cy,2*u,2*u,u/2,wh,255);
    rrect(c,cx+u,cy-2*u,2*u,2*u,u/2,mixc(wh,RGB(255,255,255),120),255);
    circle(c,cx+2*u,cy-3*u,u/2+2,RGB(255,90,90),255);
    circle(c,cx+2*u-u/3,cy-2*u,u/3+1,RGB(20,30,20),255);
    break;
  case IC_BLOCKS: /* quebra-blocos: tijolos, bola e raquete */
    for(int r=0;r<3;r++)for(int k=0;k<4;k++)
      rrect(c,cx-4*u+k*2*u,cy-4*u+r*2*u,2*u-2,u+2,2,
            r==0?RGB(255,110,140):r==1?wh:RGB(110,220,160),255);
    circle(c,cx+u,cy+u,u/2+2,RGB(255,255,255),255);
    rrect(c,cx-2*u,cy+3*u,5*u,u,u/2,wh,255);
    break;
  case IC_RECORDER: /* microfone proprio + ponto de gravacao */
    rrect(c,cx-u,cy-4*u,2*u,5*u,u,wh,255);
    ring(c,cx,cy-u,3*u,u/2+1,wh,255);
    line(c,cx,cy+2*u,cx,cy+4*u,u/2+1,wh,255);
    line(c,cx-2*u,cy+4*u,cx+2*u,cy+4*u,u/2+1,wh,255);
    circle(c,cx+3*u,cy-3*u,u/2+2,RGB(255,60,60),255);
    break;
  default:
    rrect(c,cx-3*u,cy-3*u,6*u,6*u,u,wh,255);
    rrect(c,cx-1*u,cy-1*u,2*u,2*u,2,RGB(20,22,28),255);
    for(int i=-2;i<=2;i+=2){
      line(c,cx+i*u,cy-4*u,cx+i*u,cy-3*u,2,wh,255);
      line(c,cx+i*u,cy+3*u,cx+i*u,cy+4*u,2,wh,255);
    }
    break;
  }
}
static void draw_icon(Canvas*c,int cx,int cy,int s,const App*a){
  int idx=(int)(a-apps);
  if(idx<0||idx>=NAPPS||(s!=104&&s!=96&&s!=72)){draw_icon_uncached(c,cx,cy,s,a);return;}
  int slot=(s>100)?0:(s>92)?1:2;
  if(!icon_cached[idx][slot]){
    static px tmp[W*H]; Canvas tc={tmp};
    memset(tmp,0,sizeof tmp);
    draw_icon_uncached(&tc,W/2,H/2,s,a);
    for(int j=0;j<s;j++)for(int i=0;i<s;i++){
      px q=tmp[(H/2-s/2+j)*W+(W/2-s/2+i)];
      icon_cache[idx][slot][j*s+i]=q;
      icon_mask[idx][slot][j*s+i]=q?255:0;
    }
    icon_cached[idx][slot]=1;
  }
  for(int j=0;j<s;j++)for(int i=0;i<s;i++){
    if(!icon_mask[idx][slot][j*s+i])continue;
    int x=cx-s/2+i,y=cy-s/2+j;
    if(x>=0&&x<W&&y>=0&&y<H)c->p[y*W+x]=icon_cache[idx][slot][j*s+i];
  }
  if(a->badge>0){
    char b[8]; snprintf(b,sizeof b,"%d",a->badge);
    circle(c,cx+s/2-6,cy-s/2+6,s/5,RGB(235,45,60),255);
    ring(c,cx+s/2-6,cy-s/2+6,s/5,3,RGB(255,255,255),200);
    text_c(c,cx+s/2-6,cy-s/2-2,b,2,RGB(255,255,255),255,1);
  }
}
static void status_bar(Canvas*c){
  text(c,28,18,clock_str,2,fg(),255,1);
  for(int i=0;i<4;i++)circle(c,470+i*18,30,5,fg(),i<3?255:90);
  /* bateria (real via sysfs se houver; senao estimada, ver widget) */
  int bp=battery_percent();
  rrect(c,552,18,52,24,6,fg(),70);
  rrect(c,556,22,44*bp/100,16,4,bp<=20?RGB(240,80,80):RGB(90,220,130),255);
  rect(c,606,25,5,10,fg(),160);
}
static void home_bar(Canvas*c){rrect(c,W/2-70,H-26,140,7,3,fg(),200);}

static void draw_lock(Canvas*c){
  draw_wallpaper(c); status_bar(c);
  /* relogio grande personalizavel: toque no relogio ou tecla C troca
   * o estilo; escala vem do tema (--clock-scale sobrescreve). */
  if(lock_clock_style==1){
    text(c,44,74,date_str,3,fg(),235,1);
    text(c,40,122,clock_str,theme.clock_scale+2,fg(),255,1);
    text(c,48,122+7*(theme.clock_scale+2)+18,device_name,2,fg2(),230,0);
  }else if(lock_clock_style==2){
    ring(c,W/2,196,150,6,accent_dyn,220);
    text_c(c,W/2,66,date_str,3,fg(),235,1);
    text_c(c,W/2,150,clock_str,theme.clock_scale,accent_dyn,255,1);
    text_c(c,W/2,150+7*theme.clock_scale+16,device_name,2,fg2(),230,0);
  }else{
    text_c(c,W/2,74,date_str,3,fg(),235,1);
    text_c(c,W/2,122,clock_str,theme.clock_scale,fg(),255,1);
    text_c(c,W/2,122+7*theme.clock_scale+16,device_name,2,fg2(),230,0);
  }
  if(night_active)text_c(c,W/2,300,"MODO NOTURNO ATIVO",2,accent_dyn,255,1);
  /* notificacoes vivas (fila do sistema; toque abre o app) */
  int ny=336;
  if(!n_notifs){
    frosted(c,110,ny,420,82,36,120);
    circle(c,158,ny+41,14,accent_dyn,255);
    text(c,188,ny+18,"SEM NOTIFICACOES",3,fg(),255,1);
    text(c,188,ny+50,"LUZOS",2,fg2(),255,0);
  }
  for(int i=0;i<n_notifs&&i<3;i++){
    int y=ny+i*104;
    frosted(c,36,y,W-72,92,28,i==notif_sel?190:125);
    if(i==notif_sel){rect(c,52,y+2,W-104,4,accent_dyn,255);
                     rect(c,52,y+86,W-104,4,accent_dyn,255);}
    draw_icon(c,92,y+46,64,&apps[notifs[i].app]);
    text(c,140,y+14,notifs[i].title,2,fg(),255,1);
    text(c,140,y+48,notifs[i].body,2,fg2(),255,0);
  }
  if(n_notifs>3){char more[32];snprintf(more,sizeof more,"+%d NOTIFICACOES",n_notifs-3);
    text_c(c,W/2,ny+3*104,more,2,fg2(),255,0);}
  /* atalhos: lanterna (tela branca) e Fotos (sem driver de camera) */
  frosted(c,64,796,92,92,46,110); frosted(c,W-156,796,92,92,46,110);
  circle(c,110,842,16,RGB(255,220,120),255); rect(c,104,812,12,16,fg(),255);
  ring(c,W-110,842,20,6,fg(),255); circle(c,W-110,842,8,fg(),255);
  text_c(c,110,896,"LANTERNA",1,fg(),220,0);
  text_c(c,W-110,896,"FOTOS",1,fg(),220,0);
  text_c(c,W/2,902,"HOME P/ DESBLOQUEAR",2,fg(),210,0);
  home_bar(c);
}
static void ad_rect(void*c,int x,int y,int w,int h,uint32_t col);
static void ad_text(void*c,int x,int y,const char*s,int sc,uint32_t col);
static void draw_home(Canvas*c){
  draw_wallpaper(c); status_bar(c);
  /* widgets v6: relogio (largo) + bateria + musica. Toque abre o
   * app relacionado. Blur fraco cacheado (frosted), sem alocacao. */
  frosted(c,36,60,W-72,118,32,105);
  text(c,60,78,clock_str,8,fg(),255,1);
  text(c,60,142,date_str,2,fg2(),255,0);
  if(night_active)text(c,W-60-text_w("NOTURNO",2),82,"NOTURNO",2,accent_dyn,255,1);
  text(c,W-60-text_w(device_name,2),118,device_name,2,fg2(),255,0);
  /* bateria */
  int bp=battery_percent();
  frosted(c,36,190,272,96,28,105);
  ring(c,96,238,34,9,bp<=20?RGB(240,80,80):RGB(90,220,130),255);
  char bb[16]; snprintf(bb,sizeof bb,"%d%%",bp);
  text_c(c,96,226,bb,2,fg(),255,1);
  text(c,148,212,"BATERIA",2,fg(),255,1);
  text(c,148,242,battery_real||battery_override>=0?"DO SISTEMA":"ESTIMADA",2,fg2(),255,0);
  /* musica */
  frosted(c,324,190,280,96,28,105);
  circle(c,378,238,32,RGB(30,215,96),255);
  circle(c,378,238,13,RGB(16,20,18),255);
  text(c,424,206,music_playing?"TOCANDO":"MUSICA",2,fg(),255,1);
  text(c,424,234,music_playing?"FAIXA DE TESTE":"NADA TOCANDO",1,fg2(),255,0);
  text(c,424,256,music_playing?"||":" >",3,accent_dyn,255,1);
  /* poucos favoritos grandes (ver home_favs); o resto vive na gaveta */
  for(int i=0;i<NHOME_FAV;i++){
    int a=home_favs[i];
    int cx=HOME_GX+(i%HOME_COLS)*HOME_DX, cy=HOME_GY+(i/HOME_COLS)*HOME_DY;
    draw_icon(c,cx,cy,HOME_ICON,&apps[a]);
    if(i==home_sel)ring(c,cx,cy,HOME_ICON/2+7,5,RGB(255,255,255),230);
    text_c(c,cx,cy+66,apps[a].name,2,fg(),255,1);
  }
  /* dica da gaveta */
  frosted(c,120,716,400,52,26,100);
  text_c(c,W/2,732,"^  TODOS OS APPS",2,fg(),255,1);
  /* dock frosted: 3 apps + botao da gaveta */
  frosted(c,28,812,W-56,122,40,115);
  for(int i=0;i<3;i++)draw_icon(c,104+i*144,873,96,&apps[dock_apps[i]]);
  {int cx=104+3*144,cy=873;
   rrect(c,cx-48,cy-48,96,96,24,RGB(38,40,48),255);
   ring(c,cx,cy,46,2,RGB(255,255,255),36);
   for(int r=0;r<3;r++)for(int k=0;k<3;k++)
     circle(c,cx-24+k*24,cy-24+r*24,8,accent_dyn,255);
  }
  home_bar(c);
}
/* ---------- gaveta de apps com pesquisa ---------- */
/* Filtro por nome: substring sem caixa e sem pontuacao, entao
 * "wifi" acha "Wi-Fi" e "cal" acha "Calculadora". */
static void norm_name(const char*in,char*out,int cap){
  int n=0;
  for(int i=0;in[i]&&n<cap-1;i++)
    if(isalnum((unsigned char)in[i]))out[n++]=tolower((unsigned char)in[i]);
  out[n]=0;
}
static int drawer_results(int*out){
  char q[40]; norm_name(drawer_query,q,sizeof q);
  int n=0;
  for(int i=0;i<NAPPS;i++){
    char nm[40]; norm_name(apps[i].name,nm,sizeof nm);
    if(!q[0]||strstr(nm,q))out[n++]=i;
  }
  return n;
}
static void drawer_query_add(int ch){
  size_t len=strlen(drawer_query);
  if(ch==127){if(len)drawer_query[len-1]=0;}
  else if(ch>=32&&ch<127&&len<sizeof drawer_query-1){
    drawer_query[len]=(char)ch;drawer_query[len+1]=0;}
  drawer_sel=0;
}
static void draw_drawer(Canvas*c){
  draw_wallpaper(c);
  rect(c,0,0,W,H,effective_dark()?RGB(10,12,22):RGB(240,242,248),
       effective_dark()?110:80);
  status_bar(c);
  /* barra de pesquisa */
  frosted(c,36,62,W-72,72,36,drawer_kb?185:130);
  ring(c,84,98,15,5,fg2(),255);
  line(c,95,109,108,122,6,fg2(),255);
  if(drawer_query[0]){
    text(c,128,84,drawer_query,3,fg(),255,1);
    if(drawer_kb)rect(c,132+text_w(drawer_query,3),84,4,28,accent_dyn,255);
    text_c(c,W-76,84,"X",3,fg2(),255,1); /* limpar */
  }else
    text(c,128,84,"Pesquisar apps",3,fg2(),255,0);
  int res[NAPPS],n=drawer_results(res);
  if(drawer_sel>=n)drawer_sel=n?n-1:0;
  if(!n)text_c(c,W/2,300,"NENHUM APP COM ESSE NOME",2,fg2(),255,1);
  if(drawer_kb){
    /* com teclado: resultados em lista (cabe acima do teclado) */
    int first=drawer_sel-4; if(first<0)first=0;
    for(int vi=0;vi<5&&first+vi<n;vi++){
      int a=res[first+vi],y=162+vi*72;
      if(first+vi==drawer_sel)frosted(c,36,y-6,W-72,68,24,160);
      draw_icon(c,84,y+28,56,&apps[a]);
      text(c,132,y+14,apps[a].name,3,fg(),255,1);
    }
    term_ensure();
    TermDraw d={c,ad_rect,ad_text,NULL};
    TermPalette pal=term_palette_default();
    term_kb_draw(&term,&d,&pal,-1);
  }else{
    /* sem teclado: grade com todos os resultados */
    for(int i=0;i<n;i++){
      int a=res[i];
      int cx=DRAWER_GX+(i%DRAWER_COLS)*DRAWER_DX;
      int cy=DRAWER_GY+(i/DRAWER_COLS)*DRAWER_DY;
      draw_icon(c,cx,cy,DRAWER_ICON,&apps[a]);
      if(i==drawer_sel)ring(c,cx,cy,DRAWER_ICON/2+6,5,RGB(255,255,255),230);
      int ls=(a11y_large_font&&(int)strlen(apps[a].name)>8)?1:2;
      text_c(c,cx,cy+42,apps[a].name,ls,fg(),255,1);
    }
    text_c(c,W/2,852,"TOQUE NA PESQUISA P/ DIGITAR",2,fg2(),255,0);
    text_c(c,W/2,884,"DESLIZE P/ BAIXO P/ VOLTAR",2,fg2(),255,0);
  }
  home_bar(c);
}
static void app_row(Canvas*c,int y,const char*label,const char*value,int on){
  frosted(c,36,y,W-72,76,24,100);
  text(c,64,y+24,label,3,fg(),255,0);
  if(value)text(c,W-64-text_w(value,2),y+28,value,2,fg2(),255,0);
  if(on>=0){ /* interruptor */
    rrect(c,W-128,y+20,64,36,18,on?RGB(70,210,120):RGB(120,124,140),255);
    circle(c,on?W-82:W-110,y+38,14,RGB(255,255,255),255);
  }
}
static void ad_rect(void*c,int x,int y,int w,int h,uint32_t col){rrect((Canvas*)c,x,y,w,h,8,col,255);}
static void ad_text(void*c,int x,int y,const char*s,int sc,uint32_t col){text((Canvas*)c,x,y,s,sc,col,255,0);}
static void draw_terminal(Canvas*c){
  term_ensure();
  TermDraw d={c,ad_rect,ad_text,NULL};
  TermPalette pal=term_palette_default();
  term_draw(&term,&d,&pal,1,1);
  term_kb_draw(&term,&d,&pal,-1);
}
static int wifi_on,bt_on,flash_on,brightness,overlay; /* inicializados na secao gestos */
/* Ajustes v6: lista navegavel (setas/Volume + Enter/Home, ou toque).
 * Indice estavel p/ handle_key/touch. */
#define NSETTINGS 9
static const char*setting_label(int i){
  static const char*l[NSETTINGS]={"Wi-Fi","Bluetooth","Tema","Modo escuro",
    "Noturno auto","Fonte maior","Contraste alto","Relogio bloqueio","Lanterna tela"};
  return l[i];
}
static void draw_app(Canvas*c){
  draw_wallpaper(c);
  /* veu para legibilidade */
  rect(c,0,0,W,H,effective_dark()?RGB(10,12,22):RGB(240,242,248),effective_dark()?120:90);
  status_bar(c);
  const App*a=&apps[cur_app];
  if(a->icon==IC_TERM){draw_terminal(c);home_bar(c);return;}
  draw_icon(c,84,128,84,a);
  text(c,148,104,a->name,5,fg(),255,1);
  text(c,148,150,"LUZOS",2,fg2(),255,0);
  text(c,36,210,"< ESC VOLTAR",2,accent_dyn,255,1);
  switch(a->icon){
  case IC_GEAR: {
    char nightv[40],clockv[24];
    snprintf(nightv,sizeof nightv,"%02dH-%02dH %s",night_start_h,night_end_h,
             night_active?"ATIVO":"");
    snprintf(clockv,sizeof clockv,"%s",lock_clock_style==0?"CENTRO":
             lock_clock_style==1?"ESQUERDA":"DESTAQUE");
    const char*vals[NSETTINGS]={"EM PROVA","SEM FIRMWARE",theme.name,"",
      nightv,"","",clockv,"TELA BRANCA"};
    int ons[NSETTINGS]={wifi_on,bt_on,-1,theme.dark,night_auto,
      a11y_large_font,a11y_high_contrast,-1,flash_on};
    for(int i=0;i<NSETTINGS;i++){
      int y=238+i*68;
      frosted(c,36,y,W-72,60,22,i==settings_sel?185:100);
      if(i==settings_sel){rect(c,52,y+2,W-104,4,accent_dyn,255);
                          rect(c,52,y+54,W-104,4,accent_dyn,255);}
      text(c,60,y+18,setting_label(i),2,fg(),255,0);
      if(vals[i][0]&&ons[i]<0)
        text(c,W-60-text_w(vals[i],2),y+20,vals[i],2,fg2(),255,0);
      else if(vals[i][0])
        text(c,W-140-text_w(vals[i],2),y+20,vals[i],2,fg2(),255,0);
      if(ons[i]>=0){
        rrect(c,W-124,y+13,64,34,17,ons[i]?RGB(70,210,120):RGB(120,124,140),255);
        circle(c,ons[i]?W-78:W-106,y+30,13,RGB(255,255,255),255);
      }
    }
    text_c(c,W/2,866,"SETAS/VOLUME + ENTER/HOME ALTERA",2,fg2(),255,0);
    break; }
  case IC_SYS: {
    frosted(c,36,252,W-72,430,28,110);
    text(c,64,274,"SOBRE O APARELHO",2,accent_dyn,255,1);
    char kver[64]="6.17";
    {FILE*kf=fopen("/proc/sys/kernel/osrelease","r");
     if(kf){if(fgets(kver,sizeof kver,kf))kver[strcspn(kver,"\n")]=0;fclose(kf);}}
    char batv[32]; snprintf(batv,sizeof batv,"%d%%%s",battery_percent(),
                            battery_real?"":" (estimada)");
    const char*rows[][2]={
      {"Nome",device_name},
      {"Sistema","LuzOS 0.8 (UI v6)"},
      {"Aparelho","iPod touch 4 (n81ap)"},
      {"Chip","Apple A4 (S5L8930)"},
      {"Memoria","256 MB"},
      {"Armazenamento","32 GB"},
      {"Base","Alpine Linux ARMv7"},
      {"Bateria",batv},
      {"Noturno",night_active?"Ativo agora":"Inativo agora"},
    };
    for(int i=0;i<9;i++){
      int y=312+i*38;
      text(c,64,y,rows[i][0],2,fg2(),255,0);
      text(c,W-64-text_w(rows[i][1],2),y,rows[i][1],2,fg(),255,1);
    }
    char kl[96]; snprintf(kl,sizeof kl,"Kernel %s",kver);
    text(c,64,312+9*38,kl,2,fg2(),255,0);
    text_c(c,W/2,740,"TOUCH/WI-FI EM PROVA NO APARELHO",2,fg2(),255,0);
    break; }
  case IC_MUSIC:
    frosted(c,120,270,400,400,40,90);
    circle(c,320,470,130,mixc(a->glyph,accent_dyn,60),255);
    circle(c,320,470,46,RGB(20,20,28),255);
    text_c(c,320,712,music_playing?"FAIXA DE TESTE":"NADA TOCANDO",4,fg(),255,1);
    text_c(c,320,762,"ENTER PLAY/PAUSA - SEM AUDIO AINDA",2,fg2(),255,0);
    rrect(c,90,812,460,10,5,fg(),70); rrect(c,90,812,180,10,5,accent_dyn,255);
    text_c(c,320,848,"<  ||  >",5,fg(),255,1);
    break;
  case IC_TERM:
    draw_terminal(c);
    break;
  case IC_SPOT: {
    const char*tabs[]={"CONECTAR","TOCANDO","DOWNLOADS"};
    for(int i=0;i<3;i++){
      frosted(c,36+i*196,252,180,64,24,i==spot_tab?170:95);
      text_c(c,36+i*196+90,272,tabs[i],2,i==spot_tab?fg():fg2(),255,1);
    }
    text_c(c,320,336,"SETAS TROCAM DE ABA",2,fg2(),255,0);
    if(spot_tab==0){
      circle(c,320,470,92,RGB(30,215,96),255);
      for(int r=1;r<=3;r++)ring(c,320,470,r*26,7,RGB(10,20,14),255);
      text_c(c,320,600,"SPOTIFY CONNECT",4,fg(),255,1);
      text_c(c,320,652,"CONTA PREMIUM NECESSARIA",2,fg2(),255,0);
      text_c(c,320,692,"ENTRE PELO FLUXO OFICIAL",2,fg2(),255,0);
      text_c(c,320,726,"SEM SENHA NESTE APP",2,fg2(),255,0);
      frosted(c,120,780,400,76,36,140);
      text_c(c,320,806,"AGUARDANDO WI-FI E AUDIO",2,fg(),255,1);
    }else if(spot_tab==1){
      frosted(c,120,380,400,340,40,90);
      circle(c,320,540,110,RGB(30,215,96),255);
      circle(c,320,540,42,RGB(16,20,18),255);
      text_c(c,320,762,"NADA TOCANDO",4,fg(),255,1);
      text_c(c,320,810,"MOTOR LIBRESPOT EM INTEGRACAO",2,fg2(),255,0);
      text_c(c,320,848,"<  ||  >",5,fg(),255,1);
    }else{
      app_row(c,380,"Downloads Premium","0 ITENS",-1);
      app_row(c,464,"Cache offline","LOCAL",-1);
      text_c(c,320,600,"DOWNLOAD = CACHE OFFLINE",3,fg(),255,1);
      text_c(c,320,650,"DENTRO DO APP, NAO E",2,fg2(),255,0);
      text_c(c,320,684,"ARQUIVO EXPORTAVEL",2,fg2(),255,0);
      text_c(c,320,740,"REQUER PREMIUM E WI-FI",2,fg2(),255,0);
    }
    break; }
  case IC_WEB:
    frosted(c,36,270,W-72,72,36,120);
    text(c,72,294,"exemplo.local",3,fg2(),255,0);
    text_c(c,320,430,"NAVEGADOR LEVE",5,fg(),255,1);
    text_c(c,320,500,"PLACEHOLDER HONESTO",3,fg2(),255,0);
    text_c(c,320,556,"SEM REDE AINDA: FALTA",2,fg2(),255,0);
    text_c(c,320,590,"O DRIVER WI-FI FUNCIONAR",2,fg2(),255,0);
    break;
  case IC_THEME: {
    text_c(c,320,250,"ESCOLHA UM TEMA",3,fg2(),255,0);
    if(n_themes==0)
      text_c(c,320,420,"NENHUM TEMA .JSON EM",3,fg(),255,1);
    int vis=5, first=theme_sel-2;
    if(first>n_themes-vis)first=n_themes-vis;
    if(first<0)first=0;
    for(int vi=0;vi<vis&&first+vi<n_themes;vi++){
      int i=first+vi, y=292+vi*88;
      ThemeEntry*te=&theme_list[i];
      frosted(c,36,y,W-72,76,24,i==theme_sel?165:95);
      if(i==theme_sel){ /* moldura de selecao */
        rect(c,52,y+2,W-104,4,accent_dyn,255);
        rect(c,52,y+70,W-104,4,accent_dyn,255);
        rect(c,38,y+16,4,44,accent_dyn,255);
        rect(c,W-42,y+16,4,44,accent_dyn,255);
        text(c,56,y+24,">",3,accent_dyn,255,1);
      }
      px cols[4]={te->bg1,te->bg2,te->bg3,te->accent?te->accent:te->bg3};
      for(int k=0;k<4;k++){circle(c,104+k*36,y+38,15,cols[k],255);ring(c,104+k*36,y+38,15,2,fg(),140);}
      text(c,256,y+24,te->name,3,fg(),255,1);
      if(i==theme_cur_idx)text(c,W-64-text_w("ATUAL",2),y+28,"ATUAL",2,accent_dyn,255,1);
    }
    /* wallpaper vigente; W/Tab alterna gerado <-> arquivos .ppm */
    frosted(c,36,744,W-72,76,24,95);
    text(c,64,762,"Wallpaper",3,fg(),255,0);
    text(c,64,796,"W TROCA",2,fg2(),255,0);
    {
      const char*wn=wallpaper_cur_name;
      int wdt=text_w(wn,2);
      text(c,W-64-wdt,774,wn,2,fg2(),255,0);
    }
    text_c(c,320,846,"SETAS ESCOLHEM - ENTER APLICA",2,fg(),255,0);
    text_c(c,320,878,"ESC VOLTA - SEM REINICIAR",2,fg2(),255,0);
    break; }
  case IC_CALC: case IC_READER: case IC_SNAKE: case IC_BLOCKS:
  case IC_RECORDER: case IC_NOTES: case IC_CLOCK: case IC_FILES:
    v8_draw(c,a->icon);
    break;
  default:
    text_c(c,320,420,a->name,6,fg(),255,1);
    text_c(c,320,510,"TELA DE TESTE",3,fg2(),255,0);
    text_c(c,320,566,"CONTEUDO REAL DEPENDE",2,fg2(),255,0);
    text_c(c,320,600,"DOS DRIVERS E DO SISTEMA",2,fg2(),255,0);
    break;
  }
  home_bar(c);
}

/* ---------- boas-vindas (primeira abertura) + lanterna + config ----------
 * Primeira abertura = sem "welcomed=1" no arquivo de config
 * (LUZOS_CONFIG ou luzos-v6.cfg; no initramfs RAM-only ele nao
 * sobrevive ao reboot ate haver rootfs persistente -- honesto).
 * Wi-Fi aqui NAO lista redes falsas: driver ainda em prova. */
static const char*name_presets[]={"Meu iPod","LuzOS","iPod Touch","Meu LuzOS"};
#define NNAME_PRESETS 4
static int name_preset_sel=0;
static void save_config(void){
  if(!config_enabled)return;
  FILE*f=fopen(config_path,"w"); if(!f)return;
  fprintf(f,"welcomed=%d\ndevice_name=%s\nnight_auto=%d\nnight_start=%d\n"
            "night_end=%d\nlarge_font=%d\nhigh_contrast=%d\nlock_style=%d\n"
            "theme_path=%s\n",
    welcomed,device_name,night_auto,night_start_h,night_end_h,
    a11y_large_font,a11y_high_contrast,lock_clock_style,theme_path_cur);
  fclose(f);
}
static void load_config(void){
  FILE*f=fopen(config_path,"r"); if(!f)return;
  char line[600];
  while(fgets(line,sizeof line,f)){
    char*eq=strchr(line,'='); if(!eq)continue; *eq=0;
    char*v=eq+1; v[strcspn(v,"\r\n")]=0;
    if(!strcmp(line,"welcomed"))welcomed=atoi(v);
    else if(!strcmp(line,"device_name")&&v[0])snprintf(device_name,sizeof device_name,"%s",v);
    else if(!strcmp(line,"night_auto"))night_auto=atoi(v);
    else if(!strcmp(line,"night_start"))night_start_h=clampi(atoi(v),0,23);
    else if(!strcmp(line,"night_end"))night_end_h=clampi(atoi(v),0,23);
    else if(!strcmp(line,"large_font"))a11y_large_font=atoi(v);
    else if(!strcmp(line,"high_contrast"))a11y_high_contrast=atoi(v);
    else if(!strcmp(line,"lock_style"))lock_clock_style=clampi(atoi(v),0,2);
    else if(!strcmp(line,"theme_path"))snprintf(saved_theme_path,sizeof saved_theme_path,"%s",v);
  }
  fclose(f);
}
static void welcome_finish(void){
  welcomed=1; save_config(); screen=SCR_LOCK;
  push_notification(11,"LUZOS","BEM-VINDO! TOQUE EM PROVA");
  toast("CONFIGURACAO SALVA");
}
static void welcome_next(void){
  if(welcome_step<3){welcome_step++;welcome_sel=0;
    if(welcome_step==2&&theme_cur_idx>=0)welcome_sel=theme_cur_idx;}
  else welcome_finish();
}
static void draw_welcome(Canvas*c){
  draw_wallpaper(c); status_bar(c);
  text_c(c,W/2,64,"LUZOS",3,accent_dyn,255,1);
  for(int i=0;i<4;i++)circle(c,W/2-36+i*24,116,7,fg(),i==welcome_step?255:90);
  text(c,W-150,58,"PULAR >",2,fg2(),255,0);
  if(welcome_step==0){
    text_c(c,W/2,210,"OLA!",11,fg(),255,1);
    text_c(c,W/2,330,"BEM-VINDO AO LUZOS",4,fg(),255,1);
    text_c(c,W/2,420,"LINUX NO SEU IPOD TOUCH 4",2,fg2(),255,0);
    text_c(c,W/2,470,"VAMOS AJUSTAR WI-FI, TEMA",2,fg2(),255,0);
    text_c(c,W/2,506,"E O NOME DO APARELHO",2,fg2(),255,0);
    frosted(c,70,580,W-140,110,28,110);
    text_c(c,W/2,606,"TOUCH E WI-FI AINDA EM PROVA",2,fg(),255,1);
    text_c(c,W/2,642,"BOTAO HOME TAMBEM NAVEGA",2,fg2(),255,0);
  }else if(welcome_step==1){
    text_c(c,W/2,180,"WI-FI",7,fg(),255,1);
    frosted(c,50,300,W-100,150,28,115);
    text_c(c,W/2,332,"NENHUMA REDE AINDA",3,fg(),255,1);
    text_c(c,W/2,380,"DRIVER WI-FI EM PROVA",2,fg2(),255,0);
    text_c(c,W/2,412,"SEM REDES FALSAS AQUI",2,fg2(),255,0);
    frosted(c,50,486,W-100,92,28,115);
    text(c,84,518,"Wi-Fi (visual)",3,fg(),255,0);
    rrect(c,W-170,514,76,40,20,wifi_on?RGB(70,210,120):RGB(120,124,140),255);
    circle(c,wifi_on?W-114:W-150,534,16,RGB(255,255,255),255);
    text_c(c,W/2,630,"SETAS LIGAM/DESLIGAM",2,fg2(),255,0);
    text_c(c,W/2,664,"A REDE REAL VEM COM O DRIVER",2,fg2(),255,0);
  }else if(welcome_step==2){
    text_c(c,W/2,168,"TEMA",7,fg(),255,1);
    if(!n_themes)text_c(c,W/2,400,"NENHUM TEMA ENCONTRADO",3,fg(),255,1);
    int vis=5,first=welcome_sel-2;
    if(first>n_themes-vis)first=n_themes-vis;
    if(first<0)first=0;
    for(int vi=0;vi<vis&&first+vi<n_themes;vi++){
      int i=first+vi,y=272+vi*88; ThemeEntry*te=&theme_list[i];
      frosted(c,50,y,W-100,76,24,i==welcome_sel?175:95);
      if(i==welcome_sel){rect(c,66,y+2,W-132,4,accent_dyn,255);
                         rect(c,66,y+70,W-132,4,accent_dyn,255);}
      px cols[4]={te->bg1,te->bg2,te->bg3,te->accent?te->accent:te->bg3};
      for(int k=0;k<4;k++){circle(c,110+k*36,y+38,15,cols[k],255);
                           ring(c,110+k*36,y+38,15,2,fg(),140);}
      text(c,268,y+24,te->name,3,fg(),255,1);
    }
    text_c(c,W/2,736,"SETAS TROCAM NA HORA",2,fg2(),255,0);
  }else{
    text_c(c,W/2,168,"NOME DO APARELHO",5,fg(),255,1);
    frosted(c,60,290,W-120,110,28,130);
    text_c(c,W/2,326,device_name,4,fg(),255,1);
    for(int i=0;i<NNAME_PRESETS;i++){
      int x=60+(i%2)*270,y=452+(i/2)*96;
      frosted(c,x,y,250,80,24,i==name_preset_sel?175:95);
      text_c(c,x+125,y+28,name_presets[i],2,fg(),255,1);
    }
    text_c(c,W/2,676,"SETAS ESCOLHEM OU DIGITE",2,fg2(),255,0);
    text_c(c,W/2,710,"APAGAR REMOVE A ULTIMA LETRA",2,fg2(),255,0);
  }
  frosted(c,110,800,420,80,40,175);
  text_c(c,W/2,828,welcome_step==0?"COMECAR":welcome_step==3?"CONCLUIR":"CONTINUAR",
         3,fg(),255,1);
  text_c(c,W/2,902,"ENTER/HOME CONTINUA - ESC PULA",2,fg2(),255,0);
  home_bar(c);
}
/* Lanterna: tela branca quente + brilho da UI no maximo. Backlight
 * real ainda nao provado; quando existir, e aqui que ele vai a 100%
 * (e volta ao valor anterior ao sair). */
static int brightness_before_flash=82;
static void open_flashlight(void){
  if(screen==SCR_FLASH)return;
  screen_before_flash=screen; brightness_before_flash=brightness;
  brightness=100; flash_on=1; screen=SCR_FLASH;
}
static void close_flashlight(void){
  brightness=brightness_before_flash; flash_on=0;
  screen=screen_before_flash;
}
static void draw_flashlight(Canvas*c){
  rect(c,0,0,W,H,RGB(255,246,230),255);
  circle(c,W/2,400,110,RGB(255,214,90),255);
  ring(c,W/2,400,150,10,RGB(240,180,60),255);
  for(int k=0;k<8;k++){double t=k*3.14159/4;
    line(c,W/2+(int)(cos(t)*175),400+(int)(sin(t)*175),
           W/2+(int)(cos(t)*215),400+(int)(sin(t)*215),10,RGB(240,180,60),255);}
  text_c(c,W/2,640,"LANTERNA",6,RGB(60,50,20),255,1);
  text_c(c,W/2,730,"TELA EM BRILHO MAXIMO DA UI",2,RGB(110,95,60),255,0);
  text_c(c,W/2,766,"BACKLIGHT REAL EM PROVA",2,RGB(110,95,60),255,0);
  text_c(c,W/2,866,"TOQUE, HOME OU POWER P/ SAIR",2,RGB(110,95,60),255,1);
  rrect(c,W/2-70,H-26,140,7,3,RGB(60,50,20),200);
}
static void render(Canvas*c);
static int do_screenshot_now(void); /* definida apos render() */
/* Teclas: setas 'A'(cima)'B'(baixo)'C'(dir)'D'(esq), Enter, Esc, q.
 * No app Temas: setas escolhem, Enter aplica na hora (paleta, wallpaper
 * e blur refeitos sem reiniciar), W/Tab troca o wallpaper, Esc volta.
 * Retorna 0 para sair. Usado pelo loop fb e por --keys no host. */
/* Botoes fisicos (funcoes verdadeiras):
 *  Power  = bloquear (tela preta/sleep da UI) / acordar p/ lock.
 *  Home   = acordar, desbloquear, ou voltar p/ tela inicial.
 *  Volume = volume + HUD, EXCETO em listas (grade da home e app
 *           Temas), onde navega a selecao (sem touch ainda, e o
 *           unico jeito de navegar no aparelho; setas evdev/stdin
 *           continuam valendo). No app Musica, volume de verdade.
 * Teclas internas: 'H' Home, 'P' Power, '+'/'-' Volume. */
static void setting_activate(int i){
  switch(i){
  case 0: wifi_on=!wifi_on; toast(wifi_on?"WI-FI LIGADO (VISUAL)":"WI-FI DESLIGADO"); break;
  case 1: bt_on=!bt_on; toast(bt_on?"BLUETOOTH LIGADO (VISUAL)":"BLUETOOTH DESLIGADO"); break;
  case 2: cur_app=10; selected=10; screen=SCR_APP;
          if(theme_cur_idx>=0)theme_sel=theme_cur_idx;
          return;
  case 3: theme.dark=!theme.dark; break;
  case 4: night_auto=!night_auto; update_night_mode();
          toast(night_auto?"NOTURNO AUTO LIGADO":"NOTURNO AUTO DESLIGADO"); break;
  case 5: a11y_large_font=!a11y_large_font; break;
  case 6: a11y_high_contrast=!a11y_high_contrast; break;
  case 7: lock_clock_style=(lock_clock_style+1)%3; break;
  case 8: open_flashlight(); return;
  }
  save_config();
}
/* Captura Power+Volume: os dois botoes em ate 700 ms (qualquer ordem)
 * restauram o estado anterior ao primeiro botao e salvam PNG/PPM. */
typedef struct{int screen,selected,theme_sel,settings_sel,volume,overlay;} BtnSnap;
static BtnSnap snap_before_btn; static int last_btn=0; static long last_btn_ms=0;
static int handle_key(int key){
  if(key=='q'&&screen!=SCR_WELCOME&&screen!=SCR_DRAWER)return 0;
  long now=now_ms();
  int is_btn=(key=='P'||key=='+'||key=='-');
  if(is_btn&&last_btn&&key!=last_btn&&now-last_btn_ms<=700&&
     (key=='P'||last_btn=='P')){
    screen=snap_before_btn.screen; selected=snap_before_btn.selected;
    theme_sel=snap_before_btn.theme_sel; settings_sel=snap_before_btn.settings_sel;
    volume=snap_before_btn.volume; overlay=snap_before_btn.overlay;
    last_btn=0; do_screenshot_now(); return 1;
  }
  if(is_btn){
    snap_before_btn=(BtnSnap){screen,selected,theme_sel,settings_sel,volume,overlay};
    last_btn=key; last_btn_ms=now;
  }
  if(screen==SCR_FLASH){
    if(key=='P'||key=='H'||key==27||key=='\n'||key=='\r'){close_flashlight();return 1;}
    if(key=='+'||key=='-'){volume=clampi(volume+(key=='+'?6:-6),0,100);
      hud_until_ms=now+1400;}
    return 1;
  }
  if(screen==SCR_WELCOME&&key!='P'){
    if(key==27){welcome_finish();return 1;}
    if(key=='H'||key=='\n'||key=='\r'){welcome_next();return 1;}
    int dir=(key=='B'||key=='C'||key=='+')?1:(key=='A'||key=='D'||key=='-')?-1:0;
    if(dir){
      if(welcome_step==1)wifi_on=dir>0;
      else if(welcome_step==2&&n_themes){
        welcome_sel=(welcome_sel+dir+n_themes)%n_themes;
        apply_theme_index(welcome_sel);
      }else if(welcome_step==3){
        name_preset_sel=(name_preset_sel+dir+NNAME_PRESETS)%NNAME_PRESETS;
        snprintf(device_name,sizeof device_name,"%s",name_presets[name_preset_sel]);
      }
      return 1;
    }
    if(welcome_step==3){
      size_t len=strlen(device_name);
      if(key==127&&len)device_name[len-1]=0;
      else if(key>=32&&key<127&&len<sizeof device_name-1){
        device_name[len]=(char)key; device_name[len+1]=0;}
    }
    return 1;
  }
  if(key=='P'){
    if(screen==SCR_SLEEP)screen=screen_before_sleep;
    else{screen_before_sleep=screen;screen=SCR_SLEEP;}
    return 1;
  }
  if(screen==SCR_SLEEP){
    if(key=='H'||key=='\n'||key=='\r')
      screen=(screen_before_sleep==SCR_WELCOME)?SCR_WELCOME:SCR_LOCK;
    return 1;
  }
  if(key=='H'){
    if(screen==SCR_APP&&apps[cur_app].icon==IC_GEAR)setting_activate(settings_sel);
    else if(screen==SCR_LOCK||screen==SCR_APP||screen==SCR_DRAWER){
      screen=SCR_HOME;drawer_kb=0;}
    return 1;
  }
  if(screen==SCR_DRAWER){
    int res[NAPPS],n=drawer_results(res);
    if(key==27){if(drawer_kb)drawer_kb=0;else screen=SCR_HOME;}
    else if(key=='\n'||key=='\r'){if(n){int a=res[drawer_sel];
      cur_app=a;selected=a;screen=SCR_APP;drawer_kb=0;push_recent(a);
      if(apps[a].icon==IC_THEME&&theme_cur_idx>=0)theme_sel=theme_cur_idx;}}
    else if(key=='	')drawer_kb=!drawer_kb;
    else if(key=='+'||key=='-'){if(n)drawer_sel=(drawer_sel+(key=='+'?1:n-1))%n;}
    else if(key=='C'){if(n)drawer_sel=(drawer_sel+1)%n;}
    else if(key=='D'){if(n)drawer_sel=(drawer_sel+n-1)%n;}
    else if(key=='B'){if(n)drawer_sel=(drawer_sel+(drawer_kb?1:DRAWER_COLS))%n;}
    else if(key=='A'){if(n)drawer_sel=(drawer_sel+n-(drawer_kb?1:DRAWER_COLS))%n;}
    else if(key==127)drawer_query_add(127);
    else if(key>=32&&key<127){drawer_kb=1;drawer_query_add(key);}
    return 1;
  }
  if(screen==SCR_APP&&apps[cur_app].icon==IC_TERM&&key!='+'&&key!='-'){
    term_ensure();
    if(key==27){screen=SCR_HOME;return 1;}
    if(key=='A')term_input_key(&term,TERM_KEY_HIST_UP,0);
    else if(key=='B')term_input_key(&term,TERM_KEY_HIST_DOWN,0);
    else if(key=='C')term_input_key(&term,TERM_KEY_RIGHT,0);
    else if(key=='D')term_input_key(&term,TERM_KEY_LEFT,0);
    else term_input_char(&term,key);
    return 1;
  }
  if(screen==SCR_APP&&v8_is_app(apps[cur_app].icon)){
    if(key==27){screen=SCR_HOME;return 1;}
    v8_key(apps[cur_app].icon,key,now); return 1;
  }
  if((key=='f'||key=='F')){open_flashlight();return 1;}
  if(key=='+'||key=='-'){
    int in_list=(screen==SCR_HOME)||
      (screen==SCR_APP&&(apps[cur_app].icon==IC_THEME||apps[cur_app].icon==IC_GEAR));
    if(in_list){
      if(screen==SCR_HOME){home_sel=(home_sel+(key=='+'?1:NHOME_FAV-1))%NHOME_FAV;
        selected=home_favs[home_sel];}
      else if(apps[cur_app].icon==IC_GEAR)
        settings_sel=(settings_sel+(key=='+'?1:NSETTINGS-1))%NSETTINGS;
      else if(n_themes)
        theme_sel=(theme_sel+(key=='+'?1:n_themes-1))%n_themes;
    }else{
      volume=clampi(volume+(key=='+'?6:-6),0,100);
      hud_until_ms=now_ms()+1400;
    }
    return 1;
  }
  if(screen==SCR_LOCK){
    if(key=='A'||key=='B'){
      if(n_notifs)notif_sel=clampi(notif_sel+(key=='B'?1:-1),0,
                                    (n_notifs<3?n_notifs:3)-1);
    }else if(key=='C'||key=='D'||key=='l'||key=='L'){
      lock_clock_style=(lock_clock_style+(key=='D'?2:1))%3; save_config();
    }else if(key=='\n'||key=='\r'){
      if(notif_sel>=0&&notif_sel<n_notifs){
        cur_app=notifs[notif_sel].app;selected=cur_app;screen=SCR_APP;
        push_recent(cur_app);remove_notification(notif_sel);
      }else screen=SCR_HOME;
    }else if(key==' ')screen=SCR_HOME;
  }else if(screen==SCR_HOME){
    if(key=='C')home_sel=(home_sel+1)%NHOME_FAV;
    else if(key=='D')home_sel=(home_sel+NHOME_FAV-1)%NHOME_FAV;
    else if(key=='B')home_sel=(home_sel+HOME_COLS)%NHOME_FAV;
    else if(key=='A')home_sel=(home_sel+NHOME_FAV-HOME_COLS)%NHOME_FAV;
    else if(key=='g'||key=='G'||key=='\t')open_drawer();
    else if(key=='\n'||key=='\r'){
      cur_app=home_favs[home_sel];selected=cur_app;screen=SCR_APP;
      push_recent(cur_app);
      if(apps[cur_app].icon==IC_THEME&&theme_cur_idx>=0)theme_sel=theme_cur_idx;
    }
    else if(key==27)screen=SCR_LOCK;
    if(screen==SCR_HOME)selected=home_favs[home_sel];
  }else if(screen==SCR_APP&&apps[cur_app].icon==IC_GEAR){
    if(key=='B'||key=='C')settings_sel=(settings_sel+1)%NSETTINGS;
    else if(key=='A'||key=='D')settings_sel=(settings_sel+NSETTINGS-1)%NSETTINGS;
    else if(key=='\n'||key=='\r'||key==' ')setting_activate(settings_sel);
    else if(key==27)screen=SCR_HOME;
  }else if(screen==SCR_APP&&apps[cur_app].icon==IC_THEME){
    if(key=='B'||key=='C'){if(n_themes)theme_sel=(theme_sel+1)%n_themes;}
    else if(key=='A'||key=='D'){if(n_themes)theme_sel=(theme_sel+n_themes-1)%n_themes;}
    else if(key=='\n'||key=='\r'){apply_theme_index(theme_sel);save_config();}
    else if(key=='w'||key=='W'||key=='\t')cycle_wallpaper();
    else if(key==27)screen=SCR_HOME;
  }else if(screen==SCR_APP&&apps[cur_app].icon==IC_SPOT){
    if(key=='C'||key=='B')spot_tab=(spot_tab+1)%3;
    else if(key=='D'||key=='A')spot_tab=(spot_tab+2)%3;
    else if(key=='\n'||key=='\r'||key==' ')music_playing=!music_playing;
    else if(key==27)screen=SCR_HOME;
  }else if(screen==SCR_APP&&apps[cur_app].icon==IC_MUSIC){
    if(key=='\n'||key=='\r'||key==' ')music_playing=!music_playing;
    else if(key==27)screen=SCR_HOME;
  }else if(screen==SCR_APP&&(key==27||key=='\n'||key=='\r'))screen=SCR_HOME;
  return 1;
}

/* ---------- gestos v5 (estilo iOS atual, identidade LuzOS) ----------
 * Barra de gestos embaixo; deslizar de baixo = home; de baixo e
 * segurar = recentes; de cima = central de controle; da borda
 * esquerda = voltar; toque longo num icone = menu rapido.
 * O painel/cartao segue o dedo (drag offset); soltar completa ou
 * volta conforme limiar. Blur fraco cacheado herdado; zero alocacao
 * por frame. Touch NAO provado no aparelho ainda. */
enum{OV_NONE,OV_RECENTS,OV_CONTROL,OV_MENU};
static int overlay=OV_NONE, menu_app=0;
static int recents[8], n_recents=0;
static void push_recent(int app){
  int out[8],n=0; out[n++]=app;
  for(int i=0;i<n_recents&&n<8;i++)if(recents[i]!=app)out[n++]=recents[i];
  memcpy(recents,out,sizeof(int)*n); n_recents=n;
}
static void remove_recent(int app){
  int out[8],n=0;
  for(int i=0;i<n_recents;i++)if(recents[i]!=app)out[n++]=recents[i];
  memcpy(recents,out,sizeof(int)*n); n_recents=n;
}
static int brightness=82, wifi_on=0, bt_on=0, flash_on=0;
enum{Z_NONE,Z_BOTTOM,Z_TOP,Z_LEFT,Z_ICON,Z_CARD,Z_PANEL,Z_SLIDER,Z_TOGGLE,
     Z_SEARCH,Z_KB,Z_CLEAR};
static struct{int active,sx,sy,x,y,zone,app;long t0;int moved;} drag;
static int icon_at(int x,int y){
  if(screen==SCR_DRAWER){
    int res[NAPPS],n=drawer_results(res);
    if(drawer_kb){
      int first=drawer_sel-4; if(first<0)first=0;
      for(int vi=0;vi<5&&first+vi<n;vi++)
        if(y>156+vi*72&&y<224+vi*72)return res[first+vi];
      return -1;
    }
    for(int i=0;i<n;i++){
      int cx=DRAWER_GX+(i%DRAWER_COLS)*DRAWER_DX;
      int cy=DRAWER_GY+(i/DRAWER_COLS)*DRAWER_DY;
      if(abs(x-cx)<70&&abs(y-cy)<DRAWER_DY/2)return res[i];
    }
    return -1;
  }
  if(screen!=SCR_HOME)return -1;
  for(int i=0;i<NHOME_FAV;i++){
    int cx=HOME_GX+(i%HOME_COLS)*HOME_DX,cy=HOME_GY+(i/HOME_COLS)*HOME_DY;
    if(abs(x-cx)<72&&abs(y-cy)<HOME_DY/2)return home_favs[i];
  }
  for(int i=0;i<3;i++)if(abs(x-(104+i*144))<54&&abs(y-873)<54)return dock_apps[i];
  if(abs(x-(104+3*144))<54&&abs(y-873)<54)return -2; /* botao da gaveta */
  return -1;
}
static void open_app(int app){cur_app=app;selected=app;screen=SCR_APP;overlay=OV_NONE;drawer_kb=0;push_recent(app);}
static void gesture_home(void){
  overlay=OV_NONE;
  if(screen==SCR_LOCK||screen==SCR_APP)screen=SCR_HOME;
}
static void touch_down(int x,int y,long now){
  drag.active=1;drag.sx=drag.x=x;drag.sy=drag.y=y;drag.t0=now;drag.moved=0;
  drag.zone=Z_NONE;drag.app=-1;
  if(screen==SCR_SLEEP||screen==SCR_WELCOME||screen==SCR_FLASH)return;
  if(overlay==OV_RECENTS){
    for(int i=0;i<n_recents;i++){
      int cx=150+i*300;
      if(abs(x-cx)<170&&y>210&&y<790){drag.zone=Z_CARD;drag.app=recents[i];return;}
    }
    return;
  }
  if(overlay==OV_CONTROL){drag.zone=(y<90)?Z_PANEL:Z_NONE;return;}
  if(overlay==OV_MENU)return;
  if(screen==SCR_DRAWER){
    if(y>56&&y<140)drag.zone=(x>W-120&&drawer_query[0])?Z_CLEAR:Z_SEARCH;
    else if(drawer_kb&&y>=TERM_KB_Y-8)drag.zone=Z_KB;
    else{int a=icon_at(x,y);if(a>=0){drag.zone=Z_ICON;drag.app=a;}}
    return;
  }
  if(y>H-72)drag.zone=Z_BOTTOM;
  else if(y<54)drag.zone=Z_TOP;
  else if(x<38)drag.zone=Z_LEFT;
  else{int a=icon_at(x,y);if(a>=0||a==-2){drag.zone=Z_ICON;drag.app=a;}}
}
static void touch_move(int x,int y,long now){
  if(!drag.active)return;
  drag.x=x;drag.y=y;
  if(abs(x-drag.sx)+abs(y-drag.sy)>14)drag.moved=1;
  /* segurar no meio do deslize de baixo abre recentes */
  if(drag.zone==Z_BOTTOM&&overlay==OV_NONE){
    int dy=y-drag.sy;
    if(dy<-70&&dy>-300&&now-drag.t0>380){overlay=OV_RECENTS;drag.zone=Z_NONE;}
  }
  /* toque longo em icone */
  if(drag.zone==Z_ICON&&drag.app>=0&&!drag.moved&&now-drag.t0>520){
    menu_app=drag.app;overlay=OV_MENU;drag.zone=Z_NONE;
  }
  /* sliders da central seguem o dedo */
  if(overlay==OV_CONTROL&&y>560&&y<660)
    brightness=clampi((x-90)*100/460,5,100);
  if(overlay==OV_CONTROL&&y>680&&y<780){
    volume=clampi((x-90)*100/460,0,100);hud_until_ms=now+900;
  }
}
static void touch_up(int x,int y,long now){
  if(!drag.active)return;
  drag.x=x;drag.y=y;
  int dx=x-drag.sx, dy=y-drag.sy; long dt=now-drag.t0;
  if(screen==SCR_SLEEP){drag.active=0;return;}
  if(screen==SCR_FLASH){if(!drag.moved)close_flashlight();drag.active=0;return;}
  if(screen==SCR_WELCOME){
    if(!drag.moved){
      if(y>790&&y<890&&x>100&&x<W-100)welcome_next();
      else if(x>W-170&&y<100)welcome_finish();
      else if(welcome_step==1&&y>486&&y<578)wifi_on=!wifi_on;
      else if(welcome_step==2&&n_themes){
        int vis=5,first=welcome_sel-2;
        if(first>n_themes-vis)first=n_themes-vis;
        if(first<0)first=0;
        for(int vi=0;vi<vis&&first+vi<n_themes;vi++)
          if(y>272+vi*88&&y<348+vi*88){welcome_sel=first+vi;
            apply_theme_index(welcome_sel);}
      }else if(welcome_step==3){
        for(int i=0;i<NNAME_PRESETS;i++){
          int cx=60+(i%2)*270,cy=452+(i/2)*96;
          if(x>cx&&x<cx+250&&y>cy&&y<cy+80){name_preset_sel=i;
            snprintf(device_name,sizeof device_name,"%s",name_presets[i]);}
        }
      }
    }
    drag.active=0;return;
  }
  if(overlay==OV_RECENTS){
    if(drag.zone==Z_CARD&&drag.app>=0){
      if(dy<-130)remove_recent(drag.app);
      else if(!drag.moved)open_app(drag.app);
    }else if(!drag.moved)overlay=OV_NONE;
    drag.active=0;return;
  }
  if(overlay==OV_CONTROL){
    if(!drag.moved){
      if(y>150&&y<330){ /* toggles 2x2 */
        int col=x>W/2, row=y>240;
        if(!row&&!col)wifi_on=!wifi_on;
        else if(!row&&col)bt_on=!bt_on;
        else if(row&&!col){overlay=OV_NONE;open_flashlight();}
        else overlay=OV_NONE;
      }else if(y<120){night_auto=!night_auto;update_night_mode();save_config();
        toast(night_auto?"NOTURNO AUTO LIGADO":"NOTURNO AUTO DESLIGADO");
      }else if(y>820)overlay=OV_NONE;
    }else if(dy<-110)overlay=OV_NONE;
    drag.active=0;return;
  }
  if(overlay==OV_MENU){
    if(!drag.moved){
      if(y>430&&y<520)open_app(menu_app);
      else if(y>=520&&y<610){overlay=OV_RECENTS;}
      else if(y>=610&&y<700){remove_recent(menu_app);overlay=OV_NONE;}
      else overlay=OV_NONE;
    }
    drag.active=0;return;
  }
  if(screen==SCR_DRAWER){
    if(drag.zone==Z_SEARCH&&!drag.moved)drawer_kb=1;
    else if(drag.zone==Z_CLEAR&&!drag.moved){drawer_query[0]=0;drawer_sel=0;}
    else if(drag.zone==Z_KB&&!drag.moved){
      term_ensure(); TermKbKey k;
      if(term_kb_hit(x,y,term.kb_shift,&k)>=0){
        if(k.action==TERM_KEY_CHAR){drawer_query_add(k.ch);term.kb_shift=0;}
        else if(k.action==TERM_KEY_BACKSPACE)drawer_query_add(127);
        else if(k.action==TERM_KEY_SHIFT)term.kb_shift=!term.kb_shift;
        else if(k.action==TERM_KEY_ENTER){
          int res[NAPPS],n=drawer_results(res);
          if(n)open_app(res[drawer_sel]);
        }
      }
    }
    else if(drag.zone==Z_ICON&&!drag.moved&&dt<=520)open_app(drag.app);
    else if(dy>140&&drag.sy<320){screen=SCR_HOME;drawer_kb=0;}
    drag.active=0;return;
  }
  switch(drag.zone){
  case Z_BOTTOM:
    if(screen==SCR_HOME&&dy<-150&&dt<=380)open_drawer();
    else if(dy<-150)gesture_home();
    else if(dy<-70&&dt>380)overlay=OV_RECENTS;
    break;
  case Z_TOP:
    if(dy>120&&screen!=SCR_SLEEP)overlay=OV_CONTROL;
    break;
  case Z_LEFT:
    if(dx>110){if(screen==SCR_APP)screen=SCR_HOME;}
    break;
  case Z_ICON:
    if(!drag.moved&&dt<=520){if(drag.app==-2)open_drawer();else open_app(drag.app);}
    break;
  default:
    if(screen==SCR_HOME&&dy<-150){open_drawer();break;}
    if(!drag.moved&&screen==SCR_LOCK){
      if(y>790&&y<895&&x<170)open_flashlight();
      else if(y>790&&y<895&&x>W-170)open_app(5); /* Fotos */
      else if(y>330&&y<330+3*104&&n_notifs){
        int i=(y-336)/104;
        if(i>=0&&i<n_notifs&&i<3){int a=notifs[i].app;remove_notification(i);open_app(a);}
        else screen=SCR_HOME;
      }else if(y>60&&y<300){lock_clock_style=(lock_clock_style+1)%3;save_config();}
      else screen=SCR_HOME;
    }else if(!drag.moved&&screen==SCR_HOME){
      if(y>56&&y<182)open_app(6);              /* widget relogio */
      else if(y>186&&y<290&&x<W/2)open_app(11); /* widget bateria */
      else if(y>186&&y<290)open_app(12);        /* widget musica/Spotify */
    }else if(screen==SCR_APP&&v8_is_app(apps[cur_app].icon)){
      v8_touch(apps[cur_app].icon,x,y,LUZ_TOUCH_UP,now);
    }else if(!drag.moved&&screen==SCR_APP&&apps[cur_app].icon==IC_GEAR){
      int i=(y-238)/68;
      if(i>=0&&i<NSETTINGS&&y>238){settings_sel=i;setting_activate(i);}
    }
    break;
  }
  drag.active=0;
}
/* tick p/ hold/long-press sem movimento (loop fb chama) */
static void touch_tick(long now){if(drag.active)touch_move(drag.x,drag.y,now);}
static void draw_recents(Canvas*c){
  rect(c,0,0,W,H,RGB(8,9,16),225);
  text_c(c,W/2,110,"RECENTES",4,fg(),255,1);
  text_c(c,W/2,160,"TOQUE ABRE - DESLIZE P/ CIMA FECHA",2,fg2(),255,0);
  if(!n_recents)text_c(c,W/2,470,"NENHUM APP ABERTO AINDA",3,fg2(),255,0);
  for(int i=0;i<n_recents;i++){
    int app=recents[i],cx=150+i*300,cy=500;
    int off=0,alpha=255;
    if(drag.active&&drag.zone==Z_CARD&&drag.app==app){
      off=drag.y-drag.sy; if(off>0)off/=3;
      alpha=clampi(255+off,70,255);
    }
    frosted(c,cx-160,cy-280+off,320,560,36,alpha*55/100);
    draw_icon(c,cx,cy-170+off,104,&apps[app]);
    text_c(c,cx,cy-86+off,apps[app].name,3,fg(),alpha,1);
    for(int r=0;r<4;r++)
      rrect(c,cx-120,cy-20+off+r*62,240-(r%2)*70,26,13,fg(),alpha/4);
    text_c(c,cx,cy+238+off,"DESLIZE P/ FECHAR",2,fg2(),alpha,0);
  }
  home_bar(c);
}
static void cc_tile(Canvas*c,int x,int y,const char*label,const char*state,int on,px col){
  frosted(c,x,y,252,150,32,on?175:100);
  circle(c,x+52,y+52,30,on?col:RGB(90,94,110),255);
  text(c,x+96,y+34,label,text_w(label,3)>150?2:3,fg(),255,1);
  text(c,x+96,y+76,state,2,fg2(),255,0);
}
static void draw_control(Canvas*c){
  int off=0;
  if(drag.active&&drag.zone==Z_TOP)off=clampi(drag.y-drag.sy-760,-760,0);
  if(drag.active&&drag.zone==Z_PANEL)off=clampi(drag.y-drag.sy,-760,0);
  rect(c,0,0,W,H,RGB(8,9,16),150);
  frosted(c,24,24+off,W-48,800,44,165);
  text_c(c,W/2,58+off,night_active?"CENTRAL - NOTURNO ATIVO":"CENTRAL DE CONTROLE",3,fg(),255,1);
  cc_tile(c,52,120+off,"Wi-Fi",wifi_on?"LIGADO*":"DESLIGADO",wifi_on,RGB(60,160,255));
  cc_tile(c,336,120+off,"Bluetooth",bt_on?"LIGADO*":"DESLIGADO",bt_on,RGB(90,130,255));
  cc_tile(c,52,292+off,"Lanterna","TELA BRANCA",flash_on,RGB(255,210,90));
  cc_tile(c,336,292+off,"Fechar","TOQUE",0,RGB(255,110,110));
  text(c,64,486+off,"BRILHO",3,fg(),255,1);
  rrect(c,90,540+off,460,44,22,fg(),60);
  rrect(c,90,540+off,460*brightness/100,44,22,RGB(255,220,130),255);
  text(c,64,620+off,"VOLUME",3,fg(),255,1);
  rrect(c,90,674+off,460,44,22,fg(),60);
  rrect(c,90,674+off,460*volume/100,44,22,accent_dyn,255);
  text_c(c,W/2,756+off,"*ESTADO VISUAL: DRIVER EM PROVA",2,fg2(),255,0);
  home_bar(c);
}
static void draw_menu(Canvas*c){
  rect(c,0,0,W,H,RGB(8,9,16),150);
  draw_icon(c,W/2,300,128,&apps[menu_app]);
  text_c(c,W/2,382,apps[menu_app].name,4,fg(),255,1);
  const char*items[]={"Abrir","Ver recentes","Fechar app"};
  for(int i=0;i<3;i++){
    frosted(c,110,440+i*92,420,80,26,150);
    text_c(c,W/2,468+i*92,items[i],3,fg(),255,1);
  }
  home_bar(c);
}
static void draw_overlay(Canvas*c){
  if(overlay==OV_RECENTS)draw_recents(c);
  else if(overlay==OV_CONTROL)draw_control(c);
  else if(overlay==OV_MENU)draw_menu(c);
  else if(drag.active&&drag.zone==Z_TOP)draw_control(c);
  if(screen!=SCR_FLASH&&brightness<100)rect(c,0,0,W,H,RGB(0,0,0),(100-brightness)*6/5);
}

static void draw_hud(Canvas*c){
  if(now_ms()<toast_until_ms&&toast_msg[0]){
    frosted(c,90,120,460,84,36,175);
    text_c(c,320,148,toast_msg,2,fg(),255,1);
    return;
  }
  if(!hud_visible())return;
  frosted(c,150,120,340,110,36,150);
  text_c(c,320,140,"VOLUME",2,fg2(),255,1);
  rrect(c,190,178,260,16,8,fg(),70);
  rrect(c,190,178,260*volume/100,16,8,accent_dyn,255);
  char vb[16]; snprintf(vb,sizeof vb,"%d%%",volume);
  text_c(c,320,202,vb,2,fg(),255,1);
}
static void render(Canvas*c){
  if(screen==SCR_SLEEP){memset(c->p,0,sizeof(px)*W*H);return;}
  if(screen==SCR_LOCK)draw_lock(c);
  else if(screen==SCR_HOME)draw_home(c);
  else if(screen==SCR_DRAWER)draw_drawer(c);
  else if(screen==SCR_WELCOME)draw_welcome(c);
  else if(screen==SCR_FLASH)draw_flashlight(c);
  else draw_app(c);
  draw_overlay(c);
  draw_hud(c);
}

/* ---------- captura de tela (Power+Volume ou --screenshot) ----------
 * PNG (write_png abaixo) ou PPM P6 conforme a extensao. Sem caminho:
 * $LUZOS_SHOTS ou ./capturas/captura-AAAAMMDD-HHMMSS.png. */
static int write_png(Canvas*c,const char*path);
static int write_ppm(Canvas*c,const char*path){
  FILE*f=fopen(path,"wb"); if(!f){perror(path);return 0;}
  fprintf(f,"P6\n%d %d\n255\n",W,H);
  static unsigned char row[W*3];
  for(int y=0;y<H;y++){
    for(int x=0;x<W;x++){px q=c->p[y*W+x];
      row[x*3]=(q>>16)&255;row[x*3+1]=(q>>8)&255;row[x*3+2]=q&255;}
    if(fwrite(row,1,sizeof row,f)!=sizeof row){fclose(f);return 0;}
  }
  fclose(f); return 1;
}
static char last_shot_path[512]="";
static int save_screenshot(Canvas*c,const char*path){
  const char*ext=strrchr(path,'.');
  int ok=(ext&&(!strcmp(ext,".ppm")||!strcmp(ext,".PPM")))
         ?write_ppm(c,path):write_png(c,path);
  if(ok)snprintf(last_shot_path,sizeof last_shot_path,"%s",path);
  return ok;
}
static px shot_buf[W*H]; /* pre-alocado: zero alocacao por captura */
static int do_screenshot_now(void){
  Canvas c={shot_buf};
  int was_sleep=(screen==SCR_SLEEP);
  if(was_sleep)screen=SCR_LOCK; /* captura o bloqueio, nao o preto */
  render(&c);
  if(was_sleep)screen=SCR_SLEEP;
  const char*dir=getenv("LUZOS_SHOTS");
  if(!dir||!dir[0])dir="capturas";
  mkdir(dir,0777);
  time_t t=time(NULL); struct tm tmv; localtime_r(&t,&tmv);
  char path[512]; int ok=0;
  for(int n=0;n<100&&!ok;n++){
    if(n)snprintf(path,sizeof path,"%s/captura-%04d%02d%02d-%02d%02d%02d-%d.png",
      dir,tmv.tm_year+1900,tmv.tm_mon+1,tmv.tm_mday,
      tmv.tm_hour,tmv.tm_min,tmv.tm_sec,n);
    else snprintf(path,sizeof path,"%s/captura-%04d%02d%02d-%02d%02d%02d.png",
      dir,tmv.tm_year+1900,tmv.tm_mon+1,tmv.tm_mday,
      tmv.tm_hour,tmv.tm_min,tmv.tm_sec);
    struct stat st; if(stat(path,&st)==0)continue; /* nao sobrescreve */
    ok=save_screenshot(&c,path);
  }
  if(ok){toast("CAPTURA SALVA");
    push_notification(5,"CAPTURA SALVA",base_name(last_shot_path));
    fprintf(stderr,"n81-ui: captura salva em %s\n",last_shot_path);
  }else toast("CAPTURA FALHOU");
  return ok;
}

/* ---------- PNG minimo (zlib stored, sem libz) ---------- */
static uint32_t crc_table[256]; static int crc_ready=0;
static uint32_t png_crc(const unsigned char*d,size_t n){
  if(!crc_ready){for(int i=0;i<256;i++){uint32_t c=i;for(int k=0;k<8;k++)c=c&1?0xEDB88320^(c>>1):c>>1;crc_table[i]=c;}crc_ready=1;}
  uint32_t c=0xffffffff; for(size_t i=0;i<n;i++)c=crc_table[(c^d[i])&255]^(c>>8); return c^0xffffffff;
}
static void put32(FILE*f,uint32_t v){fputc(v>>24,f);fputc(v>>16,f);fputc(v>>8,f);fputc(v,f);}
static void chunk(FILE*f,const char*type,const unsigned char*d,size_t n){
  put32(f,(uint32_t)n); fwrite(type,1,4,f); if(n)fwrite(d,1,n,f);
  /* crc sobre type+data */
  unsigned char *tmp=malloc(n+4); memcpy(tmp,type,4); if(n)memcpy(tmp+4,d,n);
  put32(f,png_crc(tmp,n+4)); free(tmp);
}
static int write_png(Canvas*c,const char*path){
  FILE*f=fopen(path,"wb"); if(!f){perror(path);return 0;}
  fwrite("\x89PNG\r\n\x1a\n",1,8,f);
  unsigned char ihdr[13]={0,0,W>>8,W&255,0,0,H>>8,H&255,8,2,0,0,0};
  chunk(f,"IHDR",ihdr,13);
  size_t raw=(size_t)H*(1+W*3);
  unsigned char *data=malloc(raw+raw/65535*5+64); size_t pos=0;
  data[pos++]=0x78; data[pos++]=0x01; /* zlib, sem compressao */
  size_t done=0; uint32_t adler_a=1,adler_b=0;
  /* gera scanlines em blocos stored de ate 65535 bytes */
  unsigned char *scan=malloc(raw); size_t sp=0;
  for(int y=0;y<H;y++){scan[sp++]=0;for(int x=0;x<W;x++){px p=c->p[y*W+x];scan[sp++]=(p>>16)&255;scan[sp++]=(p>>8)&255;scan[sp++]=p&255;}}
  for(size_t i=0;i<raw;i++){adler_a=(adler_a+scan[i])%65521;adler_b=(adler_b+adler_a)%65521;}
  while(done<raw){
    size_t blk=raw-done>65535?65535:raw-done;
    data[pos++]=(done+blk>=raw)?1:0;
    data[pos++]=blk&255; data[pos++]=(blk>>8)&255;
    data[pos++]=(~blk)&255; data[pos++]=((~blk)>>8)&255;
    memcpy(data+pos,scan+done,blk); pos+=blk; done+=blk;
  }
  uint32_t adler=(adler_b<<16)|adler_a;
  data[pos++]=adler>>24;data[pos++]=adler>>16;data[pos++]=adler>>8;data[pos++]=adler;
  chunk(f,"IDAT",data,pos);
  chunk(f,"IEND",NULL,0);
  free(scan); free(data); fclose(f); return 1;
}

/* ---------- relogio real / fixo p/ previa ---------- */
static void set_clock_now(void){
  time_t t=time(NULL); struct tm tmv; localtime_r(&t,&tmv);
  snprintf(clock_str,sizeof clock_str,"%02d:%02d",tmv.tm_hour,tmv.tm_min);
  const char*dias[]={"DOM","SEG","TER","QUA","QUI","SEX","SAB"};
  const char*meses[]={"JANEIRO","FEVEREIRO","MARCO","ABRIL","MAIO","JUNHO","JULHO","AGOSTO","SETEMBRO","OUTUBRO","NOVEMBRO","DEZEMBRO"};
  snprintf(date_str,sizeof date_str,"%s, %d DE %s",dias[tmv.tm_wday],tmv.tm_mday,meses[tmv.tm_mon]);
}

/* ---------- framebuffer do alvo ---------- */
static int run_fb(void){
#ifdef __linux__
  int fd=open("/dev/fb0",O_RDWR);
  if(fd<0){fprintf(stderr,"n81-ui: sem /dev/fb0 (%s); interface nao iniciada, shell continua.\n",strerror(errno));return 2;}
  struct fb_var_screeninfo v; struct fb_fix_screeninfo fx;
  if(ioctl(fd,FBIOGET_VSCREENINFO,&v)<0||ioctl(fd,FBIOGET_FSCREENINFO,&fx)<0){
    fprintf(stderr,"n81-ui: fb0 sem info (%s)\n",strerror(errno));close(fd);return 2;
  }
  fprintf(stderr,"n81-ui: fb0 %ux%u %ubpp line=%u red_off=%u\n",v.xres,v.yres,v.bits_per_pixel,fx.line_length,v.red.offset);
  size_t maplen=(size_t)fx.line_length*v.yres;
  unsigned char*mem=mmap(NULL,maplen,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
  if(mem==MAP_FAILED){perror("mmap fb0");close(fd);return 2;}
  Canvas cur={malloc(sizeof(px)*W*H)}, prev={malloc(sizeof(px)*W*H)}, blend={malloc(sizeof(px)*W*H)};
  /* evdev: todos os event* (botoes + multitouch quando o driver acordar) */
  int evfds[8],nev=0; int absmax_x[8],absmax_y[8];
  for(int i=0;i<8;i++){char pth[64];snprintf(pth,sizeof pth,"/dev/input/event%d",i);
    int f=open(pth,O_RDONLY|O_NONBLOCK); if(f<0)continue;
    struct input_absinfo ai; absmax_x[nev]=W-1;absmax_y[nev]=H-1;
    if(ioctl(f,EVIOCGABS(ABS_MT_POSITION_X),&ai)==0&&ai.maximum>0)absmax_x[nev]=ai.maximum;
    if(ioctl(f,EVIOCGABS(ABS_MT_POSITION_Y),&ai)==0&&ai.maximum>0)absmax_y[nev]=ai.maximum;
    evfds[nev++]=f;}
  int mt_x=0,mt_y=0,mt_down=0;
  struct termios oldt,newt; int have_tty=isatty(STDIN_FILENO);
  if(have_tty){tcgetattr(STDIN_FILENO,&oldt);newt=oldt;newt.c_lflag&=~(ICANON|ECHO);tcsetattr(STDIN_FILENO,TCSANOW,&newt);}
  screen=welcomed?SCR_LOCK:SCR_WELCOME; int running=1, first=1, prev_screen=-1;
  char last_clock[8]="";
  /* copia p/ fb so as linhas que mudaram (dirty-rect por linha) */
  #define BLIT(canvas,force) do{ \
    for(unsigned y=0;y<v.yres;y++){ \
      unsigned sy=y*H/v.yres; \
      if(!(force)&&!memcmp(&prev.p[sy*W],&(canvas).p[sy*W],sizeof(px)*W))continue; \
      for(unsigned x=0;x<v.xres;x++){ \
        px q=(canvas).p[sy*W+(x*W/v.xres)]; \
        unsigned char*d=mem+(size_t)y*fx.line_length+x*(v.bits_per_pixel/8); \
        if(v.bits_per_pixel==32){ \
          if(v.red.offset==16){d[0]=q&255;d[1]=(q>>8)&255;d[2]=(q>>16)&255;d[3]=255;} \
          else{d[0]=(q>>16)&255;d[1]=(q>>8)&255;d[2]=q&255;d[3]=255;} \
        }else if(v.bits_per_pixel==16){ \
          uint16_t qq=(uint16_t)((((q>>16)&255)>>3)<<11|(((q>>8)&255)>>2)<<5|((q&255)>>3)); \
          memcpy(d,&qq,2); \
        } \
      } \
    } \
  }while(0)
  while(running){
    set_clock_now(); update_night_mode();
    int clock_changed=strcmp(last_clock,clock_str)!=0;
    snprintf(last_clock,sizeof last_clock,"%s",clock_str);
    render(&cur);
    if(!first&&screen!=prev_screen&&screen!=SCR_SLEEP&&prev_screen!=SCR_SLEEP){
      /* transicao slide+fade ~10 quadros a 60fps, buffers pre-alocados */
      for(int i=1;i<=10;i++){
        int t=i*255/10, off=(10-i)*(10-i)*W/100;
        for(int y=0;y<H;y++)for(int x=0;x<W;x++){
          px from=prev.p[y*W+x];
          px to=(x-off>=0)?cur.p[y*W+(x-off)]:from;
          blend.p[y*W+x]=mixc(from,to,t);
        }
        BLIT(blend,1);
        struct timespec ts={0,16000000}; nanosleep(&ts,NULL);
      }
    }
    BLIT(cur,first);
    memcpy(prev.p,cur.p,sizeof(px)*W*H);
    prev_screen=screen; first=0;
    (void)clock_changed;
    struct pollfd pfds[9]; pfds[0]=(struct pollfd){STDIN_FILENO,POLLIN,0};
    for(int i=0;i<nev;i++)pfds[1+i]=(struct pollfd){evfds[i],POLLIN,0};
    int np=1+nev;
    if(term_ready)term_poll(&term,0);
    int timeout=(hud_visible()||drag.active||now_ms()<toast_until_ms)?50:1000; /* hold/long-press + HUD */
    touch_tick(now_ms());
    if(term_ready&&term_running(&term))timeout=100;
    if(poll(pfds,np,timeout)<=0)continue;
    int key=0;
    if(pfds[0].revents&POLLIN){char b[64];ssize_t n=read(STDIN_FILENO,b,sizeof b);
      if(n>0){
        if(screen==SCR_APP&&apps[cur_app].icon==IC_TERM&&!(n==1&&b[0]==27)){
          term_ensure();
          for(ssize_t i=0;i<n;i++)term_input_char(&term,(unsigned char)b[i]);
        }else if(b[0]==27&&n>=3&&b[1]=='[')key=b[2];
        else if(b[0]=='h')key='H'; else if(b[0]=='p')key='P'; else key=b[0];
      }}
    for(int ei=0;ei<nev;ei++)if(pfds[1+ei].revents&POLLIN){
      struct input_event ev; while(read(evfds[ei],&ev,sizeof ev)==(ssize_t)sizeof ev){
        if(ev.type==EV_ABS){
          if(ev.code==ABS_MT_POSITION_X||ev.code==ABS_X)mt_x=ev.value*(W-1)/(absmax_x[ei]?absmax_x[ei]:W-1);
          else if(ev.code==ABS_MT_POSITION_Y||ev.code==ABS_Y)mt_y=ev.value*(H-1)/(absmax_y[ei]?absmax_y[ei]:H-1);
          else if(ev.code==ABS_MT_TRACKING_ID){
            if(ev.value>=0&&!mt_down){mt_down=1;touch_down(mt_x,mt_y,now_ms());}
            else if(ev.value<0&&mt_down){mt_down=0;touch_up(mt_x,mt_y,now_ms());}
          }
          if(mt_down&&(ev.code==ABS_MT_POSITION_X||ev.code==ABS_MT_POSITION_Y))
            touch_move(mt_x,mt_y,now_ms());
        }
        if(ev.type==EV_KEY&&ev.code==BTN_TOUCH){
          if(ev.value&&!mt_down){mt_down=1;touch_down(mt_x,mt_y,now_ms());}
          else if(!ev.value&&mt_down){mt_down=0;touch_up(mt_x,mt_y,now_ms());}
        }
        if(ev.type==EV_KEY&&ev.value==1){
          if(ev.code==KEY_ENTER)key='\n'; else if(ev.code==KEY_ESC)key=27;
          else if(ev.code==KEY_UP)key='A'; else if(ev.code==KEY_DOWN)key='B';
          else if(ev.code==KEY_RIGHT)key='C'; else if(ev.code==KEY_LEFT)key='D';
          else if(ev.code==KEY_Q)key='q';
          else if(ev.code==KEY_TAB)key='\t';
          else if(ev.code==KEY_W)key='w';
          else if(ev.code==KEY_F)key='f';
          else if(ev.code==KEY_L)key='l';
          else if(ev.code==KEY_HOME)key='H';
          else if(ev.code==KEY_POWER)key='P';
          else if(ev.code==KEY_VOLUMEUP)key='+';
          else if(ev.code==KEY_VOLUMEDOWN)key='-';
        }
      }
    }
    if(key&&!handle_key(key))running=0;
  }
  if(have_tty)tcsetattr(STDIN_FILENO,TCSANOW,&oldt);
  munmap(mem,maplen); close(fd); for(int i=0;i<nev;i++)close(evfds[i]);
  return 0;
#else
  fprintf(stderr,"n81-ui: --fb so no Linux\n"); return 2;
#endif
}

/* ---------- previas no host ---------- */
static int preview(const char*dir){
  char path[1024];
  mkdir(dir,0777);
  Canvas a={malloc(sizeof(px)*W*H)},b={malloc(sizeof(px)*W*H)},o={malloc(sizeof(px)*W*H)};
  screen=SCR_LOCK; render(&a);
  snprintf(path,sizeof path,"%s/lock.png",dir); if(!write_png(&a,path))return 1;
  screen=SCR_HOME; home_sel=0; selected=home_favs[0]; render(&b);
  snprintf(path,sizeof path,"%s/home.png",dir); if(!write_png(&b,path))return 1;
  screen=SCR_APP; cur_app=0; render(&o);
  snprintf(path,sizeof path,"%s/app-ajustes.png",dir); if(!write_png(&o,path))return 1;
  cur_app=1; render(&o);
  snprintf(path,sizeof path,"%s/app-musica.png",dir); if(!write_png(&o,path))return 1;
  cur_app=2; render(&o);
  snprintf(path,sizeof path,"%s/app-terminal.png",dir); if(!write_png(&o,path))return 1;
  /* quadros da animacao lock->home (slide+fade, 8 quadros) */
  char adir[1024]; snprintf(adir,sizeof adir,"%s/anim",dir); mkdir(adir,0777);
  for(int i=0;i<8;i++){
    double t=i/7.0;
    /* slide: home entra da direita, lock sai desvanecendo */
    int off=(int)((1-t)*(1-t)*W);
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
      px from=a.p[y*W+x];
      px to=(x-off>=0)?b.p[y*W+(x-off)]:from;
      o.p[y*W+x]=mixc(from,to,(int)(t*255));
    }
    snprintf(path,sizeof path,"%s/frame-%02d.png",adir,i);
    if(!write_png(&o,path))return 1;
  }
  screen=SCR_HOME;overlay=OV_NONE;render(&o);
  snprintf(path,sizeof path,"%s/home-gestos.png",dir);write_png(&o,path);
  push_recent(12);push_recent(2);push_recent(0);overlay=OV_RECENTS;render(&o);
  snprintf(path,sizeof path,"%s/recentes.png",dir);write_png(&o,path);
  overlay=OV_CONTROL;render(&o);
  snprintf(path,sizeof path,"%s/central-controle.png",dir);write_png(&o,path);
  overlay=OV_MENU;menu_app=12;render(&o);
  snprintf(path,sizeof path,"%s/menu-toque-longo.png",dir);write_png(&o,path);
  overlay=OV_NONE;
  open_drawer();render(&o);
  snprintf(path,sizeof path,"%s/gaveta.png",dir);write_png(&o,path);
  open_drawer();drawer_kb=1;
  snprintf(drawer_query,sizeof drawer_query,"cal");render(&o);
  snprintf(path,sizeof path,"%s/gaveta-pesquisa.png",dir);write_png(&o,path);
  drawer_query[0]=0;drawer_kb=0;
  screen=SCR_WELCOME;welcome_step=0;render(&o);
  snprintf(path,sizeof path,"%s/boas-vindas.png",dir);write_png(&o,path);
  welcome_step=1;render(&o);
  snprintf(path,sizeof path,"%s/boas-vindas-wifi.png",dir);write_png(&o,path);
  screen=SCR_FLASH;render(&o);
  snprintf(path,sizeof path,"%s/lanterna.png",dir);write_png(&o,path);
  screen=SCR_APP;cur_app=0;render(&o);
  snprintf(path,sizeof path,"%s/ajustes-v6.png",dir);write_png(&o,path);
  screen=SCR_LOCK;
  printf("previas em %s (lock, home, apps, gestos, v6, anim/frame-00..07)\n",dir);
  return 0;
}

static void usage(void){
  printf("uso: n81-ui-v6 [--theme tema.json] [--wallpaper img.ppm]\n"
         "            [--time HH:MM] [--date TEXTO] [--keys down,enter,esc]\n"
         "            --preview DIR | --screen TELA --out arq.png | --fb\n"
         "telas: lock|home|drawer|sleep|app:N|welcome[:0-3]|flashlight\n"
         "    --search TEXTO (gaveta c/ pesquisa) --gesture drawer\n"
         "v6: --first-run (boas-vindas) --config arq.cfg --device-name NOME\n"
         "    --night auto|on|off --night-hours 19-7 --lock-style 0|1|2\n"
         "    --clock-scale N --a11y large,contrast --battery 0-100\n"
         "    --screenshot arq.png|arq.ppm --print-state\n"
         "    --gesture home|recents|control|back|longpress:N\n"
         "    --touch \"down:320,940;move:320,760;wait:500;up:320,760\"\n"
         "botoes: Power bloqueia/acorda, Home desbloqueia/confirma,\n"
         "  Volume navega em listas e ajusta volume fora delas,\n"
         "  Power+Volume (700 ms) captura a tela p/ capturas/*.png\n"
         "  (ou $LUZOS_SHOTS). F lanterna, L estilo do relogio no bloqueio.\n"
         "Touch/Wi-Fi/backlight reais ainda em prova no aparelho.\n");
}
static const char*screen_name(void){
  return screen==SCR_LOCK?"lock":screen==SCR_HOME?"home":
         screen==SCR_DRAWER?"drawer":
         screen==SCR_SLEEP?"sleep":screen==SCR_WELCOME?"welcome":
         screen==SCR_FLASH?"flashlight":apps[cur_app].name;
}
static void print_state(void){
  {int res[NAPPS];int nres=drawer_results(res);
  printf("estado: tela=%s gaveta_busca=\"%s\" resultados=%d sel=%s welcomed=%d passo=%d noturno=%d(auto=%d %02d-%02d) "
         "fonte_maior=%d contraste=%d relogio_estilo=%d aparelho=%s "
         "bateria=%d%s lanterna=%d notificacoes=%d captura=%s\n",
    screen_name(),drawer_query,nres,nres?apps[res[drawer_sel]].name:"-",
    welcomed,welcome_step,night_active,night_auto,
    night_start_h,night_end_h,a11y_large_font,a11y_high_contrast,
    lock_clock_style,device_name,battery_percent(),
    battery_real?"":"(estimada)",flash_on,n_notifs,
    last_shot_path[0]?last_shot_path:"-");}
}
static int simulate_keys(const char*spec){
  char buf[512]; snprintf(buf,sizeof buf,"%s",spec);
  for(char*tok=strtok(buf,",");tok;tok=strtok(NULL,",")){
    int key=0;
    if(!strcmp(tok,"up"))key='A'; else if(!strcmp(tok,"down"))key='B';
    else if(!strcmp(tok,"right"))key='C'; else if(!strcmp(tok,"left"))key='D';
    else if(!strcmp(tok,"enter"))key='\n'; else if(!strcmp(tok,"esc"))key=27;
    else if(!strcmp(tok,"w"))key='w'; else if(!strcmp(tok,"tab"))key='\t';
    else if(!strcmp(tok,"q"))key='q'; else if(!strcmp(tok,"space"))key=' ';
    else if(!strcmp(tok,"home"))key='H'; else if(!strcmp(tok,"power"))key='P';
    else if(!strcmp(tok,"volup"))key='+'; else if(!strcmp(tok,"voldown"))key='-';
    else if(!strcmp(tok,"flash"))key='f';
    else if(!strcmp(tok,"drawer"))key='g';
    else if(!strcmp(tok,"backspace"))key=127;
    else if(!strncmp(tok,"type:",5)){
      for(const char*q=tok+5;*q;q++)handle_key((unsigned char)*q);
      continue;
    }
    else if(!strcmp(tok,"lockstyle"))key='l';
    else if(!strcmp(tok,"shot")){handle_key('P');key='+';}
    else{fprintf(stderr,"tecla desconhecida em --keys: %s\n",tok);return 0;}
    if(!handle_key(key))break;
  }
  printf("apos --keys %s: tela=%s tema=%s wallpaper=%s destaque=#%06x\n",spec,
    screen_name(),theme.name,wallpaper_cur_name,accent_dyn);
  print_state();
  return 1;
}

static int simulate_touch(const char*spec){
  char buf[1024];snprintf(buf,sizeof buf,"%s",spec);long now=1000;
  for(char*tok=strtok(buf,";");tok;tok=strtok(NULL,";")){
    int x=0,y=0;char act[16]="";
    if(sscanf(tok,"%15[^:]:%d,%d",act,&x,&y)>=1){
      if(!strcmp(act,"down"))touch_down(x,y,now);
      else if(!strcmp(act,"move"))touch_move(x,y,now);
      else if(!strcmp(act,"up"))touch_up(x,y,now);
      else if(!strcmp(act,"wait")){now+=x;touch_tick(now);}
      else{fprintf(stderr,"toque desconhecido: %s\n",tok);return 0;}
    }
    now+=90;
  }
  printf("apos --touch: tela=%s overlay=%d recentes=%d brilho=%d volume=%d\n",
    screen_name(),overlay,n_recents,brightness,volume);
  print_state();
  return 1;
}
static int simulate_gesture(const char*g){
  if(!strcmp(g,"home")){screen=SCR_APP;cur_app=2;push_recent(2);
    return simulate_touch("down:320,940;move:320,760;move:320,620;up:320,600");}
  if(!strcmp(g,"recents")){screen=SCR_HOME;push_recent(0);push_recent(2);push_recent(12);
    return simulate_touch("down:320,940;move:320,780;wait:500;up:320,780");}
  if(!strcmp(g,"control")){screen=SCR_HOME;
    return simulate_touch("down:320,20;move:320,220;move:320,420;up:320,460");}
  if(!strcmp(g,"back")){screen=SCR_APP;cur_app=0;push_recent(0);
    return simulate_touch("down:10,480;move:150,480;up:220,480");}
  if(!strcmp(g,"drawer")){screen=SCR_HOME;
    return simulate_touch("down:320,760;move:320,560;move:320,420;up:320,400");}
  if(!strncmp(g,"longpress:",10)){
    int a=clampi(atoi(g+10),0,NAPPS-1),cx,cy;
    int fav=-1; for(int i=0;i<NHOME_FAV;i++)if(home_favs[i]==a)fav=i;
    if(fav>=0){screen=SCR_HOME;
      cx=HOME_GX+(fav%HOME_COLS)*HOME_DX;cy=HOME_GY+(fav/HOME_COLS)*HOME_DY;
    }else{open_drawer();
      cx=DRAWER_GX+(a%DRAWER_COLS)*DRAWER_DX;
      cy=DRAWER_GY+(a/DRAWER_COLS)*DRAWER_DY;}
    char spec[128];
    snprintf(spec,sizeof spec,"down:%d,%d;wait:650",cx,cy);
    return simulate_touch(spec);}
  fprintf(stderr,"gesto desconhecido: %s\n",g);return 0;
}
int main(int argc,char**argv){
  const char*preview_dir=NULL,*out=NULL,*export_path=NULL;
  const char*theme_arg=NULL,*wallpaper_arg=NULL,*keys_arg=NULL,*touch_arg=NULL,*gesture_arg=NULL;
  const char*screenshot_arg=NULL,*config_arg=NULL,*device_name_arg=NULL;
  int fb=0, fixed_clock=0, list_themes=0, list_wallpapers=0, bench=0;
  int first_run=0, print_state_flag=0, night_arg=-2, lock_style_arg=-1;
  int clock_scale_arg=-1, a11y_arg=0, welcome_step_arg=-1;
  int night_start_arg=-1, night_end_arg=-1;
  for(int i=1;i<argc;i++){
    if(!strcmp(argv[i],"--preview")&&i+1<argc)preview_dir=argv[++i];
    else if(!strcmp(argv[i],"--out")&&i+1<argc)out=argv[++i];
    else if(!strcmp(argv[i],"--export-theme")&&i+1<argc)export_path=argv[++i];
    else if(!strcmp(argv[i],"--theme")&&i+1<argc)theme_arg=argv[++i];
    else if(!strcmp(argv[i],"--wallpaper")&&i+1<argc)wallpaper_arg=argv[++i];
    else if(!strcmp(argv[i],"--themes-dir")&&i+1<argc)snprintf(themes_dir,sizeof themes_dir,"%s",argv[++i]);
    else if(!strcmp(argv[i],"--wallpapers-dir")&&i+1<argc)snprintf(wallpapers_dir,sizeof wallpapers_dir,"%s",argv[++i]);
    else if(!strcmp(argv[i],"--keys")&&i+1<argc)keys_arg=argv[++i];
    else if(!strcmp(argv[i],"--touch")&&i+1<argc)touch_arg=argv[++i];
    else if(!strcmp(argv[i],"--gesture")&&i+1<argc)gesture_arg=argv[++i];
    else if(!strcmp(argv[i],"--list-themes"))list_themes=1;
    else if(!strcmp(argv[i],"--list-wallpapers"))list_wallpapers=1;
    else if(!strcmp(argv[i],"--time")&&i+1<argc){snprintf(clock_str,sizeof clock_str,"%s",argv[++i]);fixed_clock=1;}
    else if(!strcmp(argv[i],"--date")&&i+1<argc)snprintf(date_str,sizeof date_str,"%s",argv[++i]);
    else if(!strcmp(argv[i],"--screen")&&i+1<argc){
      const char*s=argv[++i];
      if(!strcmp(s,"lock"))screen=SCR_LOCK;
      else if(!strcmp(s,"home"))screen=SCR_HOME;
      else if(!strcmp(s,"drawer"))open_drawer();
      else if(!strcmp(s,"sleep"))screen=SCR_SLEEP;
      else if(!strncmp(s,"welcome",7)){screen=SCR_WELCOME;
        if(s[7]==':')welcome_step_arg=clampi(atoi(s+8),0,3);}
      else if(!strcmp(s,"flashlight")||!strcmp(s,"flash"))screen=SCR_FLASH;
      else if(!strncmp(s,"app:",4)){screen=SCR_APP;cur_app=clampi(atoi(s+4),0,NAPPS-1);}
    }
    else if(!strcmp(argv[i],"--fb"))fb=1;
    else if(!strcmp(argv[i],"--bench")&&i+1<argc)bench=atoi(argv[++i]);
    else if(!strcmp(argv[i],"--term-cmd")&&i+1<argc){term_ensure();term_run_blocking(&term,argv[++i]);}
    else if(!strcmp(argv[i],"--spot-tab")&&i+1<argc)spot_tab=clampi(atoi(argv[++i]),0,2);
    else if(!strcmp(argv[i],"--volume")&&i+1<argc){volume=clampi(atoi(argv[++i]),0,100);hud_until_ms=now_ms()+60000;}
    else if(!strcmp(argv[i],"--config")&&i+1<argc)config_arg=argv[++i];
    else if(!strcmp(argv[i],"--first-run")||!strcmp(argv[i],"--welcome")){
      first_run=1;screen=SCR_WELCOME;}
    else if(!strcmp(argv[i],"--welcome-step")&&i+1<argc)
      welcome_step_arg=clampi(atoi(argv[++i]),0,3);
    else if(!strcmp(argv[i],"--device-name")&&i+1<argc)device_name_arg=argv[++i];
    else if(!strcmp(argv[i],"--night")&&i+1<argc){const char*v=argv[++i];
      night_arg=!strcmp(v,"on")?1:!strcmp(v,"off")?0:-1;}
    else if(!strcmp(argv[i],"--night-hours")&&i+1<argc){
      int a=19,b=7; if(sscanf(argv[++i],"%d-%d",&a,&b)==2){
        night_start_arg=clampi(a,0,23);night_end_arg=clampi(b,0,23);}}
    else if(!strcmp(argv[i],"--lock-style")&&i+1<argc)
      lock_style_arg=clampi(atoi(argv[++i]),0,2);
    else if(!strcmp(argv[i],"--clock-scale")&&i+1<argc)
      clock_scale_arg=clampi(atoi(argv[++i]),10,20);
    else if(!strcmp(argv[i],"--a11y")&&i+1<argc){const char*v=argv[++i];
      if(strstr(v,"large"))a11y_arg|=1;
      if(strstr(v,"contrast"))a11y_arg|=2;}
    else if(!strcmp(argv[i],"--battery")&&i+1<argc)
      battery_override=clampi(atoi(argv[++i]),0,100);
    else if(!strcmp(argv[i],"--screenshot")&&i+1<argc)screenshot_arg=argv[++i];
    else if(!strcmp(argv[i],"--print-state"))print_state_flag=1;
    else if(!strcmp(argv[i],"--search")&&i+1<argc){
      open_drawer();drawer_kb=1;
      snprintf(drawer_query,sizeof drawer_query,"%s",argv[++i]);drawer_sel=0;}
    else if(!strcmp(argv[i],"--help")||!strcmp(argv[i],"-h")){usage();return 0;}
    else{fprintf(stderr,"argumento desconhecido: %s\n",argv[i]);usage();return 1;}
  }
  if(!fixed_clock)set_clock_now();
  scan_themes(); scan_wallpapers();
  if(list_themes){
    for(int i=0;i<n_themes;i++)printf("%d\t%s\t%s\n",i,theme_list[i].name,theme_list[i].path);
    if(!n_themes)printf("(nenhum tema .json em %s)\n",themes_dir);
    return 0;
  }
  if(list_wallpapers){
    printf("-1\tgerado pelo tema\n");
    for(int i=0;i<n_wallpapers;i++)printf("%d\t%s\t%s\n",i,wallpaper_list[i].name,wallpaper_list[i].path);
    return 0;
  }
  {const char*env_cfg=getenv("LUZOS_CONFIG");
   if(config_arg)snprintf(config_path,sizeof config_path,"%s",config_arg);
   else if(env_cfg&&env_cfg[0])snprintf(config_path,sizeof config_path,"%s",env_cfg);
   config_enabled=(config_arg!=NULL||env_cfg!=NULL||fb);
   load_config();
   if(first_run)welcomed=0;
  }
  if(theme_arg){if(!apply_theme_file(theme_arg))return 1;}
  else if(saved_theme_path[0]&&apply_theme_file(saved_theme_path)){
    for(int i=0;i<n_themes;i++)
      if(!strcmp(theme_list[i].path,saved_theme_path))theme_cur_idx=i;
  }else{
    int def=-1;
    for(int i=0;i<n_themes;i++)if(!strcmp(base_name(theme_list[i].path),"aurora.json"))def=i;
    if(def>=0)apply_theme_index(def); else make_wallpaper();
  }
  if(wallpaper_arg){
    wallpaper_pinned=1;
    if(!load_wallpaper_ppm(wallpaper_arg))return 1;
    snprintf(theme.wallpaper,sizeof theme.wallpaper,"%s",wallpaper_arg);
    wp_sel=-1;
    for(int i=0;i<n_wallpapers;i++)
      if(!strcmp(wallpaper_list[i].name,base_name(wallpaper_arg)))wp_sel=i;
  }
  if(screen==SCR_APP&&apps[cur_app].icon==IC_THEME&&theme_cur_idx>=0)
    theme_sel=theme_cur_idx;
  if(night_start_arg>=0){night_start_h=night_start_arg;night_end_h=night_end_arg;}
  if(night_arg!=-2)night_force=night_arg;
  if(a11y_arg&1)a11y_large_font=1;
  if(a11y_arg&2)a11y_high_contrast=1;
  if(lock_style_arg>=0)lock_clock_style=lock_style_arg;
  if(clock_scale_arg>=0)theme.clock_scale=clock_scale_arg;
  if(device_name_arg)snprintf(device_name,sizeof device_name,"%s",device_name_arg);
  if(welcome_step_arg>=0)welcome_step=welcome_step_arg;
  if(welcome_step==2&&theme_cur_idx>=0)welcome_sel=theme_cur_idx;
  if(screen==SCR_FLASH){flash_on=1;brightness=100;screen_before_flash=SCR_HOME;}
  update_night_mode();
  if(!n_notifs){ /* notificacoes honestas do sistema, sem fingir rede */
    push_notification(12,"SPOTIFY","AGUARDANDO WI-FI E AUDIO");
    push_notification(11,"LUZOS","TOUCH EM PROVA NO APARELHO");
  }
  if(keys_arg&&!simulate_keys(keys_arg))return 1;
  if(gesture_arg&&!simulate_gesture(gesture_arg))return 1;
  if(touch_arg&&!simulate_touch(touch_arg))return 1;
  if(export_path)return export_theme(export_path)?0:1;
  if(bench>0){
    Canvas c={malloc(sizeof(px)*W*H)};
    const char*names[]={"lock","home","ajustes","boas-vindas","lanterna"};
    for(int sc=0;sc<5;sc++){
      screen=sc==0?SCR_LOCK:sc==1?SCR_HOME:sc==2?SCR_APP:
             sc==3?SCR_WELCOME:SCR_FLASH;
      cur_app=0; selected=1; welcome_step=2;
      long t0=now_ms();
      for(int i=0;i<bench;i++)render(&c);
      long dt=now_ms()-t0;
      printf("bench %s: %d frames em %ld ms = %.2f ms/frame (%.0f fps no host)\n",
        names[sc],bench,dt,(double)dt/bench,bench*1000.0/(dt?dt:1));
    }
    return 0;
  }
  if(preview_dir)return preview(preview_dir);
  if(screenshot_arg){
    Canvas c={malloc(sizeof(px)*W*H)};render(&c);
    int ok=save_screenshot(&c,screenshot_arg);
    if(ok)printf("captura salva em %s\n",last_shot_path);
    if(print_state_flag)print_state();
    return ok?0:1;
  }
  if(out){Canvas c={malloc(sizeof(px)*W*H)};render(&c);
    int ok=write_png(&c,out);
    if(print_state_flag)print_state();
    return ok?0:1;}
  if(fb)return run_fb();
  if(print_state_flag)print_state();
  if(gesture_arg||touch_arg||keys_arg||print_state_flag)return 0;
  usage(); return 0;
}
