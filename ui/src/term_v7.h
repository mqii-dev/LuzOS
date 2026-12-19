/* term_v7: modulo de terminal do LuzOS (Linux no iPod touch 4, A4/256 MB).
 *
 * Modulo reutilizavel e testavel no host, SEM dependencias alem da libc
 * POSIX. Nao conhece framebuffer, evdev nem a fonte da UI: desenho e
 * feito por callbacks (retangulo/texto) e entrada chega por funcoes.
 * A integracao em n81_ui_v3.c e do coordenador; este arquivo nao a toca.
 *
 * O que faz:
 *  - buffer de linhas rolavel (anel fixo, sem malloc, ~26 KB por Term);
 *  - linha de comando editavel: inserir, apagar (backspace/delete),
 *    cursor esquerda/direita/home/end, Ctrl-A/E/U/K/L/C, historico
 *    simples (setas cima/baixo, preserva o rascunho);
 *  - execucao REAL via fork/exec de /bin/sh -c, stdout+stderr num pipe
 *    nao-bloqueante: a UI chama term_poll(t,0) no loop dela (ou poe
 *    term_poll_fd(t) no proprio poll()) e nunca trava esperando comando;
 *  - timeout por comando (padrao 30 s) com SIGTERM -> SIGKILL no grupo
 *    de processos; Ctrl-C / tecla ^C interrompe (SIGINT, depois TERM,
 *    depois KILL a cada novo ^C);
 *  - layout + desenho + hit-test do teclado na tela para 640x960
 *    (numeros, simbolos de shell, qwerty, espaco, enter, apagar...),
 *    pronto para quando o touch acordar.
 * Comandos como ls, cat, ip, iw, wifi-test e "dmesg | tail" funcionam
 * se existirem no sistema: nao ha lista branca, e um shell de verdade
 * (pipes, redirecionamento, variaveis, glob). Builtins proprios apenas
 * onde o estado precisa sobreviver entre comandos: cd, clear, help,
 * history, pwd.
 *
 * Limites honestos (ver tambem o fim deste cabecalho):
 *  - sem PTY: stdin do comando e /dev/null, entao programas interativos
 *    (vi, top, ssh, read) nao funcionam; alguns programas bufferizam a
 *    saida quando ela e pipe e so despejam no fim;
 *  - sequencias ANSI sao removidas (sem cores nem cursor enderecavel);
 *  - um comando por vez; submeter com outro rodando e recusado.
 *
 * Compilar o teste no host:
 *   gcc -O2 -Wall -Wextra -DTERM_TEST_MAIN -o /tmp/term_v7_test \
 *       term_v7.c && /tmp/term_v7_test
 * Na UI: compilar term_v7.c junto e chamar as funcoes abaixo.
 */
#ifndef TERM_V7_H
#define TERM_V7_H

#include <stdint.h>
#include <stdio.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------- geometria (framebuffer 640x960) ---------- */
#define TERM_SCREEN_W 640
#define TERM_SCREEN_H 960
/* Painel do terminal: abaixo da barra de status, acima do teclado. */
#define TERM_PANEL_X 12
#define TERM_PANEL_Y 64
#define TERM_PANEL_W 616
#define TERM_PANEL_BOTTOM_KB 536   /* com teclado visivel */
#define TERM_PANEL_BOTTOM_FULL 928 /* sem teclado */
/* Texto na escala 2 da fonte da UI: avanco 12 px, altura 14 px. */
#define TERM_TEXT_SCALE 2
#define TERM_CHAR_W 12
#define TERM_LINE_H 20
#define TERM_COLS 49 /* (616 - 2*12 de margem) / 12 = 49 colunas */
/* Teclado na tela: 7 linhas x 56 px, teclas de 57x49 px (alvo de toque
 * confortavel), vao de 6 px na horizontal e 7 px na vertical.
 * Ocupa y=544..929; a home bar da UI (y=934) nao fica coberta. */
#define TERM_KB_X 8
#define TERM_KB_Y 544
#define TERM_KB_W 624
#define TERM_KB_ROWS 7
#define TERM_KB_ROW_H 56
#define TERM_KB_KEY_H 49
#define TERM_KB_GAP 6
#define TERM_KB_MAX_KEYS 80

/* ---------- capacidades ---------- */
#define TERM_MAX_LINES 300  /* linhas de scrollback (anel) */
#define TERM_LINE_LEN 56    /* bytes por linha guardada (>= TERM_COLS) */
#define TERM_INPUT_MAX 256  /* bytes da linha de comando */
#define TERM_HIST_MAX 32    /* comandos no historico */
#define TERM_DEFAULT_TIMEOUT_MS 30000

typedef struct {
  /* scrollback: anel de linhas ja quebradas em TERM_COLS */
  char lines[TERM_MAX_LINES][TERM_LINE_LEN];
  int line_head;  /* indice da linha mais antiga */
  int line_count; /* 0..TERM_MAX_LINES */
  char cur[TERM_LINE_LEN]; /* linha de saida ainda sem '\n' */
  int cur_len;
  int esc_state;  /* maquina de estados p/ remover ANSI da saida */
  int scroll;     /* linhas roladas para cima a partir do fim */
  /* linha de comando editavel */
  char input[TERM_INPUT_MAX];
  int input_len;
  int cursor; /* 0..input_len */
  char hist[TERM_HIST_MAX][TERM_INPUT_MAX];
  int hist_count;
  int hist_pos; /* -1 = editando rascunho; senao indice no historico */
  char draft[TERM_INPUT_MAX];
  int in_esc; /* parser de ESC [ ... vindo do stdin */
  /* processo filho */
  pid_t pid;       /* -1 = nenhum comando rodando */
  int out_fd;      /* pipe de saida (nao-bloqueante), -1 = fechado */
  long deadline_ms;  /* quando o timeout dispara (monotonico) */
  long kill_at_ms;   /* quando escalar p/ SIGKILL apos SIGTERM */
  int timeout_ms;    /* timeout configurado por comando */
  int timed_out;
  int interrupt_count;
  int last_exit;     /* codigo de saida do ultimo comando, -1 = nenhum */
  int kb_shift;      /* shift do teclado na tela (um toque, so 1 tecla) */
} Term;

/* Retornos de term_input_* / term_kb_press: bits combinaveis. */
enum {
  TERM_ACT_NONE = 0,
  TERM_ACT_REDRAW = 1,    /* algo mudou na tela */
  TERM_ACT_SUBMITTED = 2, /* Enter: comando submetido (talvez rodando) */
  TERM_ACT_INTERRUPT = 4  /* ^C com comando rodando */
};
/* Retornos de term_poll: bits combinaveis. */
enum {
  TERM_POLL_IDLE = 0,
  TERM_POLL_OUTPUT = 1,  /* chegou saida nova no buffer */
  TERM_POLL_RUNNING = 2, /* comando ainda rodando */
  TERM_POLL_DONE = 4,    /* comando terminou nesta chamada */
  TERM_POLL_TIMEOUT = 8  /* terminou por timeout */
};
/* Retornos de term_submit. */
enum {
  TERM_SUBMIT_STARTED = 0,  /* processo filho lancado */
  TERM_SUBMIT_BUILTIN = 1,  /* cd/clear/help/history/pwd, ja resolvido */
  TERM_SUBMIT_EMPTY = 2,    /* linha vazia, nada a fazer */
  TERM_SUBMIT_BUSY = -1,    /* ja ha comando rodando */
  TERM_SUBMIT_ERROR = -2    /* pipe/fork falhou (mensagem no buffer) */
};

/* Teclas logicas (evdev traduzido pelo coordenador, ou teclado na tela). */
typedef enum {
  TERM_KEY_NONE = 0,
  TERM_KEY_CHAR, /* usa o campo ch */
  TERM_KEY_ENTER,
  TERM_KEY_BACKSPACE,
  TERM_KEY_DELETE,
  TERM_KEY_LEFT,
  TERM_KEY_RIGHT,
  TERM_KEY_HOME,
  TERM_KEY_END,
  TERM_KEY_HIST_UP,
  TERM_KEY_HIST_DOWN,
  TERM_KEY_TAB,
  TERM_KEY_SHIFT,
  TERM_KEY_CTRL_C,
  TERM_KEY_SCROLL_UP,
  TERM_KEY_SCROLL_DOWN
} TermKeyAction;

/* ---------- ciclo de vida e buffer ---------- */
void term_init(Term *t);
void term_clear(Term *t); /* limpa scrollback (builtin clear / Ctrl-L) */
/* Acrescenta uma linha pronta (quebra em TERM_COLS se passar). */
void term_puts_line(Term *t, const char *s);
/* Alimenta saida bruta de comando: trata \n \r \t \b, remove ANSI,
 * quebra linhas longas. Seguro chamar com pedacos parciais. */
void term_feed(Term *t, const char *buf, int len);
int term_line_count(const Term *t);
/* Linha idx a partir da mais antiga (0..count-1); NULL fora do alcance.
 * A linha parcial atual (sem '\n') conta como ultima se tiver conteudo. */
const char *term_line(const Term *t, int idx);
/* Rolagem: delta positivo sobe no historico, negativo desce. */
void term_scroll(Term *t, int delta);
void term_dump(const Term *t, FILE *out); /* buffer + prompt, p/ teste */

/* ---------- edicao da linha de comando ---------- */
const char *term_input(const Term *t);
int term_cursor(const Term *t);
/* Um byte de entrada: imprimivel, \n/\r, 127/8, Ctrl-A/E/U/K/L/C e
 * sequencias ESC [ A/B/C/D/H/F e ESC [ 3~ / 5~ / 6~ (stdin). */
int term_input_char(Term *t, int ch);
/* Tecla logica ja traduzida (evdev / teclado na tela). */
int term_input_key(Term *t, TermKeyAction act, int ch);

/* ---------- execucao ---------- */
int term_running(const Term *t);
int term_last_exit(const Term *t);
void term_set_timeout(Term *t, int timeout_ms); /* 0 = sem timeout */
/* Submete a linha atual (eco "$ cmd" no buffer, entra no historico). */
int term_submit(Term *t);
/* Submete um comando dado (atalho p/ testes e botoes de atalho). */
int term_submit_cmd(Term *t, const char *cmd);
/* Avanca o comando rodando sem travar: poll com ate wait_ms (use 0 no
 * loop da UI), le no maximo ~16 KB por chamada e checa timeout/fim. */
int term_poll(Term *t, int wait_ms);
/* fd para o coordenador incluir no poll() dele junto de stdin/evdev;
 * -1 quando nada roda. Depois de acordar, chamar term_poll(t,0). */
int term_poll_fd(const Term *t);
/* Ms ate o proximo evento interno (timeout/kill), -1 se nada roda;
 * serve de timeout do poll() da UI. */
int term_next_timeout_ms(const Term *t);
/* ^C: SIGINT no grupo; repetir escala p/ SIGTERM e SIGKILL. */
int term_interrupt(Term *t);
/* Bloqueante, SO para harness de teste/CLI (nunca no loop da UI):
 * submete cmd e espera terminar (respeita o timeout configurado). */
int term_run_blocking(Term *t, const char *cmd);

/* ---------- desenho por callbacks ---------- */
/* Cores 0x00RRGGBB, mesmo formato do px da UI. */
typedef struct {
  uint32_t panel_bg, fg, accent, prompt_fg;
  uint32_t kb_bg, key_bg, key_fg, key_special_bg, key_pressed_bg;
} TermPalette;
TermPalette term_palette_default(void);

typedef struct {
  void *ctx;
  void (*rect)(void *ctx, int x, int y, int w, int h, uint32_t col);
  /* Mesmo contrato do text() da UI sem alpha/bold: (x,y) e o canto
   * superior esquerdo, scale 2 => avanco 12 px por caractere. */
  void (*text)(void *ctx, int x, int y, const char *s, int scale,
               uint32_t col);
  /* Opcional (NULL = strlen*6*scale-scale, metricas da fonte da UI). */
  int (*text_w)(void *ctx, const char *s, int scale);
} TermDraw;

/* Desenha painel + linhas visiveis + prompt com cursor. Funcao pura:
 * so chama os callbacks, nao le relogio nem entrada. cursor_visible
 * permite ao coordenador piscar o cursor no ritmo dele. */
void term_draw(const Term *t, const TermDraw *d, const TermPalette *pal,
               int kb_visible, int cursor_visible);

/* ---------- teclado na tela (640x960) ---------- */
typedef struct {
  int x, y, w, h;
  char label[8];        /* rotulo a desenhar (ja com shift aplicado) */
  int ch;               /* caractere a inserir, ou 0 se for acao */
  TermKeyAction action; /* TERM_KEY_CHAR quando ch != 0 */
} TermKbKey;

/* Preenche out[] com todas as teclas (linhas: numeros, simbolos x2,
 * qwerty, asdf, shift+zxcvbnm+apagar, tab/^C/historico/espaco/enter).
 * Com shift=1, rotulos e ch refletem maiusculas e simbolos do shift
 * (ex.: 1->!, -->+, .->,, |->\, ~->`). Juntas, as teclas cobrem toda a
 * pontuacao ASCII de shell. Retorna o numero de teclas. */
int term_kb_layout(TermKbKey *out, int max, int shift);
/* Indice da tecla sob (x,y), ou -1. Se key_out != NULL, copia a tecla. */
int term_kb_hit(int x, int y, int shift, TermKbKey *key_out);
/* Desenha o teclado; pressed = indice pressionado p/ realce, ou -1. */
void term_kb_draw(const Term *t, const TermDraw *d, const TermPalette *pal,
                  int pressed);
/* Toque em (x,y): aplica a tecla (insere/apaga/enter/shift/historico/
 * ^C) e retorna bits TERM_ACT_*. Shift vale por uma tecla de caractere. */
int term_kb_press(Term *t, int x, int y);

/* ---------- integracao sugerida em n81_ui_v3.c (coordenador) ----------
 * static Term term; // estatico, nao na pilha (sao ~26 KB)
 * term_init(&term); // uma vez
 * Adaptadores (Canvas/text/rect ja existem na UI):
 *   static void ad_rect(void*c,int x,int y,int w,int h,uint32_t col)
 *     { rect((Canvas*)c,x,y,w,h,col,255); } // ou rrect(...,8,col,255)
 *   static void ad_text(void*c,int x,int y,const char*s,int sc,uint32_t col)
 *     { text((Canvas*)c,x,y,s,sc,col,255,0); }
 *   TermDraw d={canvas,ad_rect,ad_text,NULL};
 *   TermPalette pal=term_palette_default();
 *   term_draw(&term,&d,&pal,1,cursor_visivel);
 *   term_kb_draw(&term,&d,&pal,tecla_pressionada);
 * No loop de poll() que ja existe: incluir term_poll_fd(&term) no
 * conjunto (quando >=0), usar term_next_timeout_ms() como teto do
 * timeout, e a cada volta chamar term_poll(&term,0); se retornar
 * TERM_POLL_OUTPUT|DONE, redesenhar. Entrada fisica: traduzir evdev
 * para term_input_key() (letras/digitos via TERM_KEY_CHAR) ou repassar
 * bytes do stdin para term_input_char(). Toque futuro: no evento de
 * toque dentro do app Terminal, term_kb_press(&term,x,y).
 * Cuidado: Esc hoje volta para a home; com o Terminal focado, nao
 * repassar Esc solto para term_input_char() (ele espera o resto da
 * sequencia) -- ou repassar so sequencias completas.
 *
 * FONTE: a stroke_glyph() atual nao tem glifos para | ; & * ~ " [ ] { }
 * \ ` ^ # @ -- essas teclas e saidas de comando com esses caracteres
 * sairiam em branco. Sugestoes de polilinhas na mesma grade 8x12
 * (conferir visualmente antes de adotar):
 *   '|' "40 4c"            ';' "43 44;48 3c"     '&' "62 41 21 44 68 8a 6c 2c 09 26 56 88"
 *   '*' "40 4c;03 83;09 89" '~' "08 26 46 68 88" '"' "23 25;63 65"
 *   '[' "62 22 2a 6a"      ']' "22 62 6a 2a"     '{' "62 32 34 14 34 36 32 3a 62 3c"
 *   '}' "22 52 54 74 54 56 52 5a 22 5c"          '\\' "00 8c"
 *   '`' "40 22"            '^' "06 40 86"        '#' "23 2a;63 6a;04 84;08 88"
 *   '@' "81 40 12 06 1a 4c 7b 89 87 57;46 43 63 66 46"
 */

#ifdef __cplusplus
}
#endif
#endif /* TERM_V7_H */
