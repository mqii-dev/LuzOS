/* luz_kb: teclado na tela compartilhado (Notas, renomear em Arquivos).
 * Layout qwerty + numeros/simbolos, maiusculas com shift, acentos
 * comuns do pt-BR numa fileira propria. Desenho por LuzDraw, toque
 * por hit-test; o app dono recebe o caractere (UTF-8) ou acao.
 * Depende de touch provado no aparelho para uso real; no host e
 * testado com toques simulados e tambem aceita teclado fisico. */
#ifndef LUZ_KB_H
#define LUZ_KB_H
#include "luz_draw.h"

typedef struct{int shift; int symbols;} LuzKb;
/* Acoes especiais devolvidas por luz_kb_touch (senao, bytes UTF-8). */
enum{LUZ_KB_NONE=0,LUZ_KB_CHAR=1,LUZ_KB_BACKSPACE=2,LUZ_KB_ENTER=3,LUZ_KB_SPACE=4};
#define LUZ_KB_Y 640            /* topo do teclado na tela 640x960 */
#define LUZ_KB_HEIGHT (LUZ_H-LUZ_KB_Y-40)

void luz_kb_init(LuzKb*kb);
void luz_kb_draw(const LuzKb*kb,const LuzDraw*d);
/* Toque (down). Se LUZ_KB_CHAR, out recebe o caractere UTF-8 (NUL-term). */
int  luz_kb_touch(LuzKb*kb,int x,int y,char out[8]);
#endif
