/* Notas LuzOS v8: notas .txt de verdade em pasta (padrao
 * $LUZ_HOME/notas ou ./notas no host; no aparelho, pasta do
 * rootfs). Lista, cria, edita com teclado na tela, salva em
 * arquivo, apaga com confirmacao. Titulo = 1a linha.
 * Digitacao por toque depende do driver de touch (nao provado);
 * teclado fisico/setas funcionam no host e via evdev. */
#ifndef APP_NOTES_H
#define APP_NOTES_H
#include "luz_draw.h"
#include "luz_kb.h"
#define NOTES_MAX 64
#define NOTE_TEXT_MAX 8192
typedef struct{
  char dir[512];
  char names[NOTES_MAX][128];   /* arquivos .txt */
  int n, sel, scroll;
  int editing;                  /* 0 lista, 1 editor, 2 confirma apagar */
  char cur[128];                /* arquivo aberto */
  char text[NOTE_TEXT_MAX];
  int cursor;                   /* byte offset */
  LuzKb kb;
  char status[96];
} Notes;
void notes_init(Notes*nt,const char*dir); /* dir NULL = padrao */
void notes_refresh(Notes*nt);
int  notes_create(Notes*nt);              /* cria e abre p/ editar */
int  notes_open(Notes*nt,int idx);
int  notes_save(Notes*nt);                /* grava texto atual */
int  notes_delete(Notes*nt,int idx);      /* apaga arquivo (sem confirmar) */
void notes_draw(const Notes*nt,const LuzDraw*d);
void notes_key(Notes*nt,int key);
void notes_touch(Notes*nt,int x,int y,int phase,long now_ms);
#endif
