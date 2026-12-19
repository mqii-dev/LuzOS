/* Calculadora LuzOS v8: expressoes com + - * / % ^ parenteses,
 * raiz, historico, toque e botoes/setas. Sem dependencias alem
 * da libc. Nao depende de touch/audio provados para a logica;
 * a digitacao por toque depende do driver de touch. */
#ifndef APP_CALC_H
#define APP_CALC_H
#include "luz_draw.h"
typedef struct{
  char expr[128];       /* expressao sendo digitada */
  char result[64];      /* ultimo resultado formatado */
  char history[5][96];  /* ultimas contas */
  int n_history, sel;   /* sel = tecla focada (setas/botoes) */
  int error;
} Calc;
void calc_init(Calc*c);
void calc_draw(const Calc*c,const LuzDraw*d);
void calc_key(Calc*c,int key);                 /* digitos/operadores/setas */
void calc_touch(Calc*c,int x,int y,int phase,long now_ms);
/* Avalia expressao; 1=ok. Exposto p/ testes. */
int  calc_eval(const char*expr,double*out);
#endif
