/* luz_zip: leitor ZIP minimo + inflate (RFC 1951) proprio, sem
 * dependencias, para o leitor EPUB e para PNG em Arquivos.
 * Suporta metodos stored (0) e deflate (8), ZIP64 nao (arquivos
 * de livro/foto cabem folgado), sem criptografia. Limites duros de
 * tamanho para nao estourar os 256 MB do aparelho. */
#ifndef LUZ_ZIP_H
#define LUZ_ZIP_H
#include <stddef.h>

/* Descomprime um fluxo deflate cru. Retorna bytes escritos ou -1. */
long luz_inflate(const unsigned char*in,size_t in_len,
                 unsigned char*out,size_t out_cap);
/* Extrai `name` do ZIP em memoria. Retorna malloc'd (free do
 * chamador) ou NULL; *out_len recebe o tamanho. */
unsigned char*luz_zip_extract(const unsigned char*zip,size_t zip_len,
                              const char*name,size_t*out_len);
/* Lista nomes do ZIP: chama cb(nome,ctx) p/ cada entrada. Retorna nº. */
int luz_zip_list(const unsigned char*zip,size_t zip_len,
                 void(*cb)(const char*name,void*ctx),void*ctx);
#endif
