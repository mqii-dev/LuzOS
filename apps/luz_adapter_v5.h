/* luz_adapter_v5: liga os apps da v8 ao renderer da UI v5
 * (ui-test/src/n81_ui_v5.c) SEM modificar a v5.
 *
 * Uso na copia de trabalho da integracao (ver INTEGRATION.md):
 * incluir este header DEPOIS das primitivas de desenho da v5
 * (Canvas, rect, rrect, circle, ring, line, text) e chamar
 * luz_draw_from_canvas(&canvas) para obter um LuzDraw.
 * O harness de preview (preview/preview_main.c) define primitivas
 * com as mesmas assinaturas e inclui este header, provando que
 * ele compila contra essa superficie. */
#ifndef LUZ_ADAPTER_V5_H
#define LUZ_ADAPTER_V5_H
#include "luz_draw.h"

static void adp_rect(void*ctx,int x,int y,int w,int h,uint32_t col,int a){
  rect((Canvas*)ctx,x,y,w,h,col,a);
}
static void adp_rrect(void*ctx,int x,int y,int w,int h,int r,uint32_t col,int a){
  rrect((Canvas*)ctx,x,y,w,h,r,col,a);
}
static void adp_circle(void*ctx,int cx,int cy,int r,uint32_t col,int a){
  circle((Canvas*)ctx,cx,cy,r,col,a);
}
static void adp_ring(void*ctx,int cx,int cy,int r,int th,uint32_t col,int a){
  ring((Canvas*)ctx,cx,cy,r,th,col,a);
}
static void adp_line(void*ctx,int x0,int y0,int x1,int y1,int th,uint32_t col,int a){
  line((Canvas*)ctx,x0,y0,x1,y1,th,col,a);
}
static void adp_text(void*ctx,int x,int y,const char*s,int scale,
                     uint32_t col,int a,int bold){
  text((Canvas*)ctx,x,y,s,scale,col,a,bold);
}
static LuzDraw luz_draw_from_canvas(Canvas*c){
  LuzDraw d;
  d.ctx=c;
  d.rect=adp_rect; d.rrect=adp_rrect; d.circle=adp_circle;
  d.ring=adp_ring; d.line=adp_line; d.text=adp_text;
  return d;
}
#endif
