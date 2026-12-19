/* Musica local LuzOS v8: biblioteca MP3 (varredura recursiva),
 * ID3v1/v2 (titulo/artista/album), duracao por frames MPEG,
 * fila, aleatorio, repetir, tela de reproducao.
 *
 * DECODIFICACAO/AUDIO - estado honesto:
 *  - este modulo NAO embute decoder MP3 proprio (escrever um
 *    Layer III correto do zero nao e viavel com seguranca aqui);
 *  - ele detecta um motor externo no PATH (mpg123 ou ffmpeg,
 *    ambos existem p/ Alpine ARMv7) e sabe canalizar PCM s16le
 *    dele para um sink (aplay/ALSA) quando existir;
 *  - no iPod, a reproducao depende AINDA do driver de audio
 *    CS42L59 (I2C/I2S), nao provado no aparelho. Sem motor ou
 *    sem sink, a UI diz isso em vez de fingir que toca;
 *  - alternativa futura avaliada: vendorizar minimp3 (CC0,
 *    arquivo unico, leve p/ ARMv7) apos auditoria de licenca.
 * No host, o smoke decodifica um MP3 real via ffmpeg. */
#ifndef APP_MUSIC_H
#define APP_MUSIC_H
#include "luz_draw.h"
#define MUSIC_MAX 512
typedef struct{
  char path[640]; char title[96]; char artist[96]; char album[96];
  int duration_s, bitrate_kbps, samplerate;
} Track;
typedef struct{
  Track tracks[MUSIC_MAX]; int n,sel,scroll;
  int queue[MUSIC_MAX]; int q_len,q_pos;   /* fila = ordem de reproducao */
  int cur;                 /* indice em tracks, -1 nenhum */
  int playing, shuffle, repeat; /* repeat 0 nao 1 fila 2 uma */
  long started_ms, paused_accum_ms, pause_start_ms;
  int view;                /* 0 biblioteca, 1 tocando */
  char dir[512];
  char backend[128];       /* motor detectado ou "nenhum" */
  char status[160];
  unsigned rng;
} Music;
void music_init(Music*m,const char*dir); /* NULL = $LUZ_HOME/musica */
int  music_scan(Music*m);                /* retorna nº de faixas */
void music_play_index(Music*m,int idx,long now_ms);
void music_next(Music*m,long now_ms);
void music_prev(Music*m,long now_ms);
void music_toggle_pause(Music*m,long now_ms);
long music_position_ms(const Music*m,long now_ms);
int  music_tick(Music*m,long now_ms);    /* avanca fila no fim da faixa */
/* Parser MP3/ID3 exposto p/ teste. 1=ok. */
int  music_probe_file(const char*path,Track*out);
/* Decodifica via motor externo p/ PCM e conta bytes (smoke host).
 * Retorna bytes PCM ou -1 sem motor. Nao toca som. */
long music_decode_probe(const char*path);
void music_draw(const Music*m,const LuzDraw*d);
void music_key(Music*m,int key,long now_ms);
void music_touch(Music*m,int x,int y,int phase,long now_ms);
#endif
