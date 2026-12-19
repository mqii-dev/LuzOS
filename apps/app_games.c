#include "app_games.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* ================= Snake ================= */
#define SN_X 60
#define SN_Y 300
#define SN_CELL 26
static unsigned rng_next(unsigned*r){*r=*r*1664525u+1013904223u;return *r>>16;}
static void snake_food(Snake*s){
  for(;;){
    s->food_x=rng_next(&s->rng)%SNAKE_W;
    s->food_y=rng_next(&s->rng)%SNAKE_H;
    int on=0;
    for(int i=0;i<s->len;i++)
      if(s->body[i][0]==s->food_x&&s->body[i][1]==s->food_y)on=1;
    if(!on)return;
  }
}
void snake_init(Snake*s,unsigned seed){
  int best=s->best;
  memset(s,0,sizeof*s);
  s->best=best;s->rng=seed?seed:12345;
  s->len=4;s->dx=1;s->dy=0;s->ndx=1;s->ndy=0;
  for(int i=0;i<s->len;i++){s->body[i][0]=10-i;s->body[i][1]=13;}
  s->alive=1;s->step_ms=180;
  snake_food(s);
}
static void snake_dir(Snake*s,int dx,int dy){
  if(dx==-s->dx&&dy==-s->dy)return; /* nao vira 180 */
  s->ndx=dx;s->ndy=dy;
}
int snake_tick(Snake*s,long now){
  if(!s->alive||s->paused)return 0;
  if(now-s->last_step_ms<s->step_ms)return 0;
  s->last_step_ms=now;
  s->dx=s->ndx;s->dy=s->ndy;
  int hx=s->body[0][0]+s->dx, hy=s->body[0][1]+s->dy;
  if(hx<0||hy<0||hx>=SNAKE_W||hy>=SNAKE_H){s->alive=0;return 1;}
  int eat=(hx==s->food_x&&hy==s->food_y);
  int check=eat?s->len:s->len-1;
  for(int i=0;i<check;i++)
    if(s->body[i][0]==hx&&s->body[i][1]==hy){s->alive=0;return 1;}
  if(eat&&s->len<SNAKE_W*SNAKE_H)s->len++;
  for(int i=s->len-1;i>0;i--){s->body[i][0]=s->body[i-1][0];s->body[i][1]=s->body[i-1][1];}
  s->body[0][0]=hx;s->body[0][1]=hy;
  if(eat){
    s->score+=10;
    if(s->score>s->best)s->best=s->score;
    if(s->step_ms>80)s->step_ms-=4;
    snake_food(s);
  }
  return 1;
}
void snake_key(Snake*s,int key){
  if(!s->alive&&(key==LUZ_KEY_ENTER||key==' ')){snake_init(s,s->rng);return;}
  switch(key){
  case LUZ_KEY_UP:snake_dir(s,0,-1);break;
  case LUZ_KEY_DOWN:snake_dir(s,0,1);break;
  case LUZ_KEY_LEFT:snake_dir(s,-1,0);break;
  case LUZ_KEY_RIGHT:snake_dir(s,1,0);break;
  case ' ':case LUZ_KEY_ENTER:s->paused=!s->paused;break;
  }
}
void snake_touch(Snake*s,int x,int y,int phase,long now_ms){
  (void)now_ms;
  if(phase==LUZ_TOUCH_DOWN){s->touch_sx=x;s->touch_sy=y;
    if(!s->alive)snake_init(s,s->rng);
    return;}
  if(phase==LUZ_TOUCH_UP){
    int dx=x-s->touch_sx,dy=y-s->touch_sy;
    if(abs(dx)<24&&abs(dy)<24){s->paused=!s->paused;return;}
    if(abs(dx)>abs(dy))snake_dir(s,dx>0?1:-1,0);
    else snake_dir(s,0,dy>0?1:-1);
  }
}
void snake_draw(const Snake*s,const LuzDraw*d){
  luz_header(d,"Snake","LUZOS - DESLIZE OU SETAS",LUZ_GREEN);
  char buf[64];
  snprintf(buf,sizeof buf,"PONTOS %d   RECORDE %d",s->score,s->best);
  d->text(d->ctx,36,244,buf,3,LUZ_FG,255,1);
  d->rrect(d->ctx,SN_X-8,SN_Y-8,SNAKE_W*SN_CELL+16,SNAKE_H*SN_CELL+16,20,LUZ_PANEL,255);
  d->circle(d->ctx,SN_X+s->food_x*SN_CELL+SN_CELL/2,
            SN_Y+s->food_y*SN_CELL+SN_CELL/2,10,LUZ_RED,255);
  for(int i=s->len-1;i>=0;i--){
    uint32_t col=i==0?LUZ_GREEN:0x2E9E57u;
    d->rrect(d->ctx,SN_X+s->body[i][0]*SN_CELL+2,SN_Y+s->body[i][1]*SN_CELL+2,
             SN_CELL-4,SN_CELL-4,8,col,255);
  }
  if(s->paused)luz_text_c(d,LUZ_W/2,600,"PAUSADO",5,LUZ_FG,255,1);
  if(!s->alive){
    d->rect(d->ctx,0,420,LUZ_W,220,0x000000,170);
    luz_text_c(d,LUZ_W/2,470,"FIM DE JOGO",6,LUZ_RED,255,1);
    luz_text_c(d,LUZ_W/2,556,"TOQUE OU ENTER P/ DE NOVO",2,LUZ_FG,255,0);
  }
}

/* ================= Quebra-blocos ================= */
#define BK_X 36
#define BK_Y 330
#define BK_W (LUZ_W-72)
#define BK_H 540
#define PADDLE_W 130
#define PADDLE_Y (BK_Y+BK_H-40)
#define BRICK_W (BK_W/BRICK_COLS)
#define BRICK_H 34
static void breakout_level(Breakout*b){
  memset(b->bricks,1,sizeof b->bricks);
  b->ball_x=LUZ_W/2;b->ball_y=PADDLE_Y-16;
  float sp=340.0f+b->level*40.0f;
  b->vx=sp*0.55f;b->vy=-sp*0.85f;
  b->state=0;
}
void breakout_init(Breakout*b){
  memset(b,0,sizeof*b);
  b->paddle_x=LUZ_W/2;b->lives=3;b->level=1;
  breakout_level(b);
}
static int bricks_left(const Breakout*b){
  int n=0;for(int i=0;i<BRICK_ROWS;i++)for(int j=0;j<BRICK_COLS;j++)n+=b->bricks[i][j];
  return n;
}
int breakout_tick(Breakout*b,long now){
  if(b->state!=1){b->last_ms=now;return 0;}
  float dt=(now-b->last_ms)/1000.0f;
  b->last_ms=now;
  if(dt<=0)return 0;
  if(dt>0.05f)dt=0.05f;
  /* subpassos p/ nao atravessar tijolo/raquete */
  int steps=4;
  for(int st=0;st<steps;st++){
    b->ball_x+=b->vx*dt/steps;
    b->ball_y+=b->vy*dt/steps;
    if(b->ball_x<BK_X+10){b->ball_x=BK_X+10;b->vx=-b->vx;}
    if(b->ball_x>BK_X+BK_W-10){b->ball_x=BK_X+BK_W-10;b->vx=-b->vx;}
    if(b->ball_y<BK_Y+10){b->ball_y=BK_Y+10;b->vy=-b->vy;}
    /* raquete */
    if(b->vy>0&&b->ball_y+10>=PADDLE_Y&&b->ball_y<PADDLE_Y+24&&
       b->ball_x>b->paddle_x-PADDLE_W/2-8&&b->ball_x<b->paddle_x+PADDLE_W/2+8){
      float rel=(b->ball_x-b->paddle_x)/(PADDLE_W/2.0f);
      float sp=340.0f+b->level*40.0f;
      b->vx=rel*sp*0.9f;
      b->vy=-sp*(1.0f-0.35f*(rel<0?-rel:rel));
      b->ball_y=PADDLE_Y-10;
    }
    /* tijolos */
    int col=(int)((b->ball_x-BK_X)/BRICK_W);
    int row=(int)((b->ball_y-(BK_Y+30))/BRICK_H);
    if(row>=0&&row<BRICK_ROWS&&col>=0&&col<BRICK_COLS&&b->bricks[row][col]){
      b->bricks[row][col]=0;b->score+=10;
      b->vy=-b->vy;
      if(!bricks_left(b)){
        b->level++;breakout_level(b);b->state=4;return 1;
      }
    }
    if(b->ball_y>BK_Y+BK_H+20){
      b->lives--;
      if(b->lives<=0){b->state=3;return 1;}
      breakout_level(b);return 1;
    }
  }
  return 1;
}
void breakout_key(Breakout*b,int key){
  if(key==LUZ_KEY_LEFT)b->paddle_x=luz_clamp(b->paddle_x-36,BK_X+PADDLE_W/2,BK_X+BK_W-PADDLE_W/2);
  else if(key==LUZ_KEY_RIGHT)b->paddle_x=luz_clamp(b->paddle_x+36,BK_X+PADDLE_W/2,BK_X+BK_W-PADDLE_W/2);
  else if(key==LUZ_KEY_ENTER||key==' '){
    if(b->state==0||b->state==4)b->state=1;
    else if(b->state==1)b->state=2;
    else if(b->state==2)b->state=1;
    else if(b->state==3)breakout_init(b);
  }
}
void breakout_touch(Breakout*b,int x,int y,int phase,long now_ms){
  (void)y;(void)now_ms;
  if(phase==LUZ_TOUCH_DOWN){
    if(b->state==3){breakout_init(b);return;}
    if(b->state==0||b->state==4||b->state==2){b->state=1;return;}
  }
  if(phase==LUZ_TOUCH_DOWN||phase==LUZ_TOUCH_MOVE)
    b->paddle_x=luz_clamp(x,BK_X+PADDLE_W/2,BK_X+BK_W-PADDLE_W/2);
}
void breakout_draw(const Breakout*b,const LuzDraw*d){
  luz_header(d,"Quebra-blocos","LUZOS - ARRASTE A RAQUETE",LUZ_PINK);
  char buf[80];
  snprintf(buf,sizeof buf,"PONTOS %d  VIDAS %d  NIVEL %d",b->score,b->lives,b->level);
  d->text(d->ctx,36,258,buf,3,LUZ_FG,255,1);
  d->rrect(d->ctx,BK_X-6,BK_Y-6,BK_W+12,BK_H+12,20,LUZ_PANEL,255);
  static const uint32_t cols[BRICK_ROWS]=
    {LUZ_RED,LUZ_AMBER,0xFFDC5Au,LUZ_GREEN,LUZ_BLUE,LUZ_ACCENT};
  for(int r=0;r<BRICK_ROWS;r++)for(int cix=0;cix<BRICK_COLS;cix++)
    if(b->bricks[r][cix])
      d->rrect(d->ctx,BK_X+cix*BRICK_W+3,BK_Y+30+r*BRICK_H+3,
               BRICK_W-6,BRICK_H-6,8,cols[r],255);
  d->rrect(d->ctx,b->paddle_x-PADDLE_W/2,PADDLE_Y,PADDLE_W,20,10,LUZ_FG,255);
  d->circle(d->ctx,(int)b->ball_x,(int)b->ball_y,11,LUZ_AMBER,255);
  if(b->state==0)luz_text_c(d,LUZ_W/2,650,"TOQUE P/ LANCAR",4,LUZ_FG,255,1);
  if(b->state==2)luz_text_c(d,LUZ_W/2,650,"PAUSADO",5,LUZ_FG,255,1);
  if(b->state==4)luz_text_c(d,LUZ_W/2,650,"NIVEL COMPLETO!",4,LUZ_GREEN,255,1);
  if(b->state==3){
    d->rect(d->ctx,0,520,LUZ_W,200,0x000000,170);
    luz_text_c(d,LUZ_W/2,566,"FIM DE JOGO",6,LUZ_RED,255,1);
    luz_text_c(d,LUZ_W/2,650,"TOQUE P/ DE NOVO",2,LUZ_FG,255,0);
  }
}
