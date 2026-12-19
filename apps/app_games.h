/* Jogos LuzOS v8: Snake e Quebra-blocos jogaveis por toque
 * (deslize/arrastar) e por botoes/setas (Volume/Home via UI,
 * setas no host). Logica pura com tick(now_ms): testavel no
 * host sem aparelho. Touch real depende do driver (nao provado). */
#ifndef APP_GAMES_H
#define APP_GAMES_H
#include "luz_draw.h"

/* ---- Snake: grade 20x26 ---- */
#define SNAKE_W 20
#define SNAKE_H 26
typedef struct{
  int body[SNAKE_W*SNAKE_H][2]; int len;
  int dx,dy,ndx,ndy;            /* direcao atual/proxima */
  int food_x,food_y,score,best,alive,paused;
  long last_step_ms; int step_ms;
  unsigned rng;
  int touch_sx,touch_sy;
} Snake;
void snake_init(Snake*s,unsigned seed);
void snake_draw(const Snake*s,const LuzDraw*d);
void snake_key(Snake*s,int key);
void snake_touch(Snake*s,int x,int y,int phase,long now_ms);
int  snake_tick(Snake*s,long now_ms);   /* 1 = redesenhar */

/* ---- Quebra-blocos ---- */
#define BRICK_COLS 8
#define BRICK_ROWS 6
typedef struct{
  float ball_x,ball_y,vx,vy;
  int paddle_x;                 /* centro */
  unsigned char bricks[BRICK_ROWS][BRICK_COLS];
  int score,lives,level,state;  /* 0 pronto,1 jogando,2 pausa,3 fim,4 venceu */
  long last_ms;
} Breakout;
void breakout_init(Breakout*b);
void breakout_draw(const Breakout*b,const LuzDraw*d);
void breakout_key(Breakout*b,int key);
void breakout_touch(Breakout*b,int x,int y,int phase,long now_ms);
int  breakout_tick(Breakout*b,long now_ms);
#endif
