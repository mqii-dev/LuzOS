/* Gravador de voz LuzOS v8: APENAS UI honesta.
 * Nao grava nada: o microfone depende do codec CS42L59 via
 * I2C/I2S, driver ainda nao provado no aparelho. O botao de
 * gravar fica desabilitado e a tela explica o que falta.
 * Lista gravacoes .wav existentes na pasta, se houver. */
#ifndef APP_RECORDER_H
#define APP_RECORDER_H
#include "luz_draw.h"
typedef struct{
  char dir[512];
  char files[32][128]; int n;
  int tried;               /* usuario tentou gravar */
} Recorder;
void recorder_init(Recorder*r,const char*dir);
void recorder_draw(const Recorder*r,const LuzDraw*d);
void recorder_key(Recorder*r,int key);
void recorder_touch(Recorder*r,int x,int y,int phase,long now_ms);
#endif
