#include "app_calc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>

/* ---- avaliador: descida recursiva, precedencia ^ > * / % > + - ---- */
typedef struct{const char*p;int err;} Parser;
static double parse_expr(Parser*ps);
static void skip(Parser*ps){while(*ps->p==' ')ps->p++;}
static double parse_atom(Parser*ps){
  skip(ps);
  if(*ps->p=='('){ps->p++;double v=parse_expr(ps);skip(ps);
    if(*ps->p==')')ps->p++;else ps->err=1;return v;}
  if(*ps->p=='-'){ps->p++;return -parse_atom(ps);}
  if(*ps->p=='+'){ps->p++;return parse_atom(ps);}
  if(!strncmp(ps->p,"sqrt",4)){ps->p+=4;double v=parse_atom(ps);
    if(v<0){ps->err=1;return 0;}return sqrt(v);}
  if(!strncmp(ps->p,"pi",2)){ps->p+=2;return 3.141592653589793;}
  char*end;double v=strtod(ps->p,&end);
  if(end==ps->p){ps->err=1;return 0;}
  ps->p=end;return v;
}
static double parse_pow(Parser*ps){
  double v=parse_atom(ps);skip(ps);
  if(*ps->p=='^'){ps->p++;double e=parse_pow(ps);v=pow(v,e);}
  return v;
}
static double parse_term(Parser*ps){
  double v=parse_pow(ps);
  for(;;){skip(ps);char op=*ps->p;
    if(op!='*'&&op!='/'&&op!='%')break;
    ps->p++;double r=parse_pow(ps);
    if(op=='*')v*=r;
    else if(r==0){ps->err=1;return 0;}
    else if(op=='/')v/=r;else v=fmod(v,r);
  }
  return v;
}
static double parse_expr(Parser*ps){
  double v=parse_term(ps);
  for(;;){skip(ps);char op=*ps->p;
    if(op!='+'&&op!='-')break;
    ps->p++;double r=parse_term(ps);
    v=op=='+'?v+r:v-r;
  }
  return v;
}
int calc_eval(const char*expr,double*out){
  if(!expr||!*expr)return 0;
  Parser ps={expr,0};
  double v=parse_expr(&ps);skip(&ps);
  if(ps.err||*ps.p||!isfinite(v))return 0;
  *out=v;return 1;
}
static void fmt_result(double v,char*buf,size_t n){
  if(v==0)v=0; /* evita -0 */
  snprintf(buf,n,"%.10g",v);
}

/* ---- teclas ---- */
static const char*keys[]={
  "AC","(",")","/",
  "7","8","9","*",
  "4","5","6","-",
  "1","2","3","+",
  "+/-","0",".","=",
  "sqrt","^","%","<X",
};
#define NKEYS 24
#define GRID_X 36
#define GRID_Y 448
#define KEY_W 136
#define KEY_H 64
#define KEY_GAP 8
static void key_rect(int i,int*x,int*y){
  *x=GRID_X+(i%4)*(KEY_W+KEY_GAP);
  *y=GRID_Y+(i/4)*(KEY_H+KEY_GAP);
}
void calc_init(Calc*c){memset(c,0,sizeof*c);snprintf(c->result,sizeof c->result,"0");c->sel=21;}
static void press(Calc*c,const char*k){
  c->error=0;
  if(!strcmp(k,"AC")){c->expr[0]=0;snprintf(c->result,sizeof c->result,"0");return;}
  if(!strcmp(k,"<X")){
    size_t n=strlen(c->expr);
    if(n>=5&&!strcmp(c->expr+n-5,"sqrt("))c->expr[n-5]=0;
    else if(n)c->expr[n-1]=0;
    return;
  }
  if(!strcmp(k,"=")){
    double v;
    if(calc_eval(c->expr,&v)){
      fmt_result(v,c->result,sizeof c->result);
      char line[96];snprintf(line,sizeof line,"%.60s = %.30s",c->expr,c->result);
      for(int i=4;i>0;i--)snprintf(c->history[i],96,"%s",c->history[i-1]);
      snprintf(c->history[0],96,"%s",line);
      if(c->n_history<5)c->n_history++;
      snprintf(c->expr,sizeof c->expr,"%s",c->result);
    }else{snprintf(c->result,sizeof c->result,"ERRO");c->error=1;}
    return;
  }
  if(!strcmp(k,"+/-")){
    if(c->expr[0]=='-')memmove(c->expr,c->expr+1,strlen(c->expr));
    else{
      char tmp[128];snprintf(tmp,sizeof tmp,"-%s",c->expr);
      snprintf(c->expr,sizeof c->expr,"%s",tmp);
    }
    return;
  }
  const char*add=!strcmp(k,"sqrt")?"sqrt(":k;
  if(strlen(c->expr)+strlen(add)<sizeof c->expr-1)
    strcat(c->expr,add);
}
void calc_key(Calc*c,int key){
  switch(key){
  case LUZ_KEY_LEFT:c->sel=(c->sel+NKEYS-1)%NKEYS;return;
  case LUZ_KEY_RIGHT:c->sel=(c->sel+1)%NKEYS;return;
  case LUZ_KEY_UP:c->sel=(c->sel+NKEYS-4)%NKEYS;return;
  case LUZ_KEY_DOWN:c->sel=(c->sel+4)%NKEYS;return;
  case LUZ_KEY_ENTER:press(c,keys[c->sel]);return;
  case LUZ_KEY_BACKSPACE:press(c,"<X");return;
  case '\n':case '\r':press(c,"=");return;
  default:break;
  }
  if(key<32||key>126)return;
  char s[2]={(char)key,0};
  if(strchr("0123456789.+-*/%^()=",key))press(c,s);
  else if(key=='c'||key=='C')press(c,"AC");
  else if(key=='r')press(c,"sqrt");
}
void calc_touch(Calc*c,int x,int y,int phase,long now_ms){
  (void)now_ms;
  if(phase!=LUZ_TOUCH_DOWN)return;
  for(int i=0;i<NKEYS;i++){
    int kx,ky;key_rect(i,&kx,&ky);
    if(x>=kx&&x<kx+KEY_W&&y>=ky&&y<ky+KEY_H){c->sel=i;press(c,keys[i]);return;}
  }
}
void calc_draw(const Calc*c,const LuzDraw*d){
  luz_header(d,"Calculadora","LUZOS - CONTA DE VERDADE",LUZ_AMBER);
  d->rrect(d->ctx,36,240,LUZ_W-72,120,28,LUZ_PANEL,255);
  char buf[160];
  const char*e=luz_fit(buf,sizeof buf,c->expr[0]?c->expr:"0",4,LUZ_W-140);
  d->text(d->ctx,LUZ_W-64-luz_text_w(e,4),262,e,4,LUZ_FG2,255,0);
  d->text(d->ctx,LUZ_W-64-luz_text_w(c->result,6),308,c->result,6,
          c->error?LUZ_RED:LUZ_FG,255,1);
  for(int i=0;i<c->n_history&&i<2;i++){
    char hb[160];const char*h=luz_fit(hb,sizeof hb,c->history[i],2,LUZ_W-140);
    d->text(d->ctx,LUZ_W-64-luz_text_w(h,2),376+i*30,h,2,LUZ_MUTED,255,0);
  }
  for(int i=0;i<NKEYS;i++){
    int kx,ky;key_rect(i,&kx,&ky);
    int is_op=strchr("/*-+^%",keys[i][0])&&keys[i][1]==0;
    int is_eq=!strcmp(keys[i],"=");
    uint32_t bg=is_eq?LUZ_GREEN:is_op?LUZ_PANEL2:LUZ_PANEL;
    if(i==c->sel)d->rrect(d->ctx,kx-3,ky-3,KEY_W+6,KEY_H+6,24,LUZ_FG,255);
    LuzBtn b={kx,ky,KEY_W,KEY_H,i};
    luz_btn_draw(d,&b,keys[i],bg,is_eq?0x10240Fu:is_op?LUZ_AMBER:LUZ_FG,
                 strlen(keys[i])>2?3:4);
  }
}
