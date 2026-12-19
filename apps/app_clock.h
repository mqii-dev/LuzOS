/* Relogio LuzOS v8: alarme (persistido em arquivo), cronometro
 * com voltas e timer regressivo. O toque do alarme/timer e
 * VISUAL por enquanto: som depende do driver de audio CS42L59,
 * ainda nao provado no aparelho (rotulado na tela). */
#ifndef APP_CLOCK_H
#define APP_CLOCK_H
#include "luz_draw.h"
typedef struct{
  int tab;                 /* 0 alarme, 1 cronometro, 2 timer */
  /* alarme */
  int alarm_h, alarm_m, alarm_on, alarm_ringing, alarm_fired_min;
  char cfg_path[512];
  /* cronometro */
  long sw_start_ms, sw_accum_ms; int sw_running;
  long laps[8]; int n_laps;
  /* timer */
  long timer_total_ms, timer_end_ms, timer_left_ms;
  int timer_running, timer_done;
  long last_now_ms;
} Clock;
void clock_init(Clock*c,const char*cfg_path); /* NULL = padrao */
void clock_save(const Clock*c);
void clock_draw(const Clock*c,const LuzDraw*d);
void clock_key(Clock*c,int key);
/* wall_sod = segundos do dia (hora local) p/ alarme; -1 = ignora */
int  clock_tick(Clock*c,long now_ms,int wall_sod);
void clock_touch(Clock*c,int x,int y,int phase,long now_ms);
long clock_sw_elapsed(const Clock*c,long now_ms);
long clock_timer_left(const Clock*c,long now_ms);
#endif
