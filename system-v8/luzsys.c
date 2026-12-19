/* luzsys.c - ver luzsys.h. Sem dependencias alem da libc POSIX. */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE 1
#include "luzsys.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

const char *luz_err_str(int err) {
  switch (err) {
  case LUZ_OK: return "ok";
  case LUZ_ERR_IO: return "erro de leitura/escrita";
  case LUZ_ERR_ARG: return "argumento invalido";
  case LUZ_ERR_NO_DEVICE: return "dispositivo nao existe (driver ainda nao provado?)";
  case LUZ_ERR_NO_BACKLIGHT: return "sem /sys/class/backlight (sem driver de brilho)";
  case LUZ_ERR_TIMEOUT: return "tempo esgotado";
  case LUZ_ERR_AUTH: return "autenticacao recusada (senha?)";
  case LUZ_ERR_UNSUPPORTED: return "nao suportado ainda";
  case LUZ_ERR_FORMAT: return "arquivo em formato invalido ou adulterado";
  case LUZ_ERR_NOT_FOUND: return "nao encontrado";
  default: return "erro desconhecido";
  }
}

static int clampi(int v, int a, int b) { return v < a ? a : v > b ? b : v; }
static void set_err(char *err, size_t n, const char *fmt, ...) {
  if (!err || !n) return;
  va_list ap; va_start(ap, fmt);
  vsnprintf(err, n, fmt, ap);
  va_end(ap);
}
static long now_ms(void) {
  struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000L + ts.tv_nsec / 1000000;
}
int luz_mock(void) {
  const char *m = getenv("LUZOS_MOCK");
  return m && m[0] && strcmp(m, "0") != 0;
}
static const char *root_prefix(void) {
  const char *r = getenv("LUZOS_ROOT_PREFIX");
  return r ? r : "";
}

/* ---------- caminhos / estado ---------- */
static char state_dir_buf[512];
const char *luz_state_dir(void) {
  const char *e = getenv("LUZOS_STATE_DIR");
  if (e && e[0]) {
    /* ambiente manda (testes trocam de estado entre processos/fases) */
    snprintf(state_dir_buf, sizeof state_dir_buf, "%s", e);
  } else if (!state_dir_buf[0]) {
    snprintf(state_dir_buf, sizeof state_dir_buf, "/var/lib/luzos");
  }
  return state_dir_buf;
}
static int mkdir_p(const char *path) {
  char tmp[512]; snprintf(tmp, sizeof tmp, "%s", path);
  for (char *p = tmp + 1; *p; p++) {
    if (*p == '/') { *p = 0; mkdir(tmp, 0755); *p = '/'; }
  }
  if (mkdir(tmp, 0755) < 0 && errno != EEXIST) return LUZ_ERR_IO;
  return LUZ_OK;
}
static int state_path(char *out, size_t n, const char *rel) {
  int r = snprintf(out, n, "%s/%s", luz_state_dir(), rel);
  return (r < 0 || (size_t)r >= n) ? LUZ_ERR_ARG : LUZ_OK;
}
int luz_init(void) {
  static const char *subs[] = {"", "temas", "wallpapers", "exportados",
                               "importar", "diagnosticos", "run", NULL};
  for (int i = 0; subs[i]; i++) {
    char p[512];
    if (state_path(p, sizeof p, subs[i]) < 0) return LUZ_ERR_ARG;
    /* rel "" gera "dir/" - mkdir_p aguenta */
    size_t len = strlen(p);
    if (len > 1 && p[len - 1] == '/') p[len - 1] = 0;
    if (mkdir_p(p) < 0) {
      /* /var/lib pode nao ser gravavel fora do aparelho: cai p/ /tmp */
      if (!getenv("LUZOS_STATE_DIR") &&
          strcmp(state_dir_buf, "/tmp/luzos-state") != 0) {
        snprintf(state_dir_buf, sizeof state_dir_buf, "/tmp/luzos-state");
        return luz_init();
      }
      return LUZ_ERR_IO;
    }
  }
  return LUZ_OK;
}
static int file_exists(const char *path) {
  struct stat st; return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}
/* Le arquivo inteiro (cap). Retorna malloc'd NUL-terminado ou NULL. */
static char *read_file_cap(const char *path, size_t cap, size_t *len_out) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  char *buf = malloc(cap + 1);
  if (!buf) { fclose(f); return NULL; }
  size_t n = fread(buf, 1, cap, f);
  fclose(f);
  buf[n] = 0;
  if (len_out) *len_out = n;
  return buf;
}
static int write_file_mode(const char *path, const void *data, size_t len,
                           int mode) {
  char tmp[560]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, mode);
  if (fd < 0) return LUZ_ERR_IO;
  const unsigned char *p = data;
  while (len) {
    ssize_t w = write(fd, p, len);
    if (w <= 0) { close(fd); unlink(tmp); return LUZ_ERR_IO; }
    p += w; len -= (size_t)w;
  }
  if (close(fd) < 0 || rename(tmp, path) < 0) { unlink(tmp); return LUZ_ERR_IO; }
  chmod(path, mode);
  return LUZ_OK;
}
static int copy_file(const char *src, const char *dst) {
  FILE *in = fopen(src, "rb");
  if (!in) return LUZ_ERR_NOT_FOUND;
  char tmp[560]; snprintf(tmp, sizeof tmp, "%s.tmp", dst);
  FILE *out = fopen(tmp, "wb");
  if (!out) { fclose(in); return LUZ_ERR_IO; }
  unsigned char buf[8192]; size_t n; int ok = 1;
  while ((n = fread(buf, 1, sizeof buf, in)) > 0)
    if (fwrite(buf, 1, n, out) != n) { ok = 0; break; }
  fclose(in);
  if (fclose(out) != 0) ok = 0;
  if (!ok || rename(tmp, dst) < 0) { unlink(tmp); return LUZ_ERR_IO; }
  return LUZ_OK;
}

/* ---------- settings.conf ---------- */
static int settings_path(char *out, size_t n) {
  return state_path(out, n, "settings.conf");
}
int luz_settings_get(const char *key, char *out, size_t n, const char *def) {
  if (!key || !out || !n) return LUZ_ERR_ARG;
  snprintf(out, n, "%s", def ? def : "");
  char path[512];
  if (settings_path(path, sizeof path) < 0) return LUZ_ERR_ARG;
  char *buf = read_file_cap(path, 65536, NULL);
  if (!buf) return LUZ_ERR_NOT_FOUND;
  size_t klen = strlen(key);
  int found = LUZ_ERR_NOT_FOUND;
  char *save = NULL;
  for (char *line = strtok_r(buf, "\n", &save); line;
       line = strtok_r(NULL, "\n", &save)) {
    if (line[0] == '#' || line[0] == 0) continue;
    char *eq = strchr(line, '=');
    if (!eq || (size_t)(eq - line) != klen || strncmp(line, key, klen)) continue;
    snprintf(out, n, "%s", eq + 1);
    found = LUZ_OK;
  }
  free(buf);
  return found;
}
int luz_settings_get_int(const char *key, int def) {
  char v[64];
  if (luz_settings_get(key, v, sizeof v, NULL) < 0) return def;
  return atoi(v);
}
int luz_settings_set(const char *key, const char *value) {
  if (!key || !value || strchr(value, '\n') || strlen(value) > 255)
    return LUZ_ERR_ARG;
  for (const char *p = key; *p; p++)
    if (!islower((unsigned char)*p) && !isdigit((unsigned char)*p) && *p != '_')
      return LUZ_ERR_ARG;
  if (luz_init() < 0) return LUZ_ERR_IO;
  char path[512];
  if (settings_path(path, sizeof path) < 0) return LUZ_ERR_ARG;
  char *old = read_file_cap(path, 65536, NULL);
  char out[70000]; size_t pos = 0; int replaced = 0;
  size_t klen = strlen(key);
  if (old) {
    char *save = NULL;
    for (char *line = strtok_r(old, "\n", &save); line;
         line = strtok_r(NULL, "\n", &save)) {
      char *eq = strchr(line, '=');
      if (eq && (size_t)(eq - line) == klen && !strncmp(line, key, klen)) {
        if (!replaced)
          pos += (size_t)snprintf(out + pos, sizeof out - pos, "%s=%s\n",
                                  key, value);
        replaced = 1;
      } else if (line[0]) {
        pos += (size_t)snprintf(out + pos, sizeof out - pos, "%s\n", line);
      }
      if (pos > sizeof out - 600) break;
    }
    free(old);
  }
  if (!replaced)
    pos += (size_t)snprintf(out + pos, sizeof out - pos, "%s=%s\n", key, value);
  return write_file_mode(path, out, pos, 0644);
}
int luz_settings_set_int(const char *key, int value) {
  char v[32]; snprintf(v, sizeof v, "%d", value);
  return luz_settings_set(key, v);
}

/* ---------- SHA-1 + PBKDF2 (PSK do WPA, sem guardar a senha) ---------- */
typedef struct { uint32_t h[5]; uint64_t len; unsigned char buf[64]; size_t buflen; } Sha1;
static uint32_t rol32(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }
static void sha1_block(Sha1 *s, const unsigned char *p) {
  uint32_t w[80];
  for (int i = 0; i < 16; i++)
    w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
           ((uint32_t)p[i * 4 + 2] << 8) | p[i * 4 + 3];
  for (int i = 16; i < 80; i++) w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
  uint32_t a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4];
  for (int i = 0; i < 80; i++) {
    uint32_t f, k;
    if (i < 20)      { f = (b & c) | (~b & d);          k = 0x5a827999; }
    else if (i < 40) { f = b ^ c ^ d;                   k = 0x6ed9eba1; }
    else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8f1bbcdc; }
    else             { f = b ^ c ^ d;                   k = 0xca62c1d6; }
    uint32_t t = rol32(a, 5) + f + e + k + w[i];
    e = d; d = c; c = rol32(b, 30); b = a; a = t;
  }
  s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e;
}
static void sha1_init(Sha1 *s) {
  s->h[0] = 0x67452301; s->h[1] = 0xefcdab89; s->h[2] = 0x98badcfe;
  s->h[3] = 0x10325476; s->h[4] = 0xc3d2e1f0; s->len = 0; s->buflen = 0;
}
static void sha1_update(Sha1 *s, const unsigned char *p, size_t n) {
  s->len += n;
  while (n) {
    size_t take = 64 - s->buflen;
    if (take > n) take = n;
    memcpy(s->buf + s->buflen, p, take);
    s->buflen += take; p += take; n -= take;
    if (s->buflen == 64) { sha1_block(s, s->buf); s->buflen = 0; }
  }
}
static void sha1_final(Sha1 *s, unsigned char out[20]) {
  uint64_t bits = s->len * 8;
  unsigned char pad = 0x80;
  sha1_update(s, &pad, 1);
  pad = 0;
  while (s->buflen != 56) sha1_update(s, &pad, 1);
  unsigned char lb[8];
  for (int i = 0; i < 8; i++) lb[i] = (unsigned char)(bits >> (56 - 8 * i));
  /* update sem mexer no len logico: buflen fecha o bloco */
  memcpy(s->buf + 56, lb, 8);
  sha1_block(s, s->buf);
  for (int i = 0; i < 5; i++) {
    out[i * 4] = s->h[i] >> 24; out[i * 4 + 1] = s->h[i] >> 16;
    out[i * 4 + 2] = s->h[i] >> 8; out[i * 4 + 3] = s->h[i];
  }
}
static void hmac_sha1(const unsigned char *key, size_t klen,
                      const unsigned char *msg, size_t mlen,
                      unsigned char out[20]) {
  unsigned char k[64] = {0}, pad[64];
  if (klen > 64) {
    Sha1 s; sha1_init(&s); sha1_update(&s, key, klen); sha1_final(&s, k);
  } else memcpy(k, key, klen);
  Sha1 s;
  for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
  sha1_init(&s); sha1_update(&s, pad, 64); sha1_update(&s, msg, mlen);
  unsigned char inner[20]; sha1_final(&s, inner);
  for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
  sha1_init(&s); sha1_update(&s, pad, 64); sha1_update(&s, inner, 20);
  sha1_final(&s, out);
}
int luz_wifi_derive_psk(const char *ssid, const char *pass, char out_hex[65]) {
  if (!ssid || !pass || !out_hex) return LUZ_ERR_ARG;
  size_t sl = strlen(ssid), pl = strlen(pass);
  if (sl < 1 || sl > 32 || pl < 8 || pl > 63) return LUZ_ERR_ARG;
  unsigned char dk[32];
  for (int block = 1; block <= 2; block++) {
    unsigned char msg[36], u[20], t[20];
    memcpy(msg, ssid, sl);
    msg[sl] = 0; msg[sl + 1] = 0; msg[sl + 2] = 0; msg[sl + 3] = (unsigned char)block;
    hmac_sha1((const unsigned char *)pass, pl, msg, sl + 4, u);
    memcpy(t, u, 20);
    for (int i = 1; i < 4096; i++) {
      hmac_sha1((const unsigned char *)pass, pl, u, 20, u);
      for (int j = 0; j < 20; j++) t[j] ^= u[j];
    }
    memcpy(dk + (block - 1) * 20, t, block == 1 ? 20 : 12);
  }
  static const char *hx = "0123456789abcdef";
  for (int i = 0; i < 32; i++) {
    out_hex[i * 2] = hx[dk[i] >> 4];
    out_hex[i * 2 + 1] = hx[dk[i] & 15];
  }
  out_hex[64] = 0;
  return LUZ_OK;
}

/* ---------- CRC32 + pacote arquivo-unico (.luztema/.luzbackup) ----------
 * Formato LUZPK1: cabecalho, entradas "F nome_len tamanho crc32hex\n"
 * seguidas de nome+dados, fim "END\n". Nomes restritos (sem "..", sem
 * caminho absoluto), tamanhos com teto, CRC conferido na leitura.
 * Nao e criptografia: e so empacotamento com deteccao de adulteracao
 * acidental/corrupcao. */
static uint32_t crc32_of(const unsigned char *d, size_t n) {
  uint32_t c = 0xffffffff;
  for (size_t i = 0; i < n; i++) {
    c ^= d[i];
    for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
  }
  return c ^ 0xffffffff;
}
#define PKG_MAX_ENTRIES 64
#define PKG_MAX_ENTRY (8u * 1024 * 1024)
#define PKG_MAX_TOTAL (32u * 1024 * 1024)
typedef struct {
  char name[160];
  unsigned char *data;   /* malloc'd na leitura; emprestado na escrita */
  size_t len;
} PkgEntry;
static int pkg_name_ok(const char *name) {
  size_t n = strlen(name);
  if (!n || n >= 160 || name[0] == '/' || strstr(name, "..")) return 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = name[i];
    if (!isalnum(c) && c != '.' && c != '_' && c != '-' && c != '/') return 0;
  }
  return 1;
}
static int pkg_write(const char *path, PkgEntry *entries, int n) {
  FILE *f = fopen(path, "wb");
  if (!f) return LUZ_ERR_IO;
  int ok = fprintf(f, "LUZPK1\n") > 0;
  for (int i = 0; ok && i < n; i++) {
    if (!pkg_name_ok(entries[i].name) || entries[i].len > PKG_MAX_ENTRY) {
      ok = 0; break;
    }
    ok = fprintf(f, "F %zu %zu %08x\n", strlen(entries[i].name),
                 entries[i].len, crc32_of(entries[i].data, entries[i].len)) > 0 &&
         fwrite(entries[i].name, 1, strlen(entries[i].name), f) ==
             strlen(entries[i].name) &&
         (entries[i].len == 0 ||
          fwrite(entries[i].data, 1, entries[i].len, f) == entries[i].len);
  }
  if (ok) ok = fprintf(f, "END\n") > 0;
  if (fclose(f) != 0) ok = 0;
  if (!ok) { unlink(path); return LUZ_ERR_IO; }
  return LUZ_OK;
}
static void pkg_free(PkgEntry *entries, int n) {
  for (int i = 0; i < n; i++) free(entries[i].data);
}
static int pkg_read(const char *path, PkgEntry *entries, int max, int *n_out) {
  size_t flen = 0;
  unsigned char *buf = (unsigned char *)read_file_cap(path, PKG_MAX_TOTAL, &flen);
  if (!buf) return LUZ_ERR_NOT_FOUND;
  int n = 0, rc = LUZ_ERR_FORMAT;
  size_t pos = 0;
  if (flen < 7 || memcmp(buf, "LUZPK1\n", 7)) goto done;
  pos = 7;
  while (pos < flen) {
    if (flen - pos >= 4 && !memcmp(buf + pos, "END\n", 4)) { rc = LUZ_OK; break; }
    if (n >= max) goto done;
    size_t name_len = 0, data_len = 0; unsigned crc = 0; int consumed = 0;
    if (sscanf((char *)buf + pos, "F %zu %zu %x%n", &name_len, &data_len,
               &crc, &consumed) != 3 || consumed <= 0)
      goto done;
    pos += (size_t)consumed;
    if (pos >= flen || buf[pos] != '\n') goto done;
    pos++;
    if (name_len == 0 || name_len >= 160 || data_len > PKG_MAX_ENTRY ||
        pos + name_len + data_len > flen)
      goto done;
    PkgEntry *e = &entries[n];
    memcpy(e->name, buf + pos, name_len);
    e->name[name_len] = 0;
    pos += name_len;
    if (!pkg_name_ok(e->name)) goto done;
    e->data = malloc(data_len + 1);
    if (!e->data) { rc = LUZ_ERR_IO; goto done; }
    memcpy(e->data, buf + pos, data_len);
    e->data[data_len] = 0;
    e->len = data_len;
    pos += data_len;
    n++;
    if (crc32_of(e->data, e->len) != crc) goto done;
  }
done:
  free(buf);
  if (rc != LUZ_OK) pkg_free(entries, n);
  else *n_out = n;
  return rc;
}
static PkgEntry *pkg_find(PkgEntry *entries, int n, const char *name) {
  for (int i = 0; i < n; i++)
    if (!strcmp(entries[i].name, name)) return &entries[i];
  return NULL;
}

/* ---------- execucao de comandos (iw/wpa_cli/udhcpc...) ---------- */
static const char *find_cmd(const char *name, char *buf, size_t n) {
  if (strchr(name, '/')) { snprintf(buf, n, "%s", name); return buf; }
  const char *path = getenv("PATH");
  char dirs[1024];
  snprintf(dirs, sizeof dirs, "%s:/usr/sbin:/sbin:/usr/bin:/bin",
           path ? path : "");
  char *save = NULL;
  for (char *d = strtok_r(dirs, ":", &save); d; d = strtok_r(NULL, ":", &save)) {
    snprintf(buf, n, "%s/%s", d, name);
    if (access(buf, X_OK) == 0) return buf;
  }
  snprintf(buf, n, "%s", name);
  return buf;
}
/* Roda argv capturando stdout+stderr (cap bytes), com timeout.
 * Retorna exit code (>=0) ou LUZ_ERR_*. */
static int run_capture(char *const argv[], char *out, size_t cap,
                       int timeout_ms) {
  if (out && cap) out[0] = 0;
  int pipefd[2];
  if (pipe(pipefd) < 0) return LUZ_ERR_IO;
  pid_t pid = fork();
  if (pid < 0) { close(pipefd[0]); close(pipefd[1]); return LUZ_ERR_IO; }
  if (pid == 0) {
    dup2(pipefd[1], 1); dup2(pipefd[1], 2);
    close(pipefd[0]); close(pipefd[1]);
    char cmd[512];
    execv(find_cmd(argv[0], cmd, sizeof cmd), argv);
    _exit(127);
  }
  close(pipefd[1]);
  size_t pos = 0;
  long deadline = now_ms() + timeout_ms;
  int status = 0, done = 0;
  while (!done) {
    struct pollfd pfd = {pipefd[0], POLLIN, 0};
    int slice = (int)(deadline - now_ms());
    if (slice < 0) slice = 0;
    if (slice > 100) slice = 100;
    int r = poll(&pfd, 1, slice);
    if (r > 0 && (pfd.revents & (POLLIN | POLLHUP))) {
      char chunk[4096];
      ssize_t rd = read(pipefd[0], chunk, sizeof chunk);
      if (rd > 0) {
        if (out && cap > 1) {
          size_t take = (size_t)rd;
          if (pos + take >= cap) take = cap - 1 - pos;
          if (take) memcpy(out + pos, chunk, take);
          pos += take; out[pos] = 0;
        }
      } else if (rd == 0) done = 1;
    }
    pid_t w = waitpid(pid, &status, WNOHANG);
    if (w == pid) {
      /* drena o resto sem bloquear */
      int fl = fcntl(pipefd[0], F_GETFL);
      fcntl(pipefd[0], F_SETFL, fl | O_NONBLOCK);
      char chunk[4096]; ssize_t rd;
      while ((rd = read(pipefd[0], chunk, sizeof chunk)) > 0) {
        if (out && cap > 1 && pos + 1 < cap) {
          size_t take = (size_t)rd;
          if (pos + take >= cap) take = cap - 1 - pos;
          memcpy(out + pos, chunk, take); pos += take; out[pos] = 0;
        }
      }
      break;
    }
    if (now_ms() > deadline) {
      kill(pid, SIGTERM);
      struct timespec ts = {0, 200000000};
      nanosleep(&ts, NULL);
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
      close(pipefd[0]);
      return LUZ_ERR_TIMEOUT;
    }
  }
  close(pipefd[0]);
  if (WIFEXITED(status)) return WEXITSTATUS(status);
  return LUZ_ERR_IO;
}
static const char *wifi_iface(void) {
  const char *e = getenv("LUZOS_WIFI_IFACE");
  return (e && e[0]) ? e : "wlan0";
}

/* ---------- Wi-Fi: seguranca / sinal / parser do iw ---------- */
const char *luz_sec_name(LuzSec sec) {
  switch (sec) {
  case LUZ_SEC_OPEN: return "aberta";
  case LUZ_SEC_WEP: return "WEP";
  case LUZ_SEC_WPA: return "WPA";
  case LUZ_SEC_WPA2: return "WPA2";
  case LUZ_SEC_WPA3: return "WPA3";
  case LUZ_SEC_WPA2_WPA3: return "WPA2/WPA3";
  }
  return "?";
}
int luz_sec_from_name(const char *s, LuzSec *out) {
  if (!s || !out) return LUZ_ERR_ARG;
  struct { const char *n; LuzSec s; } tab[] = {
    {"aberta", LUZ_SEC_OPEN}, {"open", LUZ_SEC_OPEN}, {"nenhuma", LUZ_SEC_OPEN},
    {"wep", LUZ_SEC_WEP}, {"wpa", LUZ_SEC_WPA}, {"wpa2", LUZ_SEC_WPA2},
    {"wpa3", LUZ_SEC_WPA3}, {"wpa2/wpa3", LUZ_SEC_WPA2_WPA3},
    {"mista", LUZ_SEC_WPA2_WPA3}, {NULL, LUZ_SEC_OPEN}};
  for (int i = 0; tab[i].n; i++)
    if (!strcasecmp(s, tab[i].n)) { *out = tab[i].s; return LUZ_OK; }
  return LUZ_ERR_ARG;
}
int luz_wifi_signal_bars(int dbm) {
  if (dbm == 0) return 0;
  if (dbm >= -55) return 4;
  if (dbm >= -65) return 3;
  if (dbm >= -75) return 2;
  if (dbm >= -85) return 1;
  return 0;
}
int luz_wifi_signal_pct(int dbm) {
  if (dbm == 0) return 0;
  return clampi((dbm + 100) * 2, 0, 100);
}
static int cmp_net_signal(const void *a, const void *b) {
  return ((const LuzNet *)b)->signal_dbm - ((const LuzNet *)a)->signal_dbm;
}
int luz_wifi_parse_scan(const char *text, LuzNet *out, int max) {
  if (!text || !out || max <= 0) return 0;
  int n = 0;
  LuzNet cur; int in_bss = 0, has_ssid = 0;
  int privacy = 0, has_rsn = 0, has_wpa = 0, has_sae = 0, has_psk = 0;
  char *copy = strdup(text);
  if (!copy) return 0;
  /* fecha o BSS corrente e funde na lista (dedupe por SSID) */
  #define FLUSH_BSS() do { \
    if (in_bss && has_ssid && cur.ssid[0]) { \
      cur.sec = has_rsn ? (has_sae && has_psk ? LUZ_SEC_WPA2_WPA3 : \
                           has_sae ? LUZ_SEC_WPA3 : LUZ_SEC_WPA2) : \
                has_wpa ? LUZ_SEC_WPA : \
                privacy ? LUZ_SEC_WEP : LUZ_SEC_OPEN; \
      int idx = -1; \
      for (int i = 0; i < n; i++) \
        if (!strcmp(out[i].ssid, cur.ssid)) { idx = i; break; } \
      if (idx >= 0) { \
        if (cur.signal_dbm > out[idx].signal_dbm) out[idx] = cur; \
      } else if (n < max) out[n++] = cur; \
    } \
  } while (0)
  char *save = NULL;
  for (char *line = strtok_r(copy, "\n", &save); line;
       line = strtok_r(NULL, "\n", &save)) {
    if (!strncmp(line, "BSS ", 4)) {
      FLUSH_BSS();
      memset(&cur, 0, sizeof cur);
      in_bss = 1; has_ssid = 0;
      privacy = has_rsn = has_wpa = has_sae = has_psk = 0;
      continue;
    }
    if (!in_bss) continue;
    char *p = line;
    while (*p == ' ' || *p == '\t') p++;
    if (!strncmp(p, "SSID:", 5)) {
      p += 5; while (*p == ' ') p++;
      snprintf(cur.ssid, sizeof cur.ssid, "%s", p);
      size_t l = strlen(cur.ssid);
      while (l && (cur.ssid[l - 1] == '\r' || cur.ssid[l - 1] == ' '))
        cur.ssid[--l] = 0;
      has_ssid = 1;
    } else if (!strncmp(p, "signal:", 7)) {
      cur.signal_dbm = (int)strtod(p + 7, NULL);
    } else if (!strncmp(p, "freq:", 5)) {
      cur.freq_mhz = atoi(p + 5);
    } else if (!strncmp(p, "capability:", 11)) {
      if (strstr(p, "Privacy")) privacy = 1;
    } else if (!strncmp(p, "RSN:", 4)) {
      has_rsn = 1;
    } else if (!strncmp(p, "WPA:", 4)) {
      has_wpa = 1;
    }
    /* linha de suites pode trazer PSK e SAE juntos (modo misto) */
    if (strstr(p, "SAE")) has_sae = 1;
    if (strstr(p, "PSK")) has_psk = 1;
  }
  FLUSH_BSS();
  #undef FLUSH_BSS
  free(copy);
  qsort(out, (size_t)n, sizeof(LuzNet), cmp_net_signal);
  return n;
}

/* ---------- Wi-Fi: redes salvas (so PSK derivado, modo 0600) ----------
 * Formato por linha: v1 <ssid_hex> <sec> <psk_hex|wep_hex|-> <last_used> */
typedef struct {
  char ssid[33];
  LuzSec sec;
  char secret_hex[65];  /* PSK (64) ou chave WEP hex; "" se aberta */
  long last_used;
} SavedFull;
static void hex_encode(const char *in, char *out, size_t outn) {
  static const char *hx = "0123456789abcdef";
  size_t pos = 0;
  for (const unsigned char *p = (const unsigned char *)in; *p && pos + 2 < outn; p++) {
    out[pos++] = hx[*p >> 4]; out[pos++] = hx[*p & 15];
  }
  out[pos] = 0;
}
static int hex_decode(const char *in, char *out, size_t outn) {
  size_t n = strlen(in);
  if (n % 2 || n / 2 >= outn) return LUZ_ERR_FORMAT;
  for (size_t i = 0; i < n / 2; i++) {
    unsigned v;
    if (sscanf(in + i * 2, "%2x", &v) != 1) return LUZ_ERR_FORMAT;
    out[i] = (char)v;
  }
  out[n / 2] = 0;
  return LUZ_OK;
}
static int saved_path(char *out, size_t n) {
  return state_path(out, n, "wifi-saved.conf");
}
static int saved_load(SavedFull *out, int max) {
  char path[512];
  if (saved_path(path, sizeof path) < 0) return 0;
  char *buf = read_file_cap(path, 65536, NULL);
  if (!buf) return 0;
  int n = 0;
  char *save = NULL;
  for (char *line = strtok_r(buf, "\n", &save); line && n < max;
       line = strtok_r(NULL, "\n", &save)) {
    char ver[8], ssid_hex[80], sec_s[24], secret[80];
    long last = 0;
    if (sscanf(line, "%7s %79s %23s %79s %ld", ver, ssid_hex, sec_s, secret,
               &last) < 4 || strcmp(ver, "v1"))
      continue;
    SavedFull *s = &out[n];
    memset(s, 0, sizeof *s);
    if (hex_decode(ssid_hex, s->ssid, sizeof s->ssid) < 0) continue;
    if (luz_sec_from_name(sec_s, &s->sec) < 0) continue;
    if (strcmp(secret, "-"))
      snprintf(s->secret_hex, sizeof s->secret_hex, "%.64s", secret);
    s->last_used = last;
    n++;
  }
  free(buf);
  return n;
}
static int saved_store(SavedFull *list, int n) {
  if (luz_init() < 0) return LUZ_ERR_IO;
  char path[512];
  if (saved_path(path, sizeof path) < 0) return LUZ_ERR_ARG;
  char buf[16384]; size_t pos = 0;
  pos += (size_t)snprintf(buf + pos, sizeof buf - pos,
    "# LuzOS redes Wi-Fi salvas - contem PSK derivado (nao a senha).\n"
    "# Tratar como segredo: quem le este arquivo entra nas redes.\n");
  for (int i = 0; i < n; i++) {
    char ssid_hex[80];
    hex_encode(list[i].ssid, ssid_hex, sizeof ssid_hex);
    pos += (size_t)snprintf(buf + pos, sizeof buf - pos, "v1 %s %s %s %ld\n",
                            ssid_hex, luz_sec_name(list[i].sec),
                            list[i].secret_hex[0] ? list[i].secret_hex : "-",
                            list[i].last_used);
    if (pos > sizeof buf - 300) break;
  }
  return write_file_mode(path, buf, pos, 0600);
}
static SavedFull *saved_find(SavedFull *list, int n, const char *ssid) {
  for (int i = 0; i < n; i++)
    if (!strcmp(list[i].ssid, ssid)) return &list[i];
  return NULL;
}
int luz_wifi_saved_list(LuzSaved *out, int max) {
  SavedFull full[LUZ_MAX_NETS];
  int n = saved_load(full, LUZ_MAX_NETS);
  if (n > max) n = max;
  for (int i = 0; i < n; i++) {
    snprintf(out[i].ssid, sizeof out[i].ssid, "%.32s", full[i].ssid);
    out[i].sec = full[i].sec;
    out[i].last_used = full[i].last_used;
  }
  return n;
}
int luz_wifi_is_saved(const char *ssid) {
  SavedFull full[LUZ_MAX_NETS];
  return saved_find(full, saved_load(full, LUZ_MAX_NETS), ssid) != NULL;
}
int luz_wifi_forget(const char *ssid) {
  SavedFull full[LUZ_MAX_NETS];
  int n = saved_load(full, LUZ_MAX_NETS), out_n = 0, found = 0;
  for (int i = 0; i < n; i++) {
    if (!strcmp(full[i].ssid, ssid)) { found = 1; continue; }
    full[out_n++] = full[i];
  }
  if (!found) return LUZ_ERR_NOT_FOUND;
  return saved_store(full, out_n);
}

/* ---------- Wi-Fi: wpa_supplicant.conf + maquina de estados ---------- */
static int wifi_conf_write(SavedFull *nets, int n, char *path_out, size_t pn) {
  if (luz_init() < 0) return LUZ_ERR_IO;
  char run_dir[512], path[512];
  if (state_path(run_dir, sizeof run_dir, "run") < 0 ||
      state_path(path, sizeof path, "run/wpa_supplicant.conf") < 0)
    return LUZ_ERR_ARG;
  char buf[16384]; size_t pos = 0;
  pos += (size_t)snprintf(buf + pos, sizeof buf - pos,
    "# gerado pelo LuzOS - contem PSK derivado, nao a senha\n"
    "ctrl_interface=%s/wpa-ctrl\nupdate_config=0\nap_scan=1\n", run_dir);
  for (int i = 0; i < n; i++) {
    char ssid_hex[80];
    hex_encode(nets[i].ssid, ssid_hex, sizeof ssid_hex);
    pos += (size_t)snprintf(buf + pos, sizeof buf - pos,
      "\nnetwork={\n\tssid=%s\n\tpriority=%d\n", ssid_hex, 100 - i);
    if (nets[i].sec == LUZ_SEC_OPEN) {
      pos += (size_t)snprintf(buf + pos, sizeof buf - pos,
                              "\tkey_mgmt=NONE\n");
    } else if (nets[i].sec == LUZ_SEC_WEP) {
      pos += (size_t)snprintf(buf + pos, sizeof buf - pos,
        "\tkey_mgmt=NONE\n\twep_key0=%s\n\twep_tx_keyidx=0\n"
        "\tauth_alg=OPEN SHARED\n", nets[i].secret_hex);
    } else {
      pos += (size_t)snprintf(buf + pos, sizeof buf - pos,
        "\tkey_mgmt=WPA-PSK\n\tpsk=%s\n", nets[i].secret_hex);
    }
    pos += (size_t)snprintf(buf + pos, sizeof buf - pos, "}\n");
    if (pos > sizeof buf - 400) break;
  }
  int rc = write_file_mode(path, buf, pos, 0600);
  if (rc == LUZ_OK && path_out) snprintf(path_out, pn, "%s", path);
  return rc;
}

static LuzWifiStatus wifi_st = {LUZ_WIFI_IDLE, "", "", "desconectado"};
static SavedFull wifi_pending;      /* grava como salva so apos conectar */
static int wifi_has_pending = 0;
static long wifi_deadline_ms = 0, wifi_last_poll_ms = 0;
static pid_t wifi_dhcp_pid = -1;
static int wifi_mock_step = 0;
static char wifi_mock_pass[64] = "";

static void wifi_set_state(LuzWifiState s, const char *msg) {
  wifi_st.state = s;
  if (msg) snprintf(wifi_st.msg, sizeof wifi_st.msg, "%s", msg);
}
void luz_wifi_status(LuzWifiStatus *st) { *st = wifi_st; }

static int iface_exists(void) {
  char p[512];
  snprintf(p, sizeof p, "%s/sys/class/net/%s", root_prefix(), wifi_iface());
  struct stat st;
  return stat(p, &st) == 0;
}
int luz_wifi_radio_on(void) {
  if (luz_mock()) return luz_settings_get_int("wifi_ligado", 1);
  if (!iface_exists()) return -1;
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return -1;
  struct ifreq ifr;
  memset(&ifr, 0, sizeof ifr);
  snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%s", wifi_iface());
  int rc = ioctl(fd, SIOCGIFFLAGS, &ifr);
  close(fd);
  if (rc < 0) return -1;
  return (ifr.ifr_flags & IFF_UP) ? 1 : 0;
}
int luz_wifi_set_radio(int on, char *err, size_t errn) {
  luz_settings_set_int("wifi_ligado", on ? 1 : 0);
  if (luz_mock()) {
    wifi_set_state(on ? LUZ_WIFI_IDLE : LUZ_WIFI_OFF,
                   on ? "Wi-Fi ligado (mock)" : "Wi-Fi desligado (mock)");
    return LUZ_OK;
  }
  if (!iface_exists()) {
    set_err(err, errn, "%s nao existe: driver Wi-Fi ainda nao provado no aparelho",
            wifi_iface());
    return LUZ_ERR_NO_DEVICE;
  }
  char out[512];
  char *argv[] = {"ip", "link", "set", (char *)wifi_iface(),
                  on ? "up" : "down", NULL};
  int rc = run_capture(argv, out, sizeof out, 5000);
  if (rc != 0) {
    set_err(err, errn, "ip link set %s %s falhou (%d): %s", wifi_iface(),
            on ? "up" : "down", rc, out);
    return LUZ_ERR_IO;
  }
  if (!on) luz_wifi_disconnect();
  wifi_set_state(on ? LUZ_WIFI_IDLE : LUZ_WIFI_OFF,
                 on ? "Wi-Fi ligado" : "Wi-Fi desligado");
  return LUZ_OK;
}
static void kill_supplicant(void) {
  char pid_path[512];
  if (state_path(pid_path, sizeof pid_path, "run/wpa_supplicant.pid") < 0)
    return;
  char *buf = read_file_cap(pid_path, 64, NULL);
  if (buf) {
    pid_t pid = (pid_t)atoi(buf);
    if (pid > 1) kill(pid, SIGTERM);
    free(buf);
  }
}
int luz_wifi_disconnect(void) {
  if (!luz_mock()) {
    char out[256];
    char *argv[] = {"wpa_cli", "-i", (char *)wifi_iface(), "terminate", NULL};
    run_capture(argv, out, sizeof out, 3000);
    kill_supplicant();
  }
  if (wifi_dhcp_pid > 0) { kill(wifi_dhcp_pid, SIGTERM); wifi_dhcp_pid = -1; }
  wifi_has_pending = 0;
  wifi_st.ssid[0] = 0; wifi_st.ip[0] = 0;
  wifi_set_state(LUZ_WIFI_IDLE, "desconectado");
  return LUZ_OK;
}
static int start_supplicant(const char *conf_path, char *err, size_t errn) {
  kill_supplicant();
  char pid_path[512], log_path[512];
  state_path(pid_path, sizeof pid_path, "run/wpa_supplicant.pid");
  state_path(log_path, sizeof log_path, "run/wpa_supplicant.log");
  char out[1024];
  char *argv[] = {"wpa_supplicant", "-B", "-i", (char *)wifi_iface(),
                  "-D", "nl80211", "-c", (char *)conf_path,
                  "-P", pid_path, "-f", log_path, NULL};
  int rc = run_capture(argv, out, sizeof out, 8000);
  if (rc != 0) {
    set_err(err, errn, "wpa_supplicant nao subiu (%d): %s (log em %s)",
            rc, out, log_path);
    return LUZ_ERR_IO;
  }
  return LUZ_OK;
}
/* Monta o SavedFull de uma conexao a partir de senha ou rede salva. */
static int build_target(const char *ssid, const char *pass, LuzSec sec,
                        SavedFull *target, char *err, size_t errn) {
  memset(target, 0, sizeof *target);
  snprintf(target->ssid, sizeof target->ssid, "%s", ssid);
  target->sec = sec;
  if (sec == LUZ_SEC_WPA3) {
    set_err(err, errn,
      "rede WPA3 pura (SAE) ainda nao suportada: exigiria guardar a senha "
      "em texto. Use a mesma rede em WPA2 ou modo misto WPA2/WPA3.");
    return LUZ_ERR_UNSUPPORTED;
  }
  if (sec == LUZ_SEC_OPEN) return LUZ_OK;
  if (!pass || !pass[0]) {
    SavedFull full[LUZ_MAX_NETS];
    int n = saved_load(full, LUZ_MAX_NETS);
    SavedFull *s = saved_find(full, n, ssid);
    if (!s || !s->secret_hex[0]) {
      set_err(err, errn, "rede %s pede senha e nao esta salva", ssid);
      return LUZ_ERR_AUTH;
    }
    *target = *s;
    return LUZ_OK;
  }
  if (sec == LUZ_SEC_WEP) {
    size_t pl = strlen(pass);
    if (pl == 5 || pl == 13) {
      hex_encode(pass, target->secret_hex, sizeof target->secret_hex);
      return LUZ_OK;
    }
    if ((pl == 10 || pl == 26)) {  /* ja veio em hex */
      snprintf(target->secret_hex, sizeof target->secret_hex, "%s", pass);
      return LUZ_OK;
    }
    set_err(err, errn, "chave WEP deve ter 5/13 caracteres (ou 10/26 hex)");
    return LUZ_ERR_ARG;
  }
  if (luz_wifi_derive_psk(ssid, pass, target->secret_hex) < 0) {
    set_err(err, errn, "senha WPA deve ter de 8 a 63 caracteres");
    return LUZ_ERR_ARG;
  }
  return LUZ_OK;
}
static int connect_begin(SavedFull *nets, int n, const char *label_ssid,
                         char *err, size_t errn) {
  if (luz_init() < 0) { set_err(err, errn, "sem diretorio de estado"); return LUZ_ERR_IO; }
  luz_settings_set_int("wifi_ligado", 1);
  snprintf(wifi_st.ssid, sizeof wifi_st.ssid, "%s", label_ssid);
  wifi_st.ip[0] = 0;
  wifi_mock_step = 0;
  wifi_deadline_ms = now_ms() + 30000;
  wifi_last_poll_ms = 0;
  if (luz_mock()) {
    wifi_set_state(LUZ_WIFI_CONNECTING, "conectando (mock)...");
    return LUZ_OK;
  }
  if (!iface_exists()) {
    wifi_set_state(LUZ_WIFI_FAILED, "wlan0 nao existe");
    set_err(err, errn,
      "%s nao existe: o driver Wi-Fi (SDIO/brcmfmac) ainda nao foi provado "
      "no aparelho. Rode wifi-test no terminal.", wifi_iface());
    return LUZ_ERR_NO_DEVICE;
  }
  char rerr[192];
  luz_wifi_set_radio(1, rerr, sizeof rerr);  /* sobe a interface; erro aparece adiante */
  char conf[512];
  int rc = wifi_conf_write(nets, n, conf, sizeof conf);
  if (rc < 0) { set_err(err, errn, "nao consegui escrever a config do wpa"); return rc; }
  rc = start_supplicant(conf, err, errn);
  if (rc < 0) { wifi_set_state(LUZ_WIFI_FAILED, "wpa_supplicant nao subiu"); return rc; }
  wifi_set_state(LUZ_WIFI_CONNECTING, "associando...");
  return LUZ_OK;
}
int luz_wifi_connect_start(const char *ssid, const char *pass_or_null,
                           LuzSec sec, char *err, size_t errn) {
  if (!ssid || !ssid[0] || strlen(ssid) > 32) {
    set_err(err, errn, "SSID invalido");
    return LUZ_ERR_ARG;
  }
  SavedFull target;
  int rc = build_target(ssid, pass_or_null, sec, &target, err, errn);
  if (rc < 0) return rc;
  wifi_pending = target;
  wifi_has_pending = 1;
  snprintf(wifi_mock_pass, sizeof wifi_mock_pass, "%s",
           pass_or_null ? pass_or_null : "");
  return connect_begin(&target, 1, ssid, err, errn);
}
int luz_wifi_autoconnect_start(char *err, size_t errn) {
  SavedFull full[LUZ_MAX_NETS];
  int n = saved_load(full, LUZ_MAX_NETS);
  if (n == 0) {
    set_err(err, errn, "nenhuma rede salva para reconectar");
    return LUZ_ERR_NOT_FOUND;
  }
  /* prioridade: uso mais recente primeiro (insertion sort simples) */
  for (int i = 1; i < n; i++) {
    SavedFull t = full[i]; int j = i - 1;
    while (j >= 0 && full[j].last_used < t.last_used) { full[j + 1] = full[j]; j--; }
    full[j + 1] = t;
  }
  wifi_pending = full[0];
  wifi_has_pending = 0;  /* ja salva; so atualiza last_used ao conectar */
  wifi_mock_pass[0] = 0;
  return connect_begin(full, n, full[0].ssid, err, errn);
}
static void wifi_connected_ok(const char *ssid_in, const char *ip) {
  char ssid[33];
  snprintf(ssid, sizeof ssid, "%s", ssid_in);
  snprintf(wifi_st.ssid, sizeof wifi_st.ssid, "%s", ssid);
  snprintf(wifi_st.ip, sizeof wifi_st.ip, "%s", ip ? ip : "");
  char msg[192];
  snprintf(msg, sizeof msg, "conectado a %s%s%s", ssid,
           ip && ip[0] ? " - IP " : "", ip ? ip : "");
  wifi_set_state(LUZ_WIFI_CONNECTED, msg);
  /* persiste/atualiza a rede salva (so agora, que conectou de verdade) */
  SavedFull full[LUZ_MAX_NETS];
  int n = saved_load(full, LUZ_MAX_NETS);
  SavedFull *s = saved_find(full, n, ssid);
  if (!s && wifi_has_pending && n < LUZ_MAX_NETS) {
    full[n] = wifi_pending;
    s = &full[n++];
  }
  if (s) {
    if (wifi_has_pending) *s = wifi_pending;
    s->last_used = (long)time(NULL);
    saved_store(full, n);
  }
  wifi_has_pending = 0;
  luz_settings_set("wifi_ultima_rede", ssid);
}
static int iface_ipv4(char *out, size_t n) {
  out[0] = 0;
  struct ifaddrs *list = NULL;
  if (getifaddrs(&list) < 0) return LUZ_ERR_IO;
  int rc = LUZ_ERR_NOT_FOUND;
  for (struct ifaddrs *p = list; p; p = p->ifa_next) {
    if (!p->ifa_addr || p->ifa_addr->sa_family != AF_INET) continue;
    if (strcmp(p->ifa_name, wifi_iface())) continue;
    struct sockaddr_in *sin = (struct sockaddr_in *)p->ifa_addr;
    if (inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t)n)) rc = LUZ_OK;
    break;
  }
  freeifaddrs(list);
  return rc;
}
static int mock_poll(void) {
  wifi_mock_step++;
  if (wifi_st.state == LUZ_WIFI_CONNECTING) {
    if (!strcmp(wifi_mock_pass, "errada123")) {
      wifi_set_state(LUZ_WIFI_FAILED,
                     "senha recusada (mock): confira a senha e tente de novo");
      wifi_has_pending = 0;
    } else if (wifi_mock_step >= 2) {
      wifi_set_state(LUZ_WIFI_DHCP, "pedindo IP (mock)...");
      wifi_mock_step = 0;
    }
  } else if (wifi_st.state == LUZ_WIFI_DHCP && wifi_mock_step >= 1) {
    wifi_connected_ok(wifi_st.ssid, "203.0.113.42");
  }
  return LUZ_OK;
}
int luz_wifi_poll(LuzWifiStatus *st) {
  if (luz_mock() &&
      (wifi_st.state == LUZ_WIFI_CONNECTING || wifi_st.state == LUZ_WIFI_DHCP))
    mock_poll();
  else if (wifi_st.state == LUZ_WIFI_CONNECTING) {
    long t = now_ms();
    if (t - wifi_last_poll_ms >= 400) {
      wifi_last_poll_ms = t;
      char out[2048];
      char *argv[] = {"wpa_cli", "-i", (char *)wifi_iface(), "status", NULL};
      run_capture(argv, out, sizeof out, 3000);
      if (strstr(out, "wpa_state=COMPLETED")) {
        char *sp = strstr(out, "\nssid=");
        if (sp) {
          char ssid[33];
          if (sscanf(sp + 6, "%32[^\n]", ssid) == 1)
            snprintf(wifi_st.ssid, sizeof wifi_st.ssid, "%s", ssid);
        }
        /* DHCP em segundo plano p/ a UI nao travar */
        pid_t pid = fork();
        if (pid == 0) {
          char cmd[512];
          char *dargv[] = {"udhcpc", "-i", (char *)wifi_iface(), "-n", "-q",
                           "-t", "8", "-T", "3", NULL};
          execv(find_cmd("udhcpc", cmd, sizeof cmd), dargv);
          _exit(127);
        }
        wifi_dhcp_pid = pid;
        wifi_deadline_ms = now_ms() + 25000;
        wifi_set_state(LUZ_WIFI_DHCP, "associado; pedindo IP (DHCP)...");
      } else if (strstr(out, "wpa_state=INTERFACE_DISABLED") ||
                 strstr(out, "wpa_state=INACTIVE")) {
        wifi_set_state(LUZ_WIFI_FAILED,
                       "interface desativada pelo driver (ver wifi-test)");
        wifi_has_pending = 0;
      } else if (t > wifi_deadline_ms) {
        wifi_set_state(LUZ_WIFI_FAILED,
          "nao associou em 30 s: senha errada, sinal fraco ou driver");
        wifi_has_pending = 0;
      }
    }
  } else if (wifi_st.state == LUZ_WIFI_DHCP && wifi_dhcp_pid > 0) {
    int status = 0;
    pid_t w = waitpid(wifi_dhcp_pid, &status, WNOHANG);
    if (w == wifi_dhcp_pid) {
      wifi_dhcp_pid = -1;
      char ip[48];
      if (WIFEXITED(status) && WEXITSTATUS(status) == 0 &&
          iface_ipv4(ip, sizeof ip) == LUZ_OK) {
        wifi_connected_ok(wifi_st.ssid, ip);
      } else if (iface_ipv4(ip, sizeof ip) == LUZ_OK) {
        wifi_connected_ok(wifi_st.ssid, ip);
      } else {
        wifi_set_state(LUZ_WIFI_FAILED,
                       "associou mas o DHCP nao deu IP (roteador?)");
        wifi_has_pending = 0;
      }
    } else if (now_ms() > wifi_deadline_ms) {
      kill(wifi_dhcp_pid, SIGTERM);
      wifi_dhcp_pid = -1;
      wifi_set_state(LUZ_WIFI_FAILED, "DHCP demorou demais");
      wifi_has_pending = 0;
    }
  }
  if (st) *st = wifi_st;
  return LUZ_OK;
}
int luz_wifi_connect_wait(int timeout_s, LuzWifiStatus *st) {
  long deadline = now_ms() + timeout_s * 1000L;
  while (now_ms() < deadline) {
    luz_wifi_poll(st);
    if (wifi_st.state == LUZ_WIFI_CONNECTED) return LUZ_OK;
    if (wifi_st.state == LUZ_WIFI_FAILED) return LUZ_ERR_AUTH;
    struct timespec ts = {0, 150000000};
    nanosleep(&ts, NULL);
  }
  if (st) *st = wifi_st;
  return LUZ_ERR_TIMEOUT;
}

/* ---------- Wi-Fi: varredura ---------- */
static pid_t scan_pid = -1;
static int scan_ready_mock = 0;
static const char *mock_scan_text =
  "BSS 02:00:00:00:01:00(on wlan0)\n\tfreq: 2412\n\tsignal: -42.00 dBm\n"
  "\tcapability: ESS Privacy ShortSlotTime (0x0411)\n\tSSID: CasaDaTati\n"
  "\tRSN:\t * Version: 1\n\t\t * Authentication suites: PSK\n"
  "BSS 02:00:00:00:02:00(on wlan0)\n\tfreq: 2437\n\tsignal: -61.00 dBm\n"
  "\tcapability: ESS Privacy ShortSlotTime (0x0411)\n\tSSID: Vizinho_5G\n"
  "\tRSN:\t * Version: 1\n\t\t * Authentication suites: PSK SAE\n"
  "BSS 02:00:00:00:03:00(on wlan0)\n\tfreq: 2462\n\tsignal: -70.00 dBm\n"
  "\tcapability: ESS ShortSlotTime (0x0401)\n\tSSID: CafeAberto\n"
  "BSS 02:00:00:00:04:00(on wlan0)\n\tfreq: 2412\n\tsignal: -78.00 dBm\n"
  "\tcapability: ESS Privacy (0x0011)\n\tSSID: RedeAntiga\n"
  "BSS 02:00:00:00:05:00(on wlan0)\n\tfreq: 5180\n\tsignal: -55.00 dBm\n"
  "\tcapability: ESS Privacy (0x0011)\n\tSSID: SoWPA3\n"
  "\tRSN:\t * Version: 1\n\t\t * Authentication suites: SAE\n"
  "BSS 02:00:00:00:06:00(on wlan0)\n\tfreq: 2412\n\tsignal: -88.00 dBm\n"
  "\tcapability: ESS Privacy (0x0011)\n\tSSID: CasaDaTati\n"
  "\tRSN:\t * Version: 1\n\t\t * Authentication suites: PSK\n";
static void mark_saved_connected(LuzNet *nets, int n) {
  for (int i = 0; i < n; i++) {
    nets[i].saved = luz_wifi_is_saved(nets[i].ssid);
    nets[i].connected = wifi_st.state == LUZ_WIFI_CONNECTED &&
                        !strcmp(wifi_st.ssid, nets[i].ssid);
  }
}
int luz_wifi_scan_start(char *err, size_t errn) {
  if (luz_mock()) { scan_ready_mock = 1; return LUZ_OK; }
  if (!iface_exists()) {
    set_err(err, errn,
      "%s nao existe: driver Wi-Fi ainda nao provado. Rode wifi-test.",
      wifi_iface());
    return LUZ_ERR_NO_DEVICE;
  }
  if (luz_init() < 0) { set_err(err, errn, "sem diretorio de estado"); return LUZ_ERR_IO; }
  char rerr[160];
  luz_wifi_set_radio(1, rerr, sizeof rerr);
  char out_path[512];
  state_path(out_path, sizeof out_path, "run/scan.txt");
  pid_t pid = fork();
  if (pid < 0) { set_err(err, errn, "fork falhou"); return LUZ_ERR_IO; }
  if (pid == 0) {
    int fd = open(out_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); close(fd); }
    char cmd[512];
    char *argv[] = {"iw", "dev", (char *)wifi_iface(), "scan", NULL};
    execv(find_cmd("iw", cmd, sizeof cmd), argv);
    _exit(127);
  }
  scan_pid = pid;
  return LUZ_OK;
}
int luz_wifi_scan_poll(LuzNet *out, int max) {
  if (luz_mock()) {
    if (!scan_ready_mock) return 0;
    scan_ready_mock = 0;
    int n = luz_wifi_parse_scan(mock_scan_text, out, max);
    mark_saved_connected(out, n);
    return n;
  }
  if (scan_pid <= 0) return LUZ_ERR_IO;
  int status = 0;
  pid_t w = waitpid(scan_pid, &status, WNOHANG);
  if (w == 0) return 0;
  scan_pid = -1;
  char out_path[512];
  state_path(out_path, sizeof out_path, "run/scan.txt");
  char *text = read_file_cap(out_path, 512 * 1024, NULL);
  if (!text) return LUZ_ERR_IO;
  int n = luz_wifi_parse_scan(text, out, max);
  if (n == 0 && strstr(text, "busy")) {
    /* scan em andamento no driver: usa o cache do ultimo scan */
    char dump[65536];
    char *argv[] = {"iw", "dev", (char *)wifi_iface(), "scan", "dump", NULL};
    if (run_capture(argv, dump, sizeof dump, 5000) == 0)
      n = luz_wifi_parse_scan(dump, out, max);
  }
  free(text);
  mark_saved_connected(out, n);
  return n;
}
int luz_wifi_scan(LuzNet *out, int max, char *err, size_t errn) {
  int rc = luz_wifi_scan_start(err, errn);
  if (rc < 0) return rc;
  long deadline = now_ms() + 30000;
  while (now_ms() < deadline) {
    int n = luz_wifi_scan_poll(out, max);
    if (n != 0) return n;
    struct timespec ts = {0, 100000000};
    nanosleep(&ts, NULL);
  }
  set_err(err, errn, "varredura demorou demais (driver travado?)");
  return LUZ_ERR_TIMEOUT;
}

/* ---------- brilho real (/sys/class/backlight) ---------- */
static int read_int_file(const char *path, int *out) {
  char *buf = read_file_cap(path, 128, NULL);
  if (!buf) return LUZ_ERR_NOT_FOUND;
  *out = atoi(buf);
  free(buf);
  return LUZ_OK;
}
static int cmp_strp(const void *a, const void *b) {
  return strcmp((const char *)a, (const char *)b);
}
int luz_backlight_info(LuzBacklight *out) {
  memset(out, 0, sizeof *out);
  char dir[512];
  snprintf(dir, sizeof dir, "%s/sys/class/backlight", root_prefix());
  DIR *d = opendir(dir);
  if (!d) return LUZ_ERR_NO_BACKLIGHT;
  char names[32][64]; int n = 0;
  struct dirent *de;
  while ((de = readdir(d)) && n < 32) {
    if (de->d_name[0] == '.') continue;
    snprintf(names[n], 64, "%.63s", de->d_name);
    n++;
  }
  closedir(d);
  qsort(names, (size_t)n, 64, cmp_strp);
  for (int i = 0; i < n; i++) {
    char p[640];
    int max_raw = 0, raw = 0;
    snprintf(p, sizeof p, "%.500s/%.63s/max_brightness", dir, names[i]);
    if (read_int_file(p, &max_raw) < 0 || max_raw <= 0) continue;
    snprintf(p, sizeof p, "%.500s/%.63s/brightness", dir, names[i]);
    if (read_int_file(p, &raw) < 0) continue;
    out->available = 1;
    snprintf(out->name, sizeof out->name, "%.63s", names[i]);
    out->max_raw = max_raw;
    out->raw = raw;
    out->pct = clampi((raw * 100 + max_raw / 2) / max_raw, 0, 100);
    return LUZ_OK;
  }
  return LUZ_ERR_NO_BACKLIGHT;
}
int luz_backlight_set_pct(int pct, char *err, size_t errn) {
  pct = clampi(pct, 0, 100);
  LuzBacklight bl;
  if (luz_backlight_info(&bl) < 0) {
    set_err(err, errn,
      "sem /sys/class/backlight: ainda nao ha driver de brilho no n81ap; "
      "a UI mantem o escurecimento por software (simulado)");
    return LUZ_ERR_NO_BACKLIGHT;
  }
  int raw = (pct * bl.max_raw + 50) / 100;
  if (pct > 0 && raw < 1) raw = 1;  /* nao apagar a tela sem querer */
  if (raw > bl.max_raw) raw = bl.max_raw;
  char p[640], val[32];
  snprintf(p, sizeof p, "%s/sys/class/backlight/%s/brightness",
           root_prefix(), bl.name);
  snprintf(val, sizeof val, "%d\n", raw);
  FILE *f = fopen(p, "w");
  if (!f) {
    set_err(err, errn, "nao consegui escrever em %s (%s)", p, strerror(errno));
    return LUZ_ERR_IO;
  }
  int ok = fputs(val, f) >= 0;
  if (fclose(f) != 0) ok = 0;
  if (!ok) { set_err(err, errn, "escrita do brilho falhou"); return LUZ_ERR_IO; }
  int back = -1;
  read_int_file(p, &back);
  if (back != raw) {
    set_err(err, errn, "brilho nao pegou: pedi %d, sysfs mostra %d", raw, back);
    return LUZ_ERR_IO;
  }
  luz_settings_set_int("brilho", pct);
  return LUZ_OK;
}

/* ---------- temas: parse minimo do JSON (mesmo formato da UI v5) ---------- */
static int json_str(const char *buf, const char *key, char *out, size_t n) {
  char pat[80];
  snprintf(pat, sizeof pat, "\"%s\"", key);
  const char *p = strstr(buf, pat);
  if (!p) return 0;
  p = strchr(p + strlen(pat), ':');
  if (!p) return 0;
  p = strchr(p, '"');
  if (!p) return 0;
  p++;
  const char *e = strchr(p, '"');
  if (!e) return 0;
  size_t len = (size_t)(e - p);
  if (len >= n) len = n - 1;
  memcpy(out, p, len); out[len] = 0;
  return 1;
}
static int json_int(const char *buf, const char *key, int *out) {
  char pat[80];
  snprintf(pat, sizeof pat, "\"%s\"", key);
  const char *p = strstr(buf, pat);
  if (!p) return 0;
  p = strchr(p + strlen(pat), ':');
  if (!p) return 0;
  *out = (int)strtol(p + 1, NULL, 10);
  return 1;
}
static unsigned hex_color(const char *s) {
  if (!s) return 0;
  if (*s == '#') s++;
  return (unsigned)strtol(s, NULL, 16) & 0xffffff;
}
static const char *base_name(const char *path) {
  const char *b = strrchr(path, '/');
  return b ? b + 1 : path;
}
static void slugify(const char *name, char *out, size_t n) {
  size_t pos = 0;
  for (const unsigned char *p = (const unsigned char *)name; *p && pos + 1 < n; p++) {
    unsigned char c = *p;
    if (c >= 0x80) continue;  /* acentos fora do slug */
    c = (unsigned char)tolower(c);
    if (isalnum(c)) out[pos++] = (char)c;
    else if (pos && out[pos - 1] != '-') out[pos++] = '-';
  }
  while (pos && out[pos - 1] == '-') pos--;
  out[pos] = 0;
  if (!pos) snprintf(out, n, "tema");
}
static const char *catalog_dir(void) {
  static char buf[512];
  const char *e = getenv("LUZOS_CATALOG_DIR");
  if (e && e[0]) { snprintf(buf, sizeof buf, "%s", e); return buf; }
  static const char *candidates[] = {
    "/usr/share/luzos/catalogo", "catalog", "system-v8/catalog",
    "../system-v8/catalog", NULL};
  for (int i = 0; candidates[i]; i++) {
    DIR *d = opendir(candidates[i]);
    if (d) { closedir(d); snprintf(buf, sizeof buf, "%s", candidates[i]); return buf; }
  }
  snprintf(buf, sizeof buf, "/usr/share/luzos/catalogo");
  return buf;
}
static int parse_theme_entry(const char *json_path, const char *slug,
                             LuzThemeEntry *e) {
  char *buf = read_file_cap(json_path, 16384, NULL);
  if (!buf) return LUZ_ERR_NOT_FOUND;
  memset(e, 0, sizeof *e);
  snprintf(e->slug, sizeof e->slug, "%s", slug);
  snprintf(e->path, sizeof e->path, "%s", json_path);
  char s[512];
  snprintf(e->name, sizeof e->name, "%s", slug);
  if (json_str(buf, "name", s, sizeof s))
    snprintf(e->name, sizeof e->name, "%.60s", s);
  if (json_str(buf, "autor", s, sizeof s))
    snprintf(e->author, sizeof e->author, "%.60s", s);
  if (json_str(buf, "descricao", s, sizeof s))
    snprintf(e->desc, sizeof e->desc, "%.150s", s);
  if (json_str(buf, "bg1", s, sizeof s)) e->bg1 = hex_color(s);
  if (json_str(buf, "bg2", s, sizeof s)) e->bg2 = hex_color(s);
  if (json_str(buf, "bg3", s, sizeof s)) e->bg3 = hex_color(s);
  if (json_str(buf, "accent", s, sizeof s)) e->accent = hex_color(s);
  int v = 1;
  if (json_int(buf, "dark", &v)) e->dark = !!v;
  if (json_str(buf, "wallpaper", s, sizeof s) && s[0]) {
    if (s[0] == '/' || file_exists(s)) {
      snprintf(e->wallpaper, sizeof e->wallpaper, "%s", s);
    } else {
      /* relativo a pasta do tema.json */
      snprintf(e->wallpaper, sizeof e->wallpaper, "%s", json_path);
      char *slash = strrchr(e->wallpaper, '/');
      if (slash)
        snprintf(slash + 1, sizeof e->wallpaper - (size_t)(slash + 1 - e->wallpaper),
                 "%s", s);
      else snprintf(e->wallpaper, sizeof e->wallpaper, "%s", s);
    }
    if (!file_exists(e->wallpaper)) e->wallpaper[0] = 0;
  }
  free(buf);
  char installed[512];
  char rel[160];
  snprintf(rel, sizeof rel, "temas/%s.json", slug);
  e->installed = state_path(installed, sizeof installed, rel) == LUZ_OK &&
                 file_exists(installed);
  char cur[64] = "";
  luz_settings_get("tema_slug", cur, sizeof cur, "");
  e->current = !strcmp(cur, slug);
  return LUZ_OK;
}
int luz_catalog_list(LuzThemeEntry *out, int max) {
  const char *dir = catalog_dir();
  DIR *d = opendir(dir);
  if (!d) return 0;
  char names[LUZ_MAX_THEMES][128]; int nn = 0;
  struct dirent *de;
  while ((de = readdir(d)) && nn < LUZ_MAX_THEMES) {
    size_t l = strlen(de->d_name);
    if (l > 5 && !strcmp(de->d_name + l - 5, ".json"))
      snprintf(names[nn++], 128, "%s", de->d_name);
  }
  closedir(d);
  qsort(names, (size_t)nn, 128, cmp_strp);
  int n = 0;
  for (int i = 0; i < nn && n < max; i++) {
    char slug[64], path[512];
    snprintf(slug, sizeof slug, "%.63s", names[i]);
    slug[strlen(slug) - 5] = 0;
    snprintf(path, sizeof path, "%.380s/%.127s", dir, names[i]);
    if (parse_theme_entry(path, slug, &out[n]) == LUZ_OK) n++;
  }
  return n;
}
static LuzThemeEntry *catalog_find(LuzThemeEntry *list, int n, const char *slug) {
  for (int i = 0; i < n; i++)
    if (!strcmp(list[i].slug, slug)) return &list[i];
  return NULL;
}
/* Regrava o tema.json instalado com o wallpaper apontando p/ o estado. */
static int install_theme_json(const char *src_json, const char *slug,
                              const char *wallpaper_src,
                              char *installed_out, size_t n) {
  if (luz_init() < 0) return LUZ_ERR_IO;
  char rel[160], dst[512];
  snprintf(rel, sizeof rel, "temas/%s.json", slug);
  if (state_path(dst, sizeof dst, rel) < 0) return LUZ_ERR_ARG;
  char *buf = read_file_cap(src_json, 16384, NULL);
  if (!buf) return LUZ_ERR_NOT_FOUND;
  char wp_dst[512] = "";
  if (wallpaper_src && wallpaper_src[0] && file_exists(wallpaper_src)) {
    char wrel[200];
    snprintf(wrel, sizeof wrel, "wallpapers/%s", base_name(wallpaper_src));
    if (state_path(wp_dst, sizeof wp_dst, wrel) == LUZ_OK &&
        copy_file(wallpaper_src, wp_dst) < 0)
      wp_dst[0] = 0;
  }
  /* copia os campos conhecidos (formato da UI) + autor/descricao */
  char name[64] = "", autor[64] = "", desc[160] = "", s[64];
  unsigned bg1 = 0, bg2 = 0, bg3 = 0, accent = 0;
  int dark = 1, clock_scale = 16, v;
  if (json_str(buf, "name", s, sizeof s)) snprintf(name, sizeof name, "%s", s);
  if (json_str(buf, "autor", s, sizeof s)) snprintf(autor, sizeof autor, "%s", s);
  if (json_str(buf, "descricao", s, sizeof s)) snprintf(desc, sizeof desc, "%.150s", s);
  if (json_str(buf, "bg1", s, sizeof s)) bg1 = hex_color(s);
  if (json_str(buf, "bg2", s, sizeof s)) bg2 = hex_color(s);
  if (json_str(buf, "bg3", s, sizeof s)) bg3 = hex_color(s);
  if (json_str(buf, "accent", s, sizeof s)) accent = hex_color(s);
  if (json_int(buf, "dark", &v)) dark = !!v;
  if (json_int(buf, "clock_scale", &v)) clock_scale = clampi(v, 10, 18);
  free(buf);
  char out[2048]; size_t pos = 0;
  pos += (size_t)snprintf(out + pos, sizeof out - pos,
    "{\n  \"name\": \"%s\",\n  \"bg1\": \"#%06x\",\n  \"bg2\": \"#%06x\",\n"
    "  \"bg3\": \"#%06x\",\n  \"accent\": \"#%06x\",\n  \"dark\": %d,\n"
    "  \"clock_scale\": %d",
    name[0] ? name : slug, bg1, bg2, bg3, accent, dark, clock_scale);
  if (autor[0])
    pos += (size_t)snprintf(out + pos, sizeof out - pos,
                            ",\n  \"autor\": \"%s\"", autor);
  if (desc[0])
    pos += (size_t)snprintf(out + pos, sizeof out - pos,
                            ",\n  \"descricao\": \"%s\"", desc);
  if (wp_dst[0])
    pos += (size_t)snprintf(out + pos, sizeof out - pos,
                            ",\n  \"wallpaper\": \"%s\"", wp_dst);
  pos += (size_t)snprintf(out + pos, sizeof out - pos, "\n}\n");
  int rc = write_file_mode(dst, out, pos, 0644);
  if (rc == LUZ_OK && installed_out) snprintf(installed_out, n, "%s", dst);
  return rc;
}
int luz_theme_apply(const char *slug, char *installed_json, size_t n,
                    char *err, size_t errn) {
  LuzThemeEntry list[LUZ_MAX_THEMES];
  int cnt = luz_catalog_list(list, LUZ_MAX_THEMES);
  LuzThemeEntry *e = catalog_find(list, cnt, slug);
  char src[512], wp[512] = "";
  if (e) {
    snprintf(src, sizeof src, "%s", e->path);
    snprintf(wp, sizeof wp, "%s", e->wallpaper);
  } else {
    /* tema ja instalado (importado) fora do catalogo */
    char rel[160];
    snprintf(rel, sizeof rel, "temas/%s.json", slug);
    if (state_path(src, sizeof src, rel) < 0 || !file_exists(src)) {
      set_err(err, errn, "tema '%s' nao esta no catalogo nem instalado", slug);
      return LUZ_ERR_NOT_FOUND;
    }
    LuzThemeEntry tmp;
    if (parse_theme_entry(src, slug, &tmp) == LUZ_OK)
      snprintf(wp, sizeof wp, "%s", tmp.wallpaper);
  }
  char installed[512];
  int rc = install_theme_json(src, slug, wp, installed, sizeof installed);
  if (rc < 0) { set_err(err, errn, "nao consegui instalar o tema %s", slug); return rc; }
  luz_settings_set("tema_slug", slug);
  luz_settings_set("tema_path", installed);
  if (installed_json) snprintf(installed_json, n, "%s", installed);
  return LUZ_OK;
}
int luz_theme_export(const char *slug_or_null, const char *out_path,
                     char *err, size_t errn) {
  char slug[64] = "";
  if (slug_or_null) snprintf(slug, sizeof slug, "%s", slug_or_null);
  else luz_settings_get("tema_slug", slug, sizeof slug, "");
  if (!slug[0]) {
    set_err(err, errn, "nenhum tema vigente para exportar");
    return LUZ_ERR_NOT_FOUND;
  }
  /* garante instalado (p/ exportar o que esta valendo) */
  char installed[512];
  int rc = luz_theme_apply(slug, installed, sizeof installed, err, errn);
  if (rc < 0) return rc;
  LuzThemeEntry e;
  parse_theme_entry(installed, slug, &e);
  PkgEntry entries[3]; int n = 0;
  size_t len = 0;
  char *json = read_file_cap(installed, 16384, &len);
  if (!json) { set_err(err, errn, "tema instalado ilegivel"); return LUZ_ERR_IO; }
  snprintf(entries[n].name, 160, "tema.json");
  entries[n].data = (unsigned char *)json; entries[n].len = len; n++;
  char *wp_data = NULL;
  if (e.wallpaper[0]) {
    size_t wlen = 0;
    wp_data = read_file_cap(e.wallpaper, PKG_MAX_ENTRY, &wlen);
    if (wp_data) {
      snprintf(entries[n].name, 160, "wallpaper.ppm");
      entries[n].data = (unsigned char *)wp_data; entries[n].len = wlen; n++;
    }
  }
  char meta[512];
  int mlen = snprintf(meta, sizeof meta,
    "formato=luztema-1\nnome=%s\nautor=%s\ndescricao=%s\nslug=%s\n"
    "exportado_por=LuzOS %s\n", e.name, e.author, e.desc, slug, LUZOS_VERSION);
  snprintf(entries[n].name, 160, "meta.txt");
  entries[n].data = (unsigned char *)meta; entries[n].len = (size_t)mlen; n++;
  rc = pkg_write(out_path, entries, n);
  free(json); free(wp_data);
  if (rc < 0) set_err(err, errn, "nao consegui escrever %s", out_path);
  return rc;
}
int luz_theme_import(const char *pkg_path, char *slug_out, size_t slug_n,
                     char *err, size_t errn) {
  PkgEntry entries[PKG_MAX_ENTRIES]; int n = 0;
  int rc = pkg_read(pkg_path, entries, PKG_MAX_ENTRIES, &n);
  if (rc < 0) {
    set_err(err, errn, "pacote de tema invalido ou adulterado (%s)", pkg_path);
    return rc;
  }
  PkgEntry *json = pkg_find(entries, n, "tema.json");
  PkgEntry *wp = pkg_find(entries, n, "wallpaper.ppm");
  for (int i = 0; i < n; i++) {
    if (strcmp(entries[i].name, "tema.json") &&
        strcmp(entries[i].name, "wallpaper.ppm") &&
        strcmp(entries[i].name, "meta.txt")) {
      set_err(err, errn, "pacote com arquivo inesperado: %s", entries[i].name);
      pkg_free(entries, n);
      return LUZ_ERR_FORMAT;
    }
  }
  if (!json) {
    set_err(err, errn, "pacote sem tema.json");
    pkg_free(entries, n);
    return LUZ_ERR_FORMAT;
  }
  char name[64] = "tema";
  json_str((char *)json->data, "name", name, sizeof name);
  char slug[64];
  slugify(name, slug, sizeof slug);
  if (luz_init() < 0) { pkg_free(entries, n); return LUZ_ERR_IO; }
  /* grava json + wallpaper num staging e instala pelo caminho normal */
  char stage_json[512], stage_wp[512] = "";
  state_path(stage_json, sizeof stage_json, "run/import-tema.json");
  rc = write_file_mode(stage_json, json->data, json->len, 0644);
  if (rc == LUZ_OK && wp) {
    char wrel[200];
    snprintf(wrel, sizeof wrel, "wallpapers/%s.ppm", slug);
    if (state_path(stage_wp, sizeof stage_wp, wrel) == LUZ_OK)
      rc = write_file_mode(stage_wp, wp->data, wp->len, 0644);
  }
  pkg_free(entries, n);
  if (rc < 0) { set_err(err, errn, "nao consegui gravar o tema importado"); return rc; }
  char installed[512];
  rc = install_theme_json(stage_json, slug, stage_wp, installed,
                          sizeof installed);
  unlink(stage_json);
  if (rc < 0) { set_err(err, errn, "tema importado nao instalou"); return rc; }
  if (slug_out) snprintf(slug_out, slug_n, "%s", slug);
  return LUZ_OK;
}

/* ---------- backup exportavel ---------- */
static int add_file_entry(PkgEntry *entries, int *n, int max,
                          const char *name, const char *path) {
  if (*n >= max || !file_exists(path)) return 0;
  size_t len = 0;
  char *data = read_file_cap(path, PKG_MAX_ENTRY, &len);
  if (!data) return 0;
  snprintf(entries[*n].name, 160, "%s", name);
  entries[*n].data = (unsigned char *)data;
  entries[*n].len = len;
  (*n)++;
  return 1;
}
int luz_backup_export(const char *out_path, int include_wifi,
                      char *err, size_t errn) {
  if (luz_init() < 0) { set_err(err, errn, "sem diretorio de estado"); return LUZ_ERR_IO; }
  PkgEntry entries[PKG_MAX_ENTRIES]; int n = 0;
  char meta[512];
  time_t t = time(NULL);
  struct tm tmv; localtime_r(&t, &tmv);
  char when[32];
  strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &tmv);
  int mlen = snprintf(meta, sizeof meta,
    "formato=luzbackup-1\nversao_luzos=%s\ndata=%s\naparelho=iPod touch 4 (n81ap)\n"
    "inclui_wifi=%d\n", LUZOS_VERSION, when, include_wifi ? 1 : 0);
  snprintf(entries[n].name, 160, "meta.txt");
  entries[n].data = (unsigned char *)strdup(meta);
  entries[n].len = (size_t)mlen; n++;
  char p[512];
  settings_path(p, sizeof p);
  add_file_entry(entries, &n, PKG_MAX_ENTRIES, "settings.conf", p);
  if (include_wifi) {
    saved_path(p, sizeof p);
    add_file_entry(entries, &n, PKG_MAX_ENTRIES, "wifi-saved.conf", p);
  }
  static const struct { const char *dir, *prefix, *suffix; } groups[] = {
    {"temas", "temas/", ".json"}, {"wallpapers", "wallpapers/", ".ppm"}};
  for (size_t g = 0; g < sizeof groups / sizeof groups[0]; g++) {
    char dir[512];
    if (state_path(dir, sizeof dir, groups[g].dir) < 0) continue;
    DIR *d = opendir(dir);
    if (!d) continue;
    struct dirent *de;
    while ((de = readdir(d)) && n < PKG_MAX_ENTRIES) {
      size_t l = strlen(de->d_name), sl = strlen(groups[g].suffix);
      if (l <= sl || strcmp(de->d_name + l - sl, groups[g].suffix)) continue;
      char name[200], path[640];
      snprintf(name, sizeof name, "%s%s", groups[g].prefix, de->d_name);
      snprintf(path, sizeof path, "%s/%s", dir, de->d_name);
      add_file_entry(entries, &n, PKG_MAX_ENTRIES, name, path);
    }
    closedir(d);
  }
  int rc = pkg_write(out_path, entries, n);
  pkg_free(entries, n);
  if (rc < 0) set_err(err, errn, "nao consegui escrever %s", out_path);
  return rc;
}
int luz_backup_import(const char *pkg_path, char *err, size_t errn) {
  PkgEntry entries[PKG_MAX_ENTRIES]; int n = 0;
  int rc = pkg_read(pkg_path, entries, PKG_MAX_ENTRIES, &n);
  if (rc < 0) {
    set_err(err, errn, "backup invalido ou adulterado (%s)", pkg_path);
    return rc;
  }
  if (!pkg_find(entries, n, "meta.txt")) {
    set_err(err, errn, "arquivo sem meta.txt: nao parece um .luzbackup");
    pkg_free(entries, n);
    return LUZ_ERR_FORMAT;
  }
  if (luz_init() < 0) { pkg_free(entries, n); return LUZ_ERR_IO; }
  int restored = 0;
  for (int i = 0; i < n; i++) {
    const char *name = entries[i].name;
    int allowed = !strcmp(name, "meta.txt") ||
                  !strcmp(name, "settings.conf") ||
                  !strcmp(name, "wifi-saved.conf") ||
                  !strncmp(name, "temas/", 6) ||
                  !strncmp(name, "wallpapers/", 11);
    if (!allowed || strchr(name, '/') != strrchr(name, '/')) {
      set_err(err, errn, "backup com arquivo inesperado: %s", name);
      pkg_free(entries, n);
      return LUZ_ERR_FORMAT;
    }
    if (!strcmp(name, "meta.txt")) continue;
    char dst[512];
    if (state_path(dst, sizeof dst, name) < 0) continue;
    int mode = !strcmp(name, "wifi-saved.conf") ? 0600 : 0644;
    if (write_file_mode(dst, entries[i].data, entries[i].len, mode) == LUZ_OK)
      restored++;
  }
  pkg_free(entries, n);
  set_err(err, errn, "backup restaurado: %d arquivo(s)", restored);
  return LUZ_OK;
}

/* ---------- relatorio de diagnostico ---------- */
typedef struct { char *buf; size_t len, cap; } StrBuf;
static void sb_add(StrBuf *sb, const char *s) {
  size_t n = strlen(s);
  if (sb->len + n + 1 > sb->cap) {
    size_t ncap = (sb->len + n + 1) * 2 + 4096;
    char *nb = realloc(sb->buf, ncap);
    if (!nb) return;
    sb->buf = nb; sb->cap = ncap;
  }
  memcpy(sb->buf + sb->len, s, n + 1);
  sb->len += n;
}
static void sb_printf(StrBuf *sb, const char *fmt, ...) {
  char tmp[1024];
  va_list ap; va_start(ap, fmt);
  vsnprintf(tmp, sizeof tmp, fmt, ap);
  va_end(ap);
  sb_add(sb, tmp);
}
/* Mascara os 3 ultimos octetos de MACs (XX:XX:XX:XX:XX:XX -> XX:XX:XX:**:**:**) */
static void redact_macs(char *s) {
  for (char *p = s; *p; p++) {
    int ok = 1;
    for (int i = 0; i < 17; i++) {
      if (i % 3 == 2) { if (p[i] != ':') { ok = 0; break; } }
      else if (!isxdigit((unsigned char)p[i])) { ok = 0; break; }
    }
    if (ok && p[17] && isxdigit((unsigned char)p[17])) ok = 0;
    if (ok) {
      memcpy(p + 9, "**:**:**", 8);
      p += 16;
    }
  }
}
static void diag_section(StrBuf *sb, const char *title) {
  sb_printf(sb, "\n===== %s =====\n", title);
}
static void diag_cmd(StrBuf *sb, const char *label, char *const argv[],
                     int completo) {
  static char out[262144];
  int rc = run_capture(argv, out, sizeof out, 6000);
  sb_printf(sb, "--- %s (rc=%d)\n", label, rc);
  if (out[0]) {
    if (!completo) redact_macs(out);
    sb_add(sb, out);
    if (out[strlen(out) - 1] != '\n') sb_add(sb, "\n");
  } else sb_add(sb, "(sem saida)\n");
}
static void diag_file(StrBuf *sb, const char *label, const char *path,
                      size_t cap, int completo) {
  sb_printf(sb, "--- %s (%s)\n", label, path);
  char *buf = read_file_cap(path, cap, NULL);
  if (!buf) { sb_add(sb, "(ausente ou ilegivel)\n"); return; }
  if (!completo) redact_macs(buf);
  sb_add(sb, buf);
  if (buf[0] && buf[strlen(buf) - 1] != '\n') sb_add(sb, "\n");
  free(buf);
}
static void diag_tail(StrBuf *sb, const char *label, char *const argv[],
                      int lines, int completo) {
  static char out[524288];
  int rc = run_capture(argv, out, sizeof out, 8000);
  sb_printf(sb, "--- %s (ultimas %d linhas, rc=%d)\n", label, lines, rc);
  if (!out[0]) { sb_add(sb, "(sem saida - pode precisar de root)\n"); return; }
  if (!completo) redact_macs(out);
  int total = 0;
  for (char *p = out; *p; p++) if (*p == '\n') total++;
  char *start = out;
  for (int skip = total - lines; skip > 0 && *start; start++)
    if (*start == '\n') skip--;
  sb_add(sb, start);
}
int luz_diag_generate(const char *out_path_or_null, int completo,
                      char *path_out, size_t path_n,
                      char *err, size_t errn) {
  if (luz_init() < 0) { set_err(err, errn, "sem diretorio de estado"); return LUZ_ERR_IO; }
  StrBuf sb = {NULL, 0, 0};
  time_t t = time(NULL);
  struct tm tmv; localtime_r(&t, &tmv);
  char when[40];
  strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S %z", &tmv);
  sb_printf(&sb,
    "LuzOS - relatorio de diagnostico\n"
    "================================\n"
    "Gerado em: %s\n"
    "Versao: LuzOS %s (%s)\n"
    "Aparelho alvo: iPod touch 4 (n81ap), A4, 256 MB, 640x960\n"
    "Modo: %s%s\n"
    "\n"
    "AVISO DE PRIVACIDADE: este arquivo NAO contem senha nem PSK de Wi-Fi.\n"
    "%s"
    "Estado honesto: boot/interface/botoes provados no aparelho;\n"
    "touch, Wi-Fi, brilho real, Bluetooth e audio ainda NAO provados\n"
    "(kit v7.2 nao testado). Este relatorio serve justamente p/ provar.\n",
    when, LUZOS_VERSION, LUZOS_FRONT,
    luz_mock() ? "MOCK (host, dados simulados)" : "real",
    completo ? " + completo (MACs visiveis)" : "",
    completo ? "MACs aparecem inteiros porque o modo completo foi pedido.\n"
             : "MACs estao mascarados (XX:XX:XX:**:**:**).\n");

  diag_section(&sb, "sistema");
  { char *a[] = {"uname", "-a", NULL}; diag_cmd(&sb, "uname -a", a, completo); }
  { char p[512]; snprintf(p, sizeof p, "%s/proc/cmdline", root_prefix());
    diag_file(&sb, "cmdline", p, 4096, completo); }
  { char p[512]; snprintf(p, sizeof p, "%s/proc/uptime", root_prefix());
    diag_file(&sb, "uptime (s)", p, 256, completo); }
  { char p[512]; snprintf(p, sizeof p, "%s/proc/meminfo", root_prefix());
    diag_file(&sb, "meminfo", p, 4096, completo); }
  { char p[512]; snprintf(p, sizeof p, "%s/proc/cpuinfo", root_prefix());
    diag_file(&sb, "cpuinfo", p, 8192, completo); }
  { char *a[] = {"df", "-h", NULL}; diag_cmd(&sb, "df -h", a, completo); }
  { char p[512]; snprintf(p, sizeof p, "%s/proc/mounts", root_prefix());
    diag_file(&sb, "mounts", p, 8192, completo); }
  { char *a[] = {"lsmod", NULL}; diag_cmd(&sb, "lsmod", a, completo); }

  diag_section(&sb, "kernel (dmesg)");
  { char *a[] = {"dmesg", NULL}; diag_tail(&sb, "dmesg", a, 300, completo); }

  diag_section(&sb, "rede / Wi-Fi");
  sb_printf(&sb, "interface: %s (existe: %s, radio: %s)\n", wifi_iface(),
            luz_mock() ? "mock" : iface_exists() ? "sim" : "NAO",
            luz_wifi_radio_on() == 1 ? "ligado" :
            luz_wifi_radio_on() == 0 ? "desligado" : "desconhecido");
  LuzWifiStatus st; luz_wifi_status(&st);
  sb_printf(&sb, "estado da UI: %d ssid=%s ip=%s msg=%s\n", (int)st.state,
            st.ssid, st.ip, st.msg);
  { char *a[] = {"ip", "addr", NULL}; diag_cmd(&sb, "ip addr", a, completo); }
  { char *a[] = {"ip", "route", NULL}; diag_cmd(&sb, "ip route", a, completo); }
  { char *a[] = {"iw", "dev", NULL}; diag_cmd(&sb, "iw dev", a, completo); }
  { char *a[] = {"iw", "dev", (char *)wifi_iface(), "link", NULL};
    diag_cmd(&sb, "iw link", a, completo); }
  { char *a[] = {"wpa_cli", "-i", (char *)wifi_iface(), "status", NULL};
    diag_cmd(&sb, "wpa_cli status", a, completo); }
  { char *a[] = {"rfkill", "list", NULL};
    diag_cmd(&sb, "rfkill list", a, completo); }
  LuzSaved saved[LUZ_MAX_NETS];
  int ns = luz_wifi_saved_list(saved, LUZ_MAX_NETS);
  sb_printf(&sb, "--- redes salvas (%d, sem senha/PSK)\n", ns);
  for (int i = 0; i < ns; i++)
    sb_printf(&sb, "  %s [%s] ultimo uso: %ld\n", saved[i].ssid,
              luz_sec_name(saved[i].sec), saved[i].last_used);
  { char p[512];
    snprintf(p, sizeof p, "%s/sys/bus/sdio/devices", root_prefix());
    DIR *d = opendir(p);
    sb_printf(&sb, "--- SDIO (%s): %s\n", p, d ? "" : "(ausente)");
    if (d) {
      struct dirent *de;
      while ((de = readdir(d))) {
        if (de->d_name[0] == '.') continue;
        char vp[640], *vendor = NULL, *device = NULL;
        snprintf(vp, sizeof vp, "%.380s/%.200s/vendor", p, de->d_name);
        vendor = read_file_cap(vp, 64, NULL);
        snprintf(vp, sizeof vp, "%.380s/%.200s/device", p, de->d_name);
        device = read_file_cap(vp, 64, NULL);
        sb_printf(&sb, "  %s vendor=%s device=%s\n", de->d_name,
                  vendor ? vendor : "?", device ? device : "?");
        free(vendor); free(device);
      }
      closedir(d);
    } }

  diag_section(&sb, "entradas (touch/botoes)");
  { char p[512];
    snprintf(p, sizeof p, "%s/proc/bus/input/devices", root_prefix());
    diag_file(&sb, "input devices", p, 16384, completo); }
  { char p[512];
    snprintf(p, sizeof p, "%s/dev/input", root_prefix());
    DIR *d = opendir(p);
    sb_printf(&sb, "--- %s: ", p);
    if (!d) sb_add(&sb, "(ausente)\n");
    else {
      struct dirent *de;
      while ((de = readdir(d)))
        if (de->d_name[0] != '.') sb_printf(&sb, "%s ", de->d_name);
      sb_add(&sb, "\n");
      closedir(d);
    } }

  diag_section(&sb, "tela / brilho / bateria");
  { char p[512];
    snprintf(p, sizeof p, "%s/sys/class/graphics/fb0/virtual_size",
             root_prefix());
    diag_file(&sb, "fb0 virtual_size", p, 256, completo); }
  LuzBacklight bl;
  if (luz_backlight_info(&bl) == LUZ_OK)
    sb_printf(&sb, "backlight: %s raw=%d max=%d (%d%%)\n", bl.name, bl.raw,
              bl.max_raw, bl.pct);
  else
    sb_add(&sb, "backlight: NENHUM device em /sys/class/backlight "
                "(brilho da UI e simulado por software)\n");
  { char p[512];
    snprintf(p, sizeof p, "%s/sys/class/power_supply", root_prefix());
    DIR *d = opendir(p);
    if (!d) sb_add(&sb, "power_supply: (ausente - sem driver de bateria/PMU)\n");
    else {
      struct dirent *de;
      int any = 0;
      while ((de = readdir(d))) {
        if (de->d_name[0] == '.') continue;
        any = 1;
        char up[640];
        snprintf(up, sizeof up, "%.380s/%.200s/uevent", p, de->d_name);
        diag_file(&sb, de->d_name, up, 4096, completo);
      }
      if (!any) sb_add(&sb, "power_supply: (vazio)\n");
      closedir(d);
    } }

  diag_section(&sb, "configuracoes LuzOS (sem segredos)");
  { char p[512]; settings_path(p, sizeof p);
    diag_file(&sb, "settings.conf", p, 8192, completo); }
  sb_printf(&sb, "diretorio de estado: %s\n", luz_state_dir());
  sb_add(&sb, "\nFim do relatorio. Envie este arquivo para quem esta "
              "acompanhando o teste.\n");

  char path[512];
  if (out_path_or_null) {
    snprintf(path, sizeof path, "%s", out_path_or_null);
  } else {
    char stamp[32], rel[160];
    strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tmv);
    snprintf(rel, sizeof rel, "diagnosticos/luzos-diagnostico-%s.txt", stamp);
    if (state_path(path, sizeof path, rel) < 0) {
      free(sb.buf);
      set_err(err, errn, "caminho do relatorio invalido");
      return LUZ_ERR_ARG;
    }
  }
  int rc = write_file_mode(path, sb.buf ? sb.buf : "", sb.len, 0644);
  free(sb.buf);
  if (rc < 0) {
    set_err(err, errn, "nao consegui escrever %s", path);
    return rc;
  }
  if (path_out) snprintf(path_out, path_n, "%s", path);
  return LUZ_OK;
}
