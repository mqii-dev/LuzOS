/* Leitor LuzOS v8: TXT leve e EPUB simples (texto extraido do
 * XHTML do spine, via ZIP+inflate proprios). Paginacao por
 * largura, tamanho de fonte ajustavel, progresso e marcador
 * persistido (arquivo .luzpos ao lado do livro). Sem imagens
 * internas do EPUB (rotulado); teto de 2 MB de texto p/ 256 MB. */
#ifndef APP_READER_H
#define APP_READER_H
#include "luz_draw.h"
typedef struct{
  char path[640];
  char title[128];
  char *text; long text_len;      /* UTF-8, paragrafos com \n\n */
  long *line_off; int n_lines, cap_lines; /* inicio de cada linha visual */
  int scale;                      /* 2..4 */
  int page;                       /* primeira linha da pagina */
  int lines_per_page;
  char status[128];
  int is_epub;
} Reader;
void reader_init(Reader*r);
void reader_free(Reader*r);
int  reader_open(Reader*r,const char*path);   /* .txt ou .epub */
void reader_draw(const Reader*r,const LuzDraw*d);
void reader_key(Reader*r,int key);
void reader_touch(Reader*r,int x,int y,int phase,long now_ms);
int  reader_progress_pct(const Reader*r);
/* Extracao EPUB exposta p/ teste: malloc'd ou NULL. */
char*reader_epub_extract(const unsigned char*zip,long zip_len,
                         char*title,size_t title_n,long*out_len);
#endif
