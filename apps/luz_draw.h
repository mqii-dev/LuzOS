/* luz_draw: interface comum dos apps da v8 do LuzOS (iPod touch 4,
 * 640x960, A4/256 MB). Mesmo padrao do term_v7: o modulo NAO conhece
 * framebuffer, evdev nem a fonte da UI. Desenho chega por callbacks
 * (retangulo arredondado/circulo/anel/linha/texto) e entrada chega
 * por funcoes key/touch/tick de cada app.
 *
 * Integracao na UI v5: ver ../INTEGRATION.md e luz_adapter_v5.h.
 * Touch e audio ainda NAO provados no aparelho: tudo aqui e
 * host-side, testado com eventos simulados.
 *
 * Convencoes:
 *  - coordenadas em pixels da tela 640x960 (LUZ_W x LUZ_H);
 *  - cor 0x00RRGGBB, alpha 0..255;
 *  - texto: metricas da fonte da UI (avanco 6*scale, caixa 5x7*scale,
 *    acentos dobrados pela UI); modulos escrevem pt-BR com acento e
 *    a UI dobra, igual ao resto do LuzOS;
 *  - teclas especiais > 256 (LUZ_KEY_*); caracteres chegam como o
 *    proprio byte ASCII/UTF-8 inicial;
 *  - touch: phase 0=down 1=move 2=up, now_ms monotonico;
 *  - tick(now_ms) retorna 1 se a tela precisa redesenhar.
 */
#ifndef LUZ_DRAW_H
#define LUZ_DRAW_H
#include <stdint.h>
#include <string.h>
#include <stdio.h>

#define LUZ_W 640
#define LUZ_H 960

enum { LUZ_KEY_UP=1000, LUZ_KEY_DOWN, LUZ_KEY_LEFT, LUZ_KEY_RIGHT,
       LUZ_KEY_ENTER, LUZ_KEY_ESC, LUZ_KEY_BACKSPACE, LUZ_KEY_TAB,
       LUZ_KEY_HOME, LUZ_KEY_VOLUP, LUZ_KEY_VOLDOWN };
enum { LUZ_TOUCH_DOWN=0, LUZ_TOUCH_MOVE=1, LUZ_TOUCH_UP=2 };

typedef struct {
  void *ctx;
  void (*rect)(void*,int x,int y,int w,int h,uint32_t col,int alpha);
  void (*rrect)(void*,int x,int y,int w,int h,int r,uint32_t col,int alpha);
  void (*circle)(void*,int cx,int cy,int r,uint32_t col,int alpha);
  void (*ring)(void*,int cx,int cy,int r,int th,uint32_t col,int alpha);
  void (*line)(void*,int x0,int y0,int x1,int y1,int th,uint32_t col,int alpha);
  void (*text)(void*,int x,int y,const char*s,int scale,uint32_t col,int alpha,int bold);
} LuzDraw;

/* Paleta escura LuzOS (mesma familia da UI v5). */
#define LUZ_BG      0x0E1018u
#define LUZ_PANEL   0x1C1F2Bu
#define LUZ_PANEL2  0x262A3Au
#define LUZ_FG      0xFFFFFFu
#define LUZ_FG2     0xC8CCDCu
#define LUZ_MUTED   0x8A90A8u
#define LUZ_ACCENT  0xB478FFu
#define LUZ_GREEN   0x46D27Cu
#define LUZ_RED     0xEB2D3Cu
#define LUZ_AMBER   0xFFB43Cu
#define LUZ_BLUE    0x50B4FFu
#define LUZ_PINK    0xFF4670u

static inline int luz_clamp(int v,int a,int b){return v<a?a:v>b?b:v;}

/* Largura do texto nas metricas da UI (conta caracteres UTF-8). */
static inline int luz_text_w(const char*s,int scale){
  int n=0; const unsigned char*p=(const unsigned char*)s;
  while(*p){ if((*p&0xC0)!=0x80) n++; p++; }
  return n? n*6*scale-scale : 0;
}
static inline void luz_text_c(const LuzDraw*d,int cx,int y,const char*s,
                              int scale,uint32_t col,int alpha,int bold){
  d->text(d->ctx,cx-luz_text_w(s,scale)/2,y,s,scale,col,alpha,bold);
}
/* Trunca com "..." para caber em maxw px; devolve ponteiro p/ buf. */
static inline const char*luz_fit(char*buf,size_t n,const char*s,int scale,int maxw){
  if(luz_text_w(s,scale)<=maxw){ snprintf(buf,n,"%s",s); return buf; }
  size_t len=strlen(s);
  while(len>0){
    /* nao corta no meio de um UTF-8 */
    size_t l=len; while(l>0 && ((unsigned char)s[l]&0xC0)==0x80) l--;
    if(l+4<=n){ memcpy(buf,s,l); memcpy(buf+l,"...",4);
      if(luz_text_w(buf,scale)<=maxw) return buf; }
    len=l>0?l-1:0;
  }
  snprintf(buf,n,"..."); return buf;
}

/* Fundo + cabecalho padrao dos apps (titulo grande, subtitulo, voltar). */
static inline void luz_header(const LuzDraw*d,const char*title,const char*sub,
                              uint32_t accent){
  d->rect(d->ctx,0,0,LUZ_W,LUZ_H,LUZ_BG,255);
  d->circle(d->ctx,84,128,42,accent,255);
  d->circle(d->ctx,84,128,42,0x000000,60);
  d->text(d->ctx,148,104,title,5,LUZ_FG,255,1);
  if(sub) d->text(d->ctx,148,150,sub,2,LUZ_MUTED,255,0);
  d->text(d->ctx,36,196,"< ESC / HOME VOLTAR",2,accent,255,1);
  d->rrect(d->ctx,LUZ_W/2-70,LUZ_H-26,140,7,3,LUZ_FG,180); /* barra de gestos */
}

/* Botao simples com hit-test (touch). */
typedef struct{int x,y,w,h,id;} LuzBtn;
static inline int luz_btn_hit(const LuzBtn*b,int x,int y){
  return x>=b->x&&x<b->x+b->w&&y>=b->y&&y<b->y+b->h;
}
static inline void luz_btn_draw(const LuzDraw*d,const LuzBtn*b,const char*label,
                                uint32_t bg,uint32_t fg,int scale){
  d->rrect(d->ctx,b->x,b->y,b->w,b->h,20,bg,255);
  luz_text_c(d,b->x+b->w/2,b->y+b->h/2-7*scale/2,label,scale,fg,255,1);
}

#endif
