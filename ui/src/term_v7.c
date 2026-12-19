/* term_v7: implementacao do modulo de terminal do LuzOS.
 * Ver term_v7.h para API, geometria, integracao e limites.
 * Sem malloc: todo o estado vive no Term do chamador (~26 KB). */
#define _POSIX_C_SOURCE 200809L
#include "term_v7.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>

static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}
static int clampi(int v, int a, int b) { return v < a ? a : v > b ? b : v; }

/* ---------- buffer de linhas ---------- */
void term_init(Term *t) {
  memset(t, 0, sizeof *t);
  t->pid = -1;
  t->out_fd = -1;
  t->hist_pos = -1;
  t->last_exit = -1;
  t->timeout_ms = TERM_DEFAULT_TIMEOUT_MS;
  term_puts_line(t, "LuzOS Terminal - digite 'help' para ajuda");
}

void term_clear(Term *t) {
  t->line_head = 0;
  t->line_count = 0;
  t->cur_len = 0;
  t->cur[0] = 0;
  t->scroll = 0;
}

static void push_line(Term *t, const char *s, int len) {
  if (len >= TERM_LINE_LEN) len = TERM_LINE_LEN - 1;
  int idx;
  if (t->line_count < TERM_MAX_LINES) {
    idx = (t->line_head + t->line_count) % TERM_MAX_LINES;
    t->line_count++;
  } else {
    idx = t->line_head; /* anel cheio: sobrescreve a mais antiga */
    t->line_head = (t->line_head + 1) % TERM_MAX_LINES;
  }
  memcpy(t->lines[idx], s, (size_t)len);
  t->lines[idx][len] = 0;
  /* Se o usuario rolou para cima, mantem a vista onde estava. */
  if (t->scroll > 0 && t->scroll < t->line_count - 1) t->scroll++;
}

static void flush_cur(Term *t) {
  push_line(t, t->cur, t->cur_len);
  t->cur_len = 0;
  t->cur[0] = 0;
}

void term_feed(Term *t, const char *buf, int len) {
  for (int i = 0; i < len; i++) {
    unsigned char c = (unsigned char)buf[i];
    /* Remocao de sequencias ANSI (CSI, OSC, charset): sem cores/cursor. */
    if (t->esc_state == 1) { /* apos ESC */
      t->esc_state = (c == '[') ? 2 : (c == ']') ? 3
                     : (c == '(' || c == ')') ? 5 : 0;
      continue;
    }
    if (t->esc_state == 2) { /* CSI: termina em byte 0x40..0x7E */
      if (c >= 0x40 && c <= 0x7e) t->esc_state = 0;
      continue;
    }
    if (t->esc_state == 3) { /* OSC: termina em BEL ou ESC \ */
      if (c == 7) t->esc_state = 0;
      else if (c == 27) t->esc_state = 4;
      continue;
    }
    if (t->esc_state == 4) { t->esc_state = 0; continue; }
    if (t->esc_state == 5) { t->esc_state = 0; continue; }

    if (c == 27) { t->esc_state = 1; continue; }
    if (c == '\n') { flush_cur(t); continue; }
    if (c == '\r') { t->cur_len = 0; t->cur[0] = 0; continue; }
    if (c == '\b') {
      if (t->cur_len > 0) t->cur[--t->cur_len] = 0;
      continue;
    }
    if (c == '\t') {
      int n = 4 - (t->cur_len % 4);
      while (n-- > 0) term_feed(t, " ", 1);
      continue;
    }
    if (c < 32 || c == 127) continue; /* outros controles: ignora */
    /* Quebra em TERM_COLS, sem partir um caractere UTF-8 no meio. */
    if (t->cur_len >= TERM_COLS && (c & 0xc0) != 0x80) flush_cur(t);
    if (t->cur_len < TERM_LINE_LEN - 1) {
      t->cur[t->cur_len++] = (char)c;
      t->cur[t->cur_len] = 0;
    }
  }
}

void term_puts_line(Term *t, const char *s) {
  if (t->cur_len > 0) flush_cur(t);
  term_feed(t, s, (int)strlen(s));
  term_feed(t, "\n", 1);
}

int term_line_count(const Term *t) {
  return t->line_count + (t->cur_len > 0 ? 1 : 0);
}

const char *term_line(const Term *t, int idx) {
  if (idx < 0) return NULL;
  if (idx < t->line_count)
    return t->lines[(t->line_head + idx) % TERM_MAX_LINES];
  if (idx == t->line_count && t->cur_len > 0) return t->cur;
  return NULL;
}

void term_scroll(Term *t, int delta) {
  int max_scroll = term_line_count(t) - 1;
  if (max_scroll < 0) max_scroll = 0;
  t->scroll = clampi(t->scroll + delta, 0, max_scroll);
}

void term_dump(const Term *t, FILE *out) {
  int n = term_line_count(t);
  for (int i = 0; i < n; i++) fprintf(out, "%s\n", term_line(t, i));
  fprintf(out, "$ %s\n", t->input);
}

/* ---------- edicao da linha de comando ---------- */
const char *term_input(const Term *t) { return t->input; }
int term_cursor(const Term *t) { return t->cursor; }

static void input_load(Term *t, const char *s) {
  snprintf(t->input, sizeof t->input, "%s", s);
  t->input_len = (int)strlen(t->input);
  t->cursor = t->input_len;
}

static int input_insert(Term *t, int ch) {
  if (t->input_len >= TERM_INPUT_MAX - 1) return TERM_ACT_NONE;
  memmove(t->input + t->cursor + 1, t->input + t->cursor,
          (size_t)(t->input_len - t->cursor + 1));
  t->input[t->cursor++] = (char)ch;
  t->input_len++;
  return TERM_ACT_REDRAW;
}

static int hist_move(Term *t, int dir) {
  if (dir < 0) { /* cima: comando anterior */
    if (t->hist_count == 0) return TERM_ACT_NONE;
    if (t->hist_pos < 0) {
      snprintf(t->draft, sizeof t->draft, "%s", t->input);
      t->hist_pos = t->hist_count - 1;
    } else if (t->hist_pos > 0) {
      t->hist_pos--;
    } else {
      return TERM_ACT_NONE;
    }
    input_load(t, t->hist[t->hist_pos]);
  } else { /* baixo: proximo / volta ao rascunho */
    if (t->hist_pos < 0) return TERM_ACT_NONE;
    t->hist_pos++;
    if (t->hist_pos >= t->hist_count) {
      t->hist_pos = -1;
      input_load(t, t->draft);
    } else {
      input_load(t, t->hist[t->hist_pos]);
    }
  }
  return TERM_ACT_REDRAW;
}

int term_input_key(Term *t, TermKeyAction act, int ch) {
  switch (act) {
  case TERM_KEY_CHAR:
    if ((ch >= 32 && ch < 127) || ch == '\t') return input_insert(t, ch);
    return TERM_ACT_NONE;
  case TERM_KEY_TAB:
    return input_insert(t, '\t');
  case TERM_KEY_ENTER:
    term_submit(t);
    return TERM_ACT_REDRAW | TERM_ACT_SUBMITTED;
  case TERM_KEY_BACKSPACE:
    if (t->cursor <= 0) return TERM_ACT_NONE;
    memmove(t->input + t->cursor - 1, t->input + t->cursor,
            (size_t)(t->input_len - t->cursor + 1));
    t->cursor--;
    t->input_len--;
    return TERM_ACT_REDRAW;
  case TERM_KEY_DELETE:
    if (t->cursor >= t->input_len) return TERM_ACT_NONE;
    memmove(t->input + t->cursor, t->input + t->cursor + 1,
            (size_t)(t->input_len - t->cursor));
    t->input_len--;
    return TERM_ACT_REDRAW;
  case TERM_KEY_LEFT:
    if (t->cursor > 0) t->cursor--;
    return TERM_ACT_REDRAW;
  case TERM_KEY_RIGHT:
    if (t->cursor < t->input_len) t->cursor++;
    return TERM_ACT_REDRAW;
  case TERM_KEY_HOME: t->cursor = 0; return TERM_ACT_REDRAW;
  case TERM_KEY_END: t->cursor = t->input_len; return TERM_ACT_REDRAW;
  case TERM_KEY_HIST_UP: return hist_move(t, -1);
  case TERM_KEY_HIST_DOWN: return hist_move(t, 1);
  case TERM_KEY_SHIFT:
    t->kb_shift = !t->kb_shift;
    return TERM_ACT_REDRAW;
  case TERM_KEY_CTRL_C:
    return term_interrupt(t);
  case TERM_KEY_SCROLL_UP: term_scroll(t, 10); return TERM_ACT_REDRAW;
  case TERM_KEY_SCROLL_DOWN: term_scroll(t, -10); return TERM_ACT_REDRAW;
  default: return TERM_ACT_NONE;
  }
}

int term_input_char(Term *t, int ch) {
  /* Parser de sequencias do stdin: ESC [ A/B/C/D/H/F, ESC [ 3~/5~/6~,
   * ESC O A/B/C/D/H/F. in_esc: 1=ESC, 2=CSI, 3/4/5=CSI 3/5/6, 6=SS3. */
  if (t->in_esc == 1) {
    t->in_esc = (ch == '[') ? 2 : (ch == 'O') ? 6 : 0;
    return TERM_ACT_NONE;
  }
  if (t->in_esc == 2 || t->in_esc == 6) {
    if (t->in_esc == 2 && (ch == '3' || ch == '5' || ch == '6')) {
      t->in_esc = ch - '0'; /* 3, 5 ou 6 */
      return TERM_ACT_NONE;
    }
    t->in_esc = 0;
    switch (ch) {
    case 'A': return term_input_key(t, TERM_KEY_HIST_UP, 0);
    case 'B': return term_input_key(t, TERM_KEY_HIST_DOWN, 0);
    case 'C': return term_input_key(t, TERM_KEY_RIGHT, 0);
    case 'D': return term_input_key(t, TERM_KEY_LEFT, 0);
    case 'H': return term_input_key(t, TERM_KEY_HOME, 0);
    case 'F': return term_input_key(t, TERM_KEY_END, 0);
    default: return TERM_ACT_NONE;
    }
  }
  if (t->in_esc == 3 || t->in_esc == 5 || t->in_esc == 6) {
    int param = t->in_esc;
    t->in_esc = 0;
    if (ch != '~') return TERM_ACT_NONE;
    if (param == 3) return term_input_key(t, TERM_KEY_DELETE, 0);
    if (param == 5) return term_input_key(t, TERM_KEY_SCROLL_UP, 0);
    return term_input_key(t, TERM_KEY_SCROLL_DOWN, 0);
  }
  switch (ch) {
  case 27: t->in_esc = 1; return TERM_ACT_NONE;
  case '\n': case '\r': return term_input_key(t, TERM_KEY_ENTER, 0);
  case 127: case 8: return term_input_key(t, TERM_KEY_BACKSPACE, 0);
  case 1: return term_input_key(t, TERM_KEY_HOME, 0);       /* Ctrl-A */
  case 5: return term_input_key(t, TERM_KEY_END, 0);        /* Ctrl-E */
  case 3: return term_input_key(t, TERM_KEY_CTRL_C, 0);     /* Ctrl-C */
  case 12: term_clear(t); return TERM_ACT_REDRAW;           /* Ctrl-L */
  case 21: /* Ctrl-U: apaga a linha toda */
    t->input[0] = 0; t->input_len = 0; t->cursor = 0;
    return TERM_ACT_REDRAW;
  case 11: /* Ctrl-K: apaga do cursor ao fim */
    t->input[t->cursor] = 0; t->input_len = t->cursor;
    return TERM_ACT_REDRAW;
  case 23: { /* Ctrl-W: apaga a palavra anterior */
    int end = t->cursor;
    while (end > 0 && t->input[end - 1] == ' ') end--;
    while (end > 0 && t->input[end - 1] != ' ') end--;
    memmove(t->input + end, t->input + t->cursor,
            (size_t)(t->input_len - t->cursor + 1));
    t->input_len -= t->cursor - end;
    t->cursor = end;
    return TERM_ACT_REDRAW;
  }
  case '\t': return term_input_key(t, TERM_KEY_TAB, 0);
  default:
    if (ch >= 32 && ch < 127) return input_insert(t, ch);
    return TERM_ACT_NONE;
  }
}

/* ---------- execucao ---------- */
int term_running(const Term *t) { return t->pid > 0; }
int term_last_exit(const Term *t) { return t->last_exit; }
void term_set_timeout(Term *t, int timeout_ms) {
  t->timeout_ms = timeout_ms < 0 ? 0 : timeout_ms;
}
int term_poll_fd(const Term *t) { return t->pid > 0 ? t->out_fd : -1; }

int term_next_timeout_ms(const Term *t) {
  if (t->pid <= 0) return -1;
  long now = now_ms(), best = -1;
  if (t->deadline_ms > 0 && !t->timed_out) best = t->deadline_ms - now;
  if (t->kill_at_ms > 0) {
    long d = t->kill_at_ms - now;
    if (best < 0 || d < best) best = d;
  }
  if (best < 0) return 250; /* so para rechecar o filho de tempos em tempos */
  return best > 0 ? (int)best : 0;
}

static void hist_add(Term *t, const char *cmd) {
  if (!cmd[0]) return;
  if (t->hist_count > 0 &&
      strcmp(t->hist[t->hist_count - 1], cmd) == 0) return;
  if (t->hist_count == TERM_HIST_MAX) {
    memmove(t->hist[0], t->hist[1],
            sizeof t->hist[0] * (TERM_HIST_MAX - 1));
    t->hist_count--;
  }
  snprintf(t->hist[t->hist_count++], TERM_INPUT_MAX, "%s", cmd);
}

/* Builtins: so os que precisam de estado entre comandos. Retorna 1 se
 * tratou. cmd ja vem sem espacos iniciais; arg e o resto (pode ser ""). */
static int builtin(Term *t, const char *word, const char *arg) {
  char line[TERM_INPUT_MAX + 64];
  if (strcmp(word, "clear") == 0) { term_clear(t); return 1; }
  if (strcmp(word, "help") == 0) {
    term_puts_line(t, "Shell de verdade (/bin/sh -c): pipes, >, &&, $VAR.");
    term_puts_line(t, "Ex.: ls, cat /proc/meminfo, ip addr, iw dev,");
    term_puts_line(t, "     wifi-test, dmesg | tail -n 20");
    term_puts_line(t, "Builtins: cd, pwd, clear, history, help.");
    term_puts_line(t, "^C interrompe. Sem PTY: nada interativo (vi/top).");
    return 1;
  }
  if (strcmp(word, "history") == 0) {
    for (int i = 0; i < t->hist_count; i++) {
      snprintf(line, sizeof line, "%3d  %s", i + 1, t->hist[i]);
      term_puts_line(t, line);
    }
    return 1;
  }
  if (strcmp(word, "pwd") == 0) {
    char cwd[TERM_INPUT_MAX];
    if (getcwd(cwd, sizeof cwd)) term_puts_line(t, cwd);
    else term_puts_line(t, "pwd: nao consegui ler o diretorio atual");
    return 1;
  }
  if (strcmp(word, "cd") == 0) {
    const char *dir = arg[0] ? arg : getenv("HOME");
    if (!dir || !dir[0]) dir = "/";
    if (strcmp(dir, "-") == 0) {
      dir = getenv("OLDPWD");
      if (!dir || !dir[0]) {
        term_puts_line(t, "cd: sem diretorio anterior");
        return 1;
      }
    }
    char before[TERM_INPUT_MAX];
    int have_before = getcwd(before, sizeof before) != NULL;
    if (chdir(dir) != 0) {
      snprintf(line, sizeof line, "cd: %s: %s", dir, strerror(errno));
      term_puts_line(t, line);
    } else {
      char after[TERM_INPUT_MAX];
      if (have_before) setenv("OLDPWD", before, 1);
      if (getcwd(after, sizeof after)) setenv("PWD", after, 1);
    }
    return 1;
  }
  return 0;
}

int term_submit(Term *t) {
  if (t->pid > 0) {
    term_puts_line(t, "[aguarde o comando atual terminar, ou ^C]");
    return TERM_SUBMIT_BUSY; /* mantem a linha digitada */
  }
  char cmd[TERM_INPUT_MAX];
  snprintf(cmd, sizeof cmd, "%s", t->input);
  t->input[0] = 0;
  t->input_len = 0;
  t->cursor = 0;
  t->hist_pos = -1;
  t->scroll = 0;

  const char *p = cmd;
  while (*p == ' ' || *p == '\t') p++;
  if (!*p) { term_puts_line(t, "$"); return TERM_SUBMIT_EMPTY; }
  hist_add(t, cmd);

  /* Primeira palavra e resto, p/ detectar builtin. */
  char word[32];
  int wi = 0;
  while (p[wi] && p[wi] != ' ' && p[wi] != '\t' && wi < 31) {
    word[wi] = p[wi];
    wi++;
  }
  word[wi] = 0;
  const char *arg = p + wi;
  while (*arg == ' ' || *arg == '\t') arg++;
  char argbuf[TERM_INPUT_MAX];
  snprintf(argbuf, sizeof argbuf, "%s", arg);
  int alen = (int)strlen(argbuf);
  while (alen > 0 && (argbuf[alen - 1] == ' ' || argbuf[alen - 1] == '\t'))
    argbuf[--alen] = 0;

  int is_clear = strcmp(word, "clear") == 0 && !argbuf[0];
  if (!is_clear) {
    char echo[TERM_INPUT_MAX + 4];
    snprintf(echo, sizeof echo, "$ %s", cmd);
    term_puts_line(t, echo);
  }
  if (builtin(t, word, argbuf)) return TERM_SUBMIT_BUILTIN;

  int fds[2];
  if (pipe(fds) != 0) {
    char line[128];
    snprintf(line, sizeof line, "[erro: pipe: %s]", strerror(errno));
    term_puts_line(t, line);
    return TERM_SUBMIT_ERROR;
  }
  pid_t pid = fork();
  if (pid < 0) {
    char line[128];
    snprintf(line, sizeof line, "[erro: fork: %s]", strerror(errno));
    term_puts_line(t, line);
    close(fds[0]);
    close(fds[1]);
    return TERM_SUBMIT_ERROR;
  }
  if (pid == 0) { /* filho: vira o shell do comando */
    setpgid(0, 0); /* grupo proprio: timeout/^C matam a arvore toda */
    int devnull = open("/dev/null", O_RDONLY);
    if (devnull >= 0) { dup2(devnull, STDIN_FILENO); close(devnull); }
    dup2(fds[1], STDOUT_FILENO);
    dup2(fds[1], STDERR_FILENO);
    close(fds[0]);
    close(fds[1]);
    signal(SIGPIPE, SIG_DFL);
    signal(SIGINT, SIG_DFL);
    signal(SIGTERM, SIG_DFL);
    setenv("TERM", "dumb", 1);
    setenv("COLUMNS", "49", 1);
    /* Garante que ip/iw (sbin) e scripts locais sejam achados mesmo se
     * o PATH herdado do init for minimo. */
    const char *path = getenv("PATH");
    char newpath[1024];
    snprintf(newpath, sizeof newpath, "%s%s/usr/local/sbin:/usr/local/bin:"
             "/usr/sbin:/usr/bin:/sbin:/bin",
             path ? path : "", path && path[0] ? ":" : "");
    setenv("PATH", newpath, 1);
    execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
    execl("/bin/ash", "ash", "-c", cmd, (char *)NULL);
    execl("/bin/busybox", "busybox", "sh", "-c", cmd, (char *)NULL);
    _exit(127);
  }
  close(fds[1]);
  int flags = fcntl(fds[0], F_GETFL, 0);
  if (flags >= 0) fcntl(fds[0], F_SETFL, flags | O_NONBLOCK);
  t->pid = pid;
  t->out_fd = fds[0];
  t->timed_out = 0;
  t->interrupt_count = 0;
  t->kill_at_ms = 0;
  t->last_exit = -1;
  t->deadline_ms = t->timeout_ms > 0 ? now_ms() + t->timeout_ms : 0;
  return TERM_SUBMIT_STARTED;
}

int term_submit_cmd(Term *t, const char *cmd) {
  if (t->pid > 0) return term_submit(t); /* avisa e mantem a linha */
  input_load(t, cmd);
  return term_submit(t);
}

static void kill_group(Term *t, int sig) {
  if (t->pid <= 0) return;
  if (kill(-t->pid, sig) != 0) kill(t->pid, sig);
}

int term_interrupt(Term *t) {
  if (t->pid <= 0) { /* ^C editando: cancela a linha, como um shell */
    char echo[TERM_INPUT_MAX + 8];
    snprintf(echo, sizeof echo, "$ %s^C", t->input);
    term_puts_line(t, echo);
    t->input[0] = 0;
    t->input_len = 0;
    t->cursor = 0;
    t->hist_pos = -1;
    return TERM_ACT_REDRAW;
  }
  term_puts_line(t, "^C");
  int sig = t->interrupt_count == 0 ? SIGINT
            : t->interrupt_count == 1 ? SIGTERM : SIGKILL;
  t->interrupt_count++;
  kill_group(t, sig);
  if (sig == SIGTERM) t->kill_at_ms = now_ms() + 1000;
  return TERM_ACT_REDRAW | TERM_ACT_INTERRUPT;
}

/* Le o que houver no pipe sem bloquear. Retorna bytes lidos; fecha o
 * fd em EOF. cap limita o trabalho por chamada (UI nao pode travar). */
static int drain_pipe(Term *t, int cap) {
  char buf[1024];
  int total = 0;
  while (t->out_fd >= 0 && total < cap) {
    ssize_t n = read(t->out_fd, buf, sizeof buf);
    if (n > 0) {
      term_feed(t, buf, (int)n);
      total += (int)n;
    } else if (n == 0) {
      close(t->out_fd);
      t->out_fd = -1;
    } else if (errno == EINTR) {
      continue;
    } else {
      break; /* EAGAIN: nada mais por agora */
    }
  }
  return total;
}

int term_poll(Term *t, int wait_ms) {
  if (t->pid <= 0) return TERM_POLL_IDLE;
  int result = TERM_POLL_RUNNING;
  long now = now_ms();

  if (t->deadline_ms > 0 && !t->timed_out && now >= t->deadline_ms) {
    t->timed_out = 1;
    char line[96];
    if (t->timeout_ms >= 1000)
      snprintf(line, sizeof line, "[timeout de %d s: interrompendo]",
               t->timeout_ms / 1000);
    else
      snprintf(line, sizeof line, "[timeout de %d ms: interrompendo]",
               t->timeout_ms);
    term_puts_line(t, line);
    kill_group(t, SIGTERM);
    t->kill_at_ms = now + 1000;
    result |= TERM_POLL_OUTPUT;
  }
  if (t->kill_at_ms > 0 && now >= t->kill_at_ms) {
    kill_group(t, SIGKILL);
    t->kill_at_ms = now + 1000;
  }

  if (t->out_fd >= 0) {
    struct pollfd pfd = {t->out_fd, POLLIN, 0};
    if (poll(&pfd, 1, wait_ms) > 0 && drain_pipe(t, 16384) > 0)
      result |= TERM_POLL_OUTPUT;
  } else if (wait_ms > 0) {
    poll(NULL, 0, wait_ms); /* filho sem saida aberta: so espera */
  }

  int status = 0;
  pid_t done = waitpid(t->pid, &status, WNOHANG);
  if (done == t->pid || (done < 0 && errno == ECHILD)) {
    if (t->out_fd >= 0) {
      drain_pipe(t, 262144); /* resto da saida antes de fechar */
      if (t->out_fd >= 0) { close(t->out_fd); t->out_fd = -1; }
      result |= TERM_POLL_OUTPUT;
    }
    if (t->cur_len > 0) flush_cur(t);
    int code;
    if (done == t->pid && WIFEXITED(status)) {
      code = WEXITSTATUS(status);
      if (code != 0) {
        char line[64];
        snprintf(line, sizeof line, "[saiu com codigo %d]", code);
        term_puts_line(t, line);
      }
    } else if (done == t->pid && WIFSIGNALED(status)) {
      int sig = WTERMSIG(status);
      code = 128 + sig;
      if (!t->timed_out) {
        char line[64];
        snprintf(line, sizeof line, "[interrompido pelo sinal %d]", sig);
        term_puts_line(t, line);
      }
    } else {
      code = -1;
    }
    if (t->timed_out) term_puts_line(t, "[timeout: comando interrompido]");
    t->last_exit = code;
    t->pid = -1;
    t->deadline_ms = 0;
    t->kill_at_ms = 0;
    result = (result & ~TERM_POLL_RUNNING) | TERM_POLL_DONE |
             TERM_POLL_OUTPUT;
    if (t->timed_out) result |= TERM_POLL_TIMEOUT;
  }
  return result;
}

int term_run_blocking(Term *t, const char *cmd) {
  int r = term_submit_cmd(t, cmd);
  if (r != TERM_SUBMIT_STARTED) return r == TERM_SUBMIT_ERROR ? -1 : 0;
  while (t->pid > 0) term_poll(t, 50);
  return t->last_exit;
}

/* ---------- desenho ---------- */
TermPalette term_palette_default(void) {
  TermPalette p = {
    0x080a10, /* panel_bg: mesmo fundo do placeholder atual */
    0x8cf0aa, /* fg */
    0x5af0a0, /* accent */
    0xf0fff5, /* prompt_fg */
    0x12141c, /* kb_bg */
    0x2a2e3a, /* key_bg */
    0xf0f4ff, /* key_fg */
    0x1e2230, /* key_special_bg */
    0x5af0a0, /* key_pressed_bg */
  };
  return p;
}

static int draw_text_w(const TermDraw *d, const char *s, int scale) {
  if (d->text_w) return d->text_w(d->ctx, s, scale);
  int n = (int)strlen(s);
  return n ? n * 6 * scale - scale : 0;
}

void term_draw(const Term *t, const TermDraw *d, const TermPalette *pal,
               int kb_visible, int cursor_visible) {
  int bottom = kb_visible ? TERM_PANEL_BOTTOM_KB : TERM_PANEL_BOTTOM_FULL;
  int panel_h = bottom - TERM_PANEL_Y;
  d->rect(d->ctx, TERM_PANEL_X, TERM_PANEL_Y, TERM_PANEL_W, panel_h,
          pal->panel_bg);

  int prompt_h = 36;
  int top = TERM_PANEL_Y + 10;
  int rows = (bottom - prompt_h - top) / TERM_LINE_H;
  if (rows < 1) rows = 1;
  int total = term_line_count(t);
  int max_scroll = total > rows ? total - rows : 0;
  int scroll = clampi(t->scroll, 0, max_scroll);
  int end = total - scroll;
  int start = end > rows ? end - rows : 0;
  int x = TERM_PANEL_X + 12;
  for (int i = start; i < end; i++) {
    const char *s = term_line(t, i);
    if (s && s[0])
      d->text(d->ctx, x, top + (i - start) * TERM_LINE_H, s,
              TERM_TEXT_SCALE, pal->fg);
  }
  /* Barra de rolagem fina na borda direita, so quando ha historico. */
  if (total > rows) {
    int track_y = top, track_h = rows * TERM_LINE_H;
    int thumb_h = track_h * rows / total;
    if (thumb_h < 24) thumb_h = 24;
    int thumb_y = track_y +
        (max_scroll ? (track_h - thumb_h) * (max_scroll - scroll) /
                          max_scroll
                    : 0);
    d->rect(d->ctx, TERM_PANEL_X + TERM_PANEL_W - 8, thumb_y, 4, thumb_h,
            pal->accent);
  }

  /* Prompt: separador, "$ " + janela da linha em volta do cursor. */
  int sep_y = bottom - prompt_h;
  d->rect(d->ctx, x, sep_y, TERM_PANEL_W - 24, 2, pal->accent);
  int py = sep_y + 8;
  d->text(d->ctx, x, py, "$", TERM_TEXT_SCALE, pal->accent);
  int avail = TERM_COLS - 2;
  int win = 0;
  if (t->cursor > avail - 1) win = t->cursor - (avail - 1);
  if (win > t->input_len) win = t->input_len;
  char shown[TERM_INPUT_MAX];
  int shown_len = t->input_len - win;
  if (shown_len > avail) shown_len = avail;
  memcpy(shown, t->input + win, (size_t)shown_len);
  shown[shown_len] = 0;
  for (int i = 0; i < shown_len; i++)
    if (shown[i] == '\t') shown[i] = ' ';
  if (shown_len > 0)
    d->text(d->ctx, x + 2 * TERM_CHAR_W, py, shown, TERM_TEXT_SCALE,
            pal->prompt_fg);
  if (cursor_visible) {
    int cx = x + (2 + t->cursor - win) * TERM_CHAR_W;
    d->rect(d->ctx, cx, py + 16, 10, 3, pal->accent);
  }
  if (t->pid > 0) {
    const char *s = "RODANDO";
    d->text(d->ctx, TERM_PANEL_X + TERM_PANEL_W - 12 -
                        draw_text_w(d, s, TERM_TEXT_SCALE),
            py, s, TERM_TEXT_SCALE, pal->accent);
  }
}

/* ---------- teclado na tela ---------- */
typedef struct {
  const char *chars;  /* caracteres sem shift */
  const char *shifted; /* com shift (mesmo comprimento) */
  int x_off;          /* deslocamento da linha (linha do 'a' centrada) */
} KbRow;

static int add_key(TermKbKey *out, int n, int max, int x, int y, int w,
                   const char *label, int ch, TermKeyAction action) {
  if (n >= max) return n;
  TermKbKey *k = &out[n];
  k->x = x; k->y = y; k->w = w; k->h = TERM_KB_KEY_H;
  snprintf(k->label, sizeof k->label, "%s", label);
  k->ch = ch;
  k->action = action;
  return n + 1;
}

int term_kb_layout(TermKbKey *out, int max, int shift) {
  /* Linhas 0-4: numeros, simbolos de shell (x2), qwerty, asdf.
   * Com shift: 1->! 2->@ ... -->+ .->, |->\ ~->` e letras maiusculas.
   * Juntas cobrem toda a pontuacao ASCII. */
  static const KbRow rows[] = {
    {"1234567890", "!@#$%^&*()", 0},
    {"-_/.|><=~$", "+_?,\\><=`$", 0},
    {";&*:'\"[]{}", ";&*:'\"[]{}", 0},
    {"qwertyuiop", "QWERTYUIOP", 0},
    {"asdfghjkl", "ASDFGHJKL", 31},
  };
  int n = 0;
  for (int r = 0; r < 5; r++) {
    int y = TERM_KB_Y + r * TERM_KB_ROW_H;
    const char *cs = shift ? rows[r].shifted : rows[r].chars;
    for (int i = 0; cs[i]; i++) {
      char label[2] = {cs[i], 0};
      n = add_key(out, n, max,
                  TERM_KB_X + rows[r].x_off + i * (57 + TERM_KB_GAP), y,
                  57, label, cs[i], TERM_KEY_CHAR);
    }
  }
  /* Linha 5: MAIUSC + zxcvbnm + APAGAR (84 + 7*57 + 93 + 8*6 = 624). */
  int y5 = TERM_KB_Y + 5 * TERM_KB_ROW_H;
  n = add_key(out, n, max, TERM_KB_X, y5, 84, "MAIUSC", 0, TERM_KEY_SHIFT);
  const char *zx = shift ? "ZXCVBNM" : "zxcvbnm";
  for (int i = 0; zx[i]; i++) {
    char label[2] = {zx[i], 0};
    n = add_key(out, n, max, TERM_KB_X + 84 + TERM_KB_GAP +
                                 i * (57 + TERM_KB_GAP),
                y5, 57, label, zx[i], TERM_KEY_CHAR);
  }
  n = add_key(out, n, max, TERM_KB_X + 624 - 93, y5, 93, "APAGAR", 0,
              TERM_KEY_BACKSPACE);
  /* Linha 6: TAB ^C SOBE DESCE ESPACO ENTER (soma 594 + 5*6 = 624). */
  static const struct {
    int w; const char *label; int ch; TermKeyAction action;
  } bottom[] = {
    {72, "TAB", 0, TERM_KEY_TAB},
    {64, "^C", 0, TERM_KEY_CTRL_C},
    {72, "SOBE", 0, TERM_KEY_HIST_UP},
    {84, "DESCE", 0, TERM_KEY_HIST_DOWN},
    {190, "ESPACO", ' ', TERM_KEY_CHAR},
    {112, "ENTER", 0, TERM_KEY_ENTER},
  };
  int y6 = TERM_KB_Y + 6 * TERM_KB_ROW_H;
  int x = TERM_KB_X;
  for (int i = 0; i < 6; i++) {
    n = add_key(out, n, max, x, y6, bottom[i].w, bottom[i].label,
                bottom[i].ch, bottom[i].action);
    x += bottom[i].w + TERM_KB_GAP;
  }
  return n;
}

int term_kb_hit(int x, int y, int shift, TermKbKey *key_out) {
  TermKbKey keys[TERM_KB_MAX_KEYS];
  int n = term_kb_layout(keys, TERM_KB_MAX_KEYS, shift);
  for (int i = 0; i < n; i++) {
    if (x >= keys[i].x && x < keys[i].x + keys[i].w &&
        y >= keys[i].y && y < keys[i].y + keys[i].h) {
      if (key_out) *key_out = keys[i];
      return i;
    }
  }
  return -1;
}

void term_kb_draw(const Term *t, const TermDraw *d, const TermPalette *pal,
                  int pressed) {
  d->rect(d->ctx, 0, TERM_KB_Y - 8, TERM_SCREEN_W,
          TERM_SCREEN_H - (TERM_KB_Y - 8), pal->kb_bg);
  TermKbKey keys[TERM_KB_MAX_KEYS];
  int n = term_kb_layout(keys, TERM_KB_MAX_KEYS, t->kb_shift);
  for (int i = 0; i < n; i++) {
    const TermKbKey *k = &keys[i];
    uint32_t bg = k->action == TERM_KEY_CHAR ? pal->key_bg
                                             : pal->key_special_bg;
    if (k->action == TERM_KEY_SHIFT && t->kb_shift) bg = pal->accent;
    if (k->action == TERM_KEY_ENTER) bg = pal->key_bg;
    int is_pressed = i == pressed;
    if (is_pressed) bg = pal->key_pressed_bg;
    d->rect(d->ctx, k->x, k->y, k->w, k->h, bg);
    int scale = k->label[1] == 0 ? 3 : 2; /* tecla de 1 caractere: maior */
    int tw = draw_text_w(d, k->label, scale);
    int th = 7 * scale;
    uint32_t fg = is_pressed ||
                          (k->action == TERM_KEY_SHIFT && t->kb_shift)
                      ? pal->panel_bg
                      : pal->key_fg;
    d->text(d->ctx, k->x + (k->w - tw) / 2, k->y + (k->h - th) / 2,
            k->label, scale, fg);
  }
}

int term_kb_press(Term *t, int x, int y) {
  TermKbKey k;
  if (term_kb_hit(x, y, t->kb_shift, &k) < 0) return TERM_ACT_NONE;
  int act;
  if (k.action == TERM_KEY_CHAR) {
    act = term_input_key(t, TERM_KEY_CHAR, k.ch);
    t->kb_shift = 0; /* shift de um toque so */
  } else {
    act = term_input_key(t, k.action, 0);
  }
  return act | TERM_ACT_REDRAW;
}

/* ---------- harness de teste no host ---------- */
#ifdef TERM_TEST_MAIN
static int checks = 0, failures = 0;
#define CHECK(cond, msg) do { \
    checks++; \
    if (!(cond)) { failures++; \
      printf("FALHOU: %s (linha %d)\n", msg, __LINE__); } \
  } while (0)

static int buffer_contains(const Term *t, const char *needle) {
  int n = term_line_count(t);
  for (int i = 0; i < n; i++) {
    const char *s = term_line(t, i);
    if (s && strstr(s, needle)) return 1;
  }
  return 0;
}
static int buffer_has_line(const Term *t, const char *exact) {
  int n = term_line_count(t);
  for (int i = 0; i < n; i++) {
    const char *s = term_line(t, i);
    if (s && strcmp(s, exact) == 0) return 1;
  }
  return 0;
}
static void type_str(Term *t, const char *s) {
  for (; *s; s++) term_input_char(t, (unsigned char)*s);
}
static void wait_done(Term *t) {
  long start = now_ms();
  while (term_running(t) && now_ms() - start < 10000) term_poll(t, 20);
}
/* Callbacks falsos: contam chamadas e conferem limites 640x960. */
static int draw_rects = 0, draw_texts = 0, draw_oob = 0;
static void fake_rect(void *ctx, int x, int y, int w, int h, uint32_t col) {
  (void)ctx; (void)col;
  draw_rects++;
  if (x < 0 || y < 0 || x + w > TERM_SCREEN_W || y + h > TERM_SCREEN_H)
    draw_oob++;
}
static void fake_text(void *ctx, int x, int y, const char *s, int scale,
                      uint32_t col) {
  (void)ctx; (void)col;
  draw_texts++;
  int w = (int)strlen(s) * 6 * scale;
  if (x < 0 || y < 0 || x + w > TERM_SCREEN_W || y + 7 * scale > TERM_SCREEN_H)
    draw_oob++;
}
/* Acha a tecla pelo caractere/acao e "toca" no centro dela. */
static int press_char(Term *t, int ch) {
  TermKbKey keys[TERM_KB_MAX_KEYS];
  int n = term_kb_layout(keys, TERM_KB_MAX_KEYS, t->kb_shift);
  for (int i = 0; i < n; i++)
    if (keys[i].action == TERM_KEY_CHAR && keys[i].ch == ch)
      return term_kb_press(t, keys[i].x + keys[i].w / 2,
                           keys[i].y + keys[i].h / 2);
  return -1;
}
static int press_action(Term *t, TermKeyAction act) {
  TermKbKey keys[TERM_KB_MAX_KEYS];
  int n = term_kb_layout(keys, TERM_KB_MAX_KEYS, t->kb_shift);
  for (int i = 0; i < n; i++)
    if (keys[i].action == act)
      return term_kb_press(t, keys[i].x + keys[i].w / 2,
                           keys[i].y + keys[i].h / 2);
  return -1;
}

int main(void) {
  static Term t, u;
  printf("== term_v7: teste no host ==\n");

  /* --- edicao, historico, rolagem, ANSI (sem executar nada) --- */
  term_init(&u);
  type_str(&u, "echo abcX");
  term_input_char(&u, 127); /* backspace tira o X */
  CHECK(strcmp(term_input(&u), "echo abc") == 0, "backspace");
  term_input_char(&u, 1);   /* Ctrl-A */
  type_str(&u, "X");
  CHECK(strcmp(term_input(&u), "Xecho abc") == 0, "inserir no cursor");
  term_input_char(&u, 21);  /* Ctrl-U limpa */
  CHECK(term_input(&u)[0] == 0, "Ctrl-U");
  type_str(&u, "echo um\n");
  wait_done(&u);
  CHECK(buffer_contains(&u, "$ echo um"), "eco do comando");
  CHECK(buffer_contains(&u, "um"), "saida do echo");
  type_str(&u, "rasc");
  type_str(&u, "\x1b[A"); /* seta cima: historico */
  CHECK(strcmp(term_input(&u), "echo um") == 0, "historico cima");
  type_str(&u, "\x1b[B"); /* seta baixo: volta ao rascunho */
  CHECK(strcmp(term_input(&u), "rasc") == 0, "historico baixo/rascunho");
  term_input_char(&u, 21);
  const char *ansi = "\x1b[31mvermelho\x1b[0m normal\n";
  term_feed(&u, ansi, (int)strlen(ansi));
  CHECK(buffer_contains(&u, "vermelho normal"), "ANSI removido");
  for (int i = 0; i < 40; i++) {
    char l[32];
    snprintf(l, sizeof l, "linha %02d", i);
    term_puts_line(&u, l);
  }
  term_scroll(&u, 10);
  CHECK(u.scroll == 10, "rolagem para cima");
  term_scroll(&u, -100);
  CHECK(u.scroll == 0, "rolagem volta ao fim");

  /* --- comandos reais via /bin/sh -c --- */
  term_init(&t);
  term_set_timeout(&t, 10000);
  const char *cmds[] = {
    "echo ola-do-luzos",
    "ls /bin/sh",
    "cat /proc/sys/kernel/osrelease",
    "ip addr show lo | head -n 4",
    "iw dev",
    "wifi-test",
    "dmesg | tail -n 3",
    "echo para-o-stdout; echo para-o-stderr >&2",
    "echo abc > /tmp/luzos-term-test.txt && cat /tmp/luzos-term-test.txt",
  };
  for (size_t i = 0; i < sizeof cmds / sizeof cmds[0]; i++) {
    int code = term_run_blocking(&t, cmds[i]);
    printf("  $ %-52s -> codigo %d\n", cmds[i], code);
  }
  CHECK(buffer_contains(&t, "ola-do-luzos"), "echo executou");
  CHECK(buffer_contains(&t, "/bin/sh"), "ls executou");
  CHECK(buffer_contains(&t, "para-o-stderr"), "stderr capturado");
  CHECK(buffer_contains(&t, "abc"), "redirecionamento + cat");
  term_run_blocking(&t, "rm -f /tmp/luzos-term-test.txt");
  int code = term_run_blocking(&t, "false");
  CHECK(code == 1 && buffer_contains(&t, "[saiu com codigo 1]"),
        "codigo de saida != 0 reportado");
  term_run_blocking(&t, "cd /tmp");
  term_run_blocking(&t, "pwd");
  CHECK(buffer_contains(&t, "/tmp"), "cd persiste entre comandos");

  /* --- nao trava a UI, ^C e timeout --- */
  term_submit_cmd(&t, "sleep 5");
  long start = now_ms();
  int r = term_poll(&t, 0);
  long took = now_ms() - start;
  CHECK((r & TERM_POLL_RUNNING) && took < 200,
        "poll nao-bloqueante com comando rodando");
  printf("  poll(0) com 'sleep 5' rodando: %ld ms, fd=%d\n", took,
         term_poll_fd(&t));
  term_interrupt(&t);
  wait_done(&t);
  CHECK(!term_running(&t) && term_last_exit(&t) == 130,
        "^C interrompe (128+SIGINT)");
  term_set_timeout(&t, 600);
  start = now_ms();
  code = term_run_blocking(&t, "sleep 5; echo nao-deve-aparecer");
  took = now_ms() - start;
  CHECK(took < 3000 && buffer_contains(&t, "[timeout: comando interrompido]")
            && !buffer_has_line(&t, "nao-deve-aparecer"),
        "timeout mata o comando");
  printf("  timeout de 600 ms encerrou 'sleep 5' em %ld ms (codigo %d)\n",
         took, code);
  term_set_timeout(&t, 10000);

  /* --- teclado na tela: layout, hit-test, cobertura, toque --- */
  TermKbKey keys[TERM_KB_MAX_KEYS], shifted[TERM_KB_MAX_KEYS];
  int nk = term_kb_layout(keys, TERM_KB_MAX_KEYS, 0);
  int ns = term_kb_layout(shifted, TERM_KB_MAX_KEYS, 1);
  printf("  teclado: %d teclas, y=%d..%d de %d\n", nk, TERM_KB_Y,
         keys[nk - 1].y + keys[nk - 1].h, TERM_SCREEN_H);
  CHECK(nk == 64 && ns == nk, "64 teclas");
  int oob = 0, overlap = 0, hit_ok = 1;
  for (int i = 0; i < nk; i++) {
    if (keys[i].x < 0 || keys[i].y < 0 ||
        keys[i].x + keys[i].w > TERM_SCREEN_W ||
        keys[i].y + keys[i].h > TERM_SCREEN_H) oob++;
    if (term_kb_hit(keys[i].x + keys[i].w / 2,
                    keys[i].y + keys[i].h / 2, 0, NULL) != i) hit_ok = 0;
    for (int j = i + 1; j < nk; j++)
      if (keys[i].x < keys[j].x + keys[j].w &&
          keys[j].x < keys[i].x + keys[i].w &&
          keys[i].y < keys[j].y + keys[j].h &&
          keys[j].y < keys[i].y + keys[i].h) overlap++;
  }
  CHECK(oob == 0 && overlap == 0 && hit_ok,
        "teclas dentro da tela, sem sobrepor, hit-test no centro");
  const char *punct = "!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~";
  int missing = 0;
  for (const char *p = punct; *p; p++) {
    int found = 0;
    for (int i = 0; i < nk && !found; i++)
      if (keys[i].ch == *p || shifted[i].ch == *p) found = 1;
    if (!found) missing++;
  }
  CHECK(missing == 0, "toda a pontuacao ASCII alcancavel (com/sem shift)");

  term_init(&u);
  const char *word = "echo oi";
  for (const char *p = word; *p; p++) press_char(&u, *p);
  CHECK(strcmp(term_input(&u), "echo oi") == 0, "digitar pelo teclado");
  press_action(&u, TERM_KEY_ENTER);
  wait_done(&u);
  CHECK(buffer_contains(&u, "$ echo oi") && buffer_contains(&u, "oi"),
        "ENTER do teclado executa");
  press_action(&u, TERM_KEY_SHIFT);
  press_char(&u, 'A'); /* com shift, a tecla 'a' vira 'A' */
  CHECK(strcmp(term_input(&u), "A") == 0 && u.kb_shift == 0,
        "MAIUSC de um toque");
  press_action(&u, TERM_KEY_BACKSPACE);
  CHECK(term_input(&u)[0] == 0, "APAGAR do teclado");
  press_action(&u, TERM_KEY_HIST_UP);
  CHECK(strcmp(term_input(&u), "echo oi") == 0, "SOBE do teclado");

  /* --- desenho puro: callbacks dentro de 640x960 --- */
  TermDraw d = {NULL, fake_rect, fake_text, NULL};
  TermPalette pal = term_palette_default();
  term_draw(&t, &d, &pal, 1, 1);
  term_kb_draw(&t, &d, &pal, -1);
  term_draw(&t, &d, &pal, 0, 0);
  printf("  desenho: %d retangulos, %d textos, %d fora da tela\n",
         draw_rects, draw_texts, draw_oob);
  CHECK(draw_rects > 0 && draw_texts > 0 && draw_oob == 0,
        "term_draw/term_kb_draw dentro de 640x960");

  printf("\n== buffer final do terminal de comandos ==\n");
  term_dump(&t, stdout);
  printf("\nRESULTADO: %d verificacoes, %d falhas\n", checks, failures);
  return failures ? 1 : 0;
}
#endif /* TERM_TEST_MAIN */
