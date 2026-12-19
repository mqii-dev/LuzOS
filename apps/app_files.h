/* Arquivos LuzOS v8: navegador de pastas de verdade.
 * Navega (pastas primeiro), abre texto no Leitor embutido,
 * abre imagem PPM/BMP/PNG (decoder PNG proprio via inflate),
 * apaga e renomeia COM confirmacao (renomear usa teclado na
 * tela). Recusa apagar a raiz da navegacao e "..".
 * Escrita real no disco: no aparelho depende do rootfs montado
 * gravavel (initramfs atual e volatil; NAND e etapa futura). */
#ifndef APP_FILES_H
#define APP_FILES_H
#include "luz_draw.h"
#include "luz_kb.h"
#include "app_reader.h"
#define FILES_MAX 256
typedef struct{char name[160];int is_dir;long size;} FileEntry;
typedef struct{
  char root[512];        /* nao navega acima daqui */
  char cwd[640];
  FileEntry entries[FILES_MAX]; int n,sel,scroll;
  int mode;              /* 0 lista 1 texto 2 imagem 3 confirma apagar 4 renomear */
  Reader reader;
  /* imagem decodificada ja reduzida p/ caber na tela */
  uint32_t *img; int img_w,img_h;
  char img_name[160];
  char rename_buf[160]; LuzKb kb;
  char status[160];
} Files;
void files_init(Files*f,const char*root); /* NULL = $LUZ_HOME ou . */
void files_free(Files*f);
void files_refresh(Files*f);
int  files_enter(Files*f,int idx);        /* pasta ou arquivo */
int  files_up(Files*f);
int  files_delete_sel(Files*f);           /* sem confirmar (UI confirma) */
int  files_rename_sel(Files*f,const char*new_name);
void files_draw(const Files*f,const LuzDraw*d);
void files_key(Files*f,int key);
void files_touch(Files*f,int x,int y,int phase,long now_ms);
/* Decoder de imagem exposto p/ teste: PPM/BMP/PNG -> RGB 0xRRGGBB
 * reduzido a max_w x max_h. malloc'd ou NULL. */
uint32_t*files_decode_image(const char*path,int max_w,int max_h,int*out_w,int*out_h);
#endif
