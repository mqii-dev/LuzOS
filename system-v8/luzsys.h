/* luzsys: camada de sistema do LuzOS 0.8 (frente C da v8.0).
 *
 * Wi-Fi pela interface (iw + wpa_supplicant), brilho real via
 * /sys/class/backlight, loja local de temas/wallpapers, backup
 * exportavel de configuracoes e relatorio de diagnostico em um toque.
 *
 * HONESTIDADE: nada disto foi provado no iPod ainda. Wi-Fi depende do
 * driver SDIO/brcmfmac enumerar wlan0 (v7.2 nao testada), touch depende
 * do driver de touch, brilho depende de existir um device em
 * /sys/class/backlight (hoje nao ha driver de backlight conhecido no
 * n81ap; sem ele a UI usa o escurecimento por software da v5 e rotula
 * como simulado). Tudo aqui e testavel no host:
 *   LUZOS_MOCK=1        Wi-Fi simulado (scan/conexao deterministicos)
 *   LUZOS_STATE_DIR=DIR estado (settings, redes salvas, temas) fora do
 *                       padrao /var/lib/luzos
 *   LUZOS_ROOT_PREFIX=D prefixo p/ /sys e /proc (sysfs falso nos testes)
 *   LUZOS_CATALOG_DIR=D catalogo da loja (padrao /usr/share/luzos/catalogo,
 *                       senao ./catalog)
 *   LUZOS_WIFI_IFACE=wlan0
 *
 * Seguranca: a senha do Wi-Fi nunca e gravada em texto. Guardamos so o
 * PSK derivado (PBKDF2-HMAC-SHA1, 4096 iteracoes, igual ao
 * wpa_passphrase) em wifi-saved.conf modo 0600. WPA3 puro (SAE) exige a
 * senha em texto no wpa_supplicant, entao e recusado com mensagem clara
 * em vez de guardar a senha; WPA2 e WPA2/WPA3 misto funcionam via PSK.
 * O relatorio de diagnostico nunca inclui senha nem PSK.
 */
#ifndef LUZSYS_H
#define LUZSYS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LUZOS_VERSION "0.8.0-dev"
#define LUZOS_FRONT "frente C (sistema) da v8.0, host-side, nao provado no aparelho"

enum {
  LUZ_OK = 0,
  LUZ_ERR_IO = -1,
  LUZ_ERR_ARG = -2,
  LUZ_ERR_NO_DEVICE = -3,   /* ex.: wlan0 nao existe */
  LUZ_ERR_NO_BACKLIGHT = -4,
  LUZ_ERR_TIMEOUT = -5,
  LUZ_ERR_AUTH = -6,
  LUZ_ERR_UNSUPPORTED = -7,
  LUZ_ERR_FORMAT = -8,
  LUZ_ERR_NOT_FOUND = -9
};
const char *luz_err_str(int err);

/* Cria a arvore de estado. Seguro chamar varias vezes. */
int luz_init(void);
const char *luz_state_dir(void);
int luz_mock(void);

/* ---------- configuracoes (settings.conf, chave=valor) ---------- */
int luz_settings_get(const char *key, char *out, size_t n, const char *def);
int luz_settings_get_int(const char *key, int def);
int luz_settings_set(const char *key, const char *value);
int luz_settings_set_int(const char *key, int value);

/* ---------- Wi-Fi ---------- */
typedef enum {
  LUZ_SEC_OPEN = 0, LUZ_SEC_WEP, LUZ_SEC_WPA, LUZ_SEC_WPA2,
  LUZ_SEC_WPA3, LUZ_SEC_WPA2_WPA3
} LuzSec;
const char *luz_sec_name(LuzSec sec);       /* "aberta", "WPA2", ... */
int luz_sec_from_name(const char *s, LuzSec *out);

#define LUZ_MAX_NETS 64
typedef struct {
  char ssid[33];
  int signal_dbm;   /* 0 = desconhecido */
  int freq_mhz;
  LuzSec sec;
  int saved;        /* ja esta nas redes salvas */
  int connected;    /* e a rede associada agora */
} LuzNet;

int luz_wifi_signal_bars(int dbm);  /* 0..4 */
int luz_wifi_signal_pct(int dbm);   /* 0..100 */
/* Parser puro da saida de `iw dev wlan0 scan` (testavel sem hardware).
 * Deduplica por SSID mantendo o sinal mais forte e ordena por sinal. */
int luz_wifi_parse_scan(const char *text, LuzNet *out, int max);

/* Varredura assincrona p/ a UI nao travar: start dispara, poll retorna
 * >0 (n redes, resultado em out), 0 (ainda buscando) ou <0 (erro). */
int luz_wifi_scan_start(char *err, size_t errn);
int luz_wifi_scan_poll(LuzNet *out, int max);
/* Versao bloqueante (CLI/testes). */
int luz_wifi_scan(LuzNet *out, int max, char *err, size_t errn);

typedef struct {
  char ssid[33];
  LuzSec sec;
  long last_used;   /* epoch da ultima conexao ok, 0 = nunca */
} LuzSaved;
int luz_wifi_saved_list(LuzSaved *out, int max);
int luz_wifi_is_saved(const char *ssid);
int luz_wifi_forget(const char *ssid);

/* PSK WPA (hex, 64 chars) a partir de SSID+senha; igual wpa_passphrase. */
int luz_wifi_derive_psk(const char *ssid, const char *pass, char out_hex[65]);

typedef enum {
  LUZ_WIFI_OFF = 0, LUZ_WIFI_IDLE, LUZ_WIFI_SCANNING, LUZ_WIFI_CONNECTING,
  LUZ_WIFI_DHCP, LUZ_WIFI_CONNECTED, LUZ_WIFI_FAILED
} LuzWifiState;
typedef struct {
  LuzWifiState state;
  char ssid[33];
  char ip[48];
  char msg[192];
} LuzWifiStatus;

/* pass_or_null: NULL = usar rede salva (ou aberta). sec vem do scan.
 * A rede so e gravada como salva depois de conectar de verdade. */
int luz_wifi_connect_start(const char *ssid, const char *pass_or_null,
                           LuzSec sec, char *err, size_t errn);
/* Reconexao: sobe o wpa_supplicant com todas as redes salvas
 * (prioridade = uso mais recente) e pede DHCP ao associar. */
int luz_wifi_autoconnect_start(char *err, size_t errn);
/* Avanca a maquina de estados; a UI chama a cada quadro/500 ms. */
int luz_wifi_poll(LuzWifiStatus *st);
void luz_wifi_status(LuzWifiStatus *st);
int luz_wifi_connect_wait(int timeout_s, LuzWifiStatus *st);
int luz_wifi_disconnect(void);
int luz_wifi_set_radio(int on, char *err, size_t errn);
int luz_wifi_radio_on(void);  /* 1 ligado, 0 desligado, -1 desconhecido */

/* ---------- brilho real ---------- */
typedef struct {
  int available;    /* existe /sys/class/backlight/<dev> utilizavel */
  char name[64];
  int max_raw;
  int raw;
  int pct;          /* 0..100 */
} LuzBacklight;
int luz_backlight_info(LuzBacklight *out);
/* Escreve de verdade no sysfs e confere lendo de volta. Sem device,
 * retorna LUZ_ERR_NO_BACKLIGHT e a UI mantem o dim por software. */
int luz_backlight_set_pct(int pct, char *err, size_t errn);

/* ---------- loja de temas/wallpapers ---------- */
#define LUZ_MAX_THEMES 64
typedef struct {
  char slug[64];
  char name[64];
  char author[64];
  char desc[160];
  char path[512];       /* tema.json no catalogo */
  char wallpaper[512];  /* PPM no catalogo, "" = gerado pelo tema */
  unsigned bg1, bg2, bg3, accent;
  int dark;
  int installed;        /* ja copiado p/ o estado */
  int current;          /* e o tema vigente */
} LuzThemeEntry;
int luz_catalog_list(LuzThemeEntry *out, int max);
/* Instala (se preciso) e marca como vigente; devolve o caminho do
 * tema.json instalado p/ a UI aplicar sem reiniciar. */
int luz_theme_apply(const char *slug, char *installed_json, size_t n,
                    char *err, size_t errn);
/* Pacote .luztema (arquivo unico): tema.json + wallpaper.ppm + meta.
 * slug NULL = tema vigente. */
int luz_theme_export(const char *slug_or_null, const char *out_path,
                     char *err, size_t errn);
int luz_theme_import(const char *pkg_path, char *slug_out, size_t slug_n,
                     char *err, size_t errn);

/* ---------- backup de configuracoes ---------- */
/* Arquivo unico .luzbackup: settings + temas instalados + wallpapers
 * (+ redes salvas, so o PSK derivado, se include_wifi). Tratar como
 * sensivel quando inclui Wi-Fi: quem tem o arquivo entra nas redes. */
int luz_backup_export(const char *out_path, int include_wifi,
                      char *err, size_t errn);
int luz_backup_import(const char *pkg_path, char *err, size_t errn);

/* ---------- diagnostico em um toque ---------- */
/* Gera relatorio texto (dmesg, rede, inputs, bateria, versao...) pronto
 * p/ o testador enviar. out_path NULL = estado/diagnosticos/<data>.txt.
 * MACs sao mascarados salvo completo=1; senha/PSK nunca entram. */
int luz_diag_generate(const char *out_path_or_null, int completo,
                      char *path_out, size_t path_n,
                      char *err, size_t errn);

#ifdef __cplusplus
}
#endif
#endif /* LUZSYS_H */
