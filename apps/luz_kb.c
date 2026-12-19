#include "luz_kb.h"
#include <string.h>

/* Fileiras: cada tecla e uma string UTF-8 (1 caractere visivel). */
static const char *rows_alpha[4][12]={
 {"1","2","3","4","5","6","7","8","9","0",NULL},
 {"q","w","e","r","t","y","u","i","o","p",NULL},
 {"a","s","d","f","g","h","j","k","l","\xc3\xa7",NULL},
 {"z","x","c","v","b","n","m",",",".",NULL,NULL},
};
static const char *rows_sym[4][12]={
 {"!","@","#","$","%","&","*","(",")","-",NULL},
 {"+","=","/","\\","_",";",":","'","\"","?",NULL},
 {"[","]","{","}","<",">","|","~","^","`",NULL},
 {"\xc3\xa1","\xc3\xa9","\xc3\xad","\xc3\xb3","\xc3\xba","\xc3\xa3","\xc3\xb5","\xc3\xa2","\xc3\xaa",NULL,NULL},
};
#define ROW_H 56
static int row_len(const char*row[12]){int n=0;while(row[n])n++;return n;}

void luz_kb_init(LuzKb*kb){kb->shift=0;kb->symbols=0;}

static void key_rect(int row,int idx,int n,int*x,int*y,int*w,int*h){
  int margin=16, gap=6;
  int avail=LUZ_W-2*margin;
  *w=(avail-gap*(n-1))/n;
  *x=margin+idx*(*w+gap);
  *y=LUZ_KB_Y+row*(ROW_H+gap);
  *h=ROW_H;
}
void luz_kb_draw(const LuzKb*kb,const LuzDraw*d){
  d->rrect(d->ctx,8,LUZ_KB_Y-12,LUZ_W-16,LUZ_KB_HEIGHT+16,28,LUZ_PANEL,235);
  const char*(*rows)[12]=kb->symbols?rows_sym:rows_alpha;
  for(int r=0;r<4;r++){
    int n=row_len(rows[r]);
    for(int i=0;i<n;i++){
      int x,y,w,h; key_rect(r,i,n,&x,&y,&w,&h);
      char label[8]; snprintf(label,sizeof label,"%s",rows[r][i]);
      if(kb->shift&&label[0]>='a'&&label[0]<='z')label[0]-=32;
      d->rrect(d->ctx,x,y,w,h,12,LUZ_PANEL2,255);
      luz_text_c(d,x+w/2,y+h/2-10,label,3,LUZ_FG,255,0);
    }
  }
  int y=LUZ_KB_Y+4*(ROW_H+6);
  LuzBtn b;
  b=(LuzBtn){16,y,92,ROW_H,0};
  luz_btn_draw(d,&b,kb->symbols?"ABC":"123",kb->symbols?LUZ_ACCENT:LUZ_PANEL2,LUZ_FG,2);
  b=(LuzBtn){116,y,92,ROW_H,0};
  luz_btn_draw(d,&b,"SHIFT",kb->shift?LUZ_ACCENT:LUZ_PANEL2,LUZ_FG,2);
  b=(LuzBtn){216,y,208,ROW_H,0};
  luz_btn_draw(d,&b,"ESPACO",LUZ_PANEL2,LUZ_FG,2);
  b=(LuzBtn){432,y,92,ROW_H,0};
  luz_btn_draw(d,&b,"<X",LUZ_PANEL2,LUZ_AMBER,3);
  b=(LuzBtn){532,y,92,ROW_H,0};
  luz_btn_draw(d,&b,"OK",LUZ_GREEN,0x10240Fu,3);
}
int luz_kb_touch(LuzKb*kb,int x,int y,char out[8]){
  out[0]=0;
  const char*(*rows)[12]=kb->symbols?rows_sym:rows_alpha;
  for(int r=0;r<4;r++){
    int n=row_len(rows[r]);
    for(int i=0;i<n;i++){
      int kx,ky,w,h; key_rect(r,i,n,&kx,&ky,&w,&h);
      if(x>=kx&&x<kx+w&&y>=ky&&y<ky+h){
        snprintf(out,8,"%s",rows[r][i]);
        if(kb->shift&&out[0]>='a'&&out[0]<='z')out[0]-=32;
        if(kb->shift&&!kb->symbols)kb->shift=0;
        return LUZ_KB_CHAR;
      }
    }
  }
  int by=LUZ_KB_Y+4*(ROW_H+6);
  if(y>=by&&y<by+ROW_H){
    if(x>=16&&x<108){kb->symbols=!kb->symbols;return LUZ_KB_NONE;}
    if(x>=116&&x<208){kb->shift=!kb->shift;return LUZ_KB_NONE;}
    if(x>=216&&x<424)return LUZ_KB_SPACE;
    if(x>=432&&x<524)return LUZ_KB_BACKSPACE;
    if(x>=532&&x<624)return LUZ_KB_ENTER;
  }
  return LUZ_KB_NONE;
}
