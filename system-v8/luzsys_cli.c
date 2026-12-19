/* luzsys: CLI da camada de sistema do LuzOS 0.8 (frente C).
 * Usada pela UI (via biblioteca), pelos scripts de init e nos testes.
 * Nada aqui promete funcionar no aparelho: Wi-Fi/brilho dependem de
 * drivers ainda nao provados (ver README). --mock simula o Wi-Fi. */
#define _POSIX_C_SOURCE 200809L
#include "luzsys.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(void) {
  printf(
    "luzsys %s - sistema do LuzOS (frente C da v8.0)\n"
    "uso: luzsys [--mock] [--estado DIR] [--catalogo DIR] <comando>\n"
    "  wifi scan                      lista redes (sinal/seguranca)\n"
    "  wifi conectar SSID [SENHA] [--seg aberta|wep|wpa2|wpa3|mista]\n"
    "  wifi autoconectar              reconecta numa rede salva\n"
    "  wifi salvas | esquecer SSID | status | ligar | desligar\n"
    "  brilho [get | set PCT]         brilho real via /sys/class/backlight\n"
    "  temas listar | aplicar SLUG | exportar [SLUG] ARQ.luztema\n"
    "        importar ARQ.luztema [--aplicar]\n"
    "  backup exportar ARQ.luzbackup [--sem-wifi] | importar ARQ\n"
    "  diagnostico [ARQ] [--completo] relatorio p/ enviar ao testador\n"
    "  config get CHAVE | set CHAVE VALOR\n"
    "estado: %s (LUZOS_STATE_DIR)  mock: %s\n",
    LUZOS_VERSION, luz_state_dir(), luz_mock() ? "SIM" : "nao");
}
static int fail(const char *err, int rc) {
  fprintf(stderr, "erro: %s\n", err[0] ? err : luz_err_str(rc));
  return 1;
}
static const char *bars_str(int dbm) {
  static const char *b[] = {"....", "#...", "##..", "###.", "####"};
  return b[luz_wifi_signal_bars(dbm)];
}
static int cmd_wifi(int argc, char **argv) {
  char err[256] = "";
  if (argc < 1) { usage(); return 1; }
  if (!strcmp(argv[0], "scan")) {
    LuzNet nets[LUZ_MAX_NETS];
    int n = luz_wifi_scan(nets, LUZ_MAX_NETS, err, sizeof err);
    if (n < 0) return fail(err, n);
    printf("%-4s %-32s %-9s %s\n", "sinal", "rede", "seguranca", "");
    for (int i = 0; i < n; i++)
      printf("%s %-32s %-9s %4d dBm %s%s\n", bars_str(nets[i].signal_dbm),
             nets[i].ssid, luz_sec_name(nets[i].sec), nets[i].signal_dbm,
             nets[i].connected ? "[conectado] " : "",
             nets[i].saved ? "[salva]" : "");
    if (!n) printf("(nenhuma rede vista)\n");
    return 0;
  }
  if (!strcmp(argv[0], "conectar")) {
    if (argc < 2) { usage(); return 1; }
    const char *ssid = argv[1], *pass = NULL;
    LuzSec sec = LUZ_SEC_WPA2;
    int sec_given = 0;
    for (int i = 2; i < argc; i++) {
      if (!strcmp(argv[i], "--seg") && i + 1 < argc) {
        if (luz_sec_from_name(argv[++i], &sec) < 0) {
          fprintf(stderr, "seguranca desconhecida\n"); return 1;
        }
        sec_given = 1;
      } else pass = argv[i];
    }
    if (!sec_given && !pass) {
      /* tenta descobrir pelo scan/salvas */
      LuzSaved saved[LUZ_MAX_NETS];
      int ns = luz_wifi_saved_list(saved, LUZ_MAX_NETS);
      for (int i = 0; i < ns; i++)
        if (!strcmp(saved[i].ssid, ssid)) sec = saved[i].sec;
    }
    int rc = luz_wifi_connect_start(ssid, pass, sec, err, sizeof err);
    if (rc < 0) return fail(err, rc);
    LuzWifiStatus st;
    rc = luz_wifi_connect_wait(45, &st);
    printf("%s\n", st.msg);
    return rc == LUZ_OK ? 0 : 1;
  }
  if (!strcmp(argv[0], "autoconectar")) {
    int rc = luz_wifi_autoconnect_start(err, sizeof err);
    if (rc < 0) return fail(err, rc);
    LuzWifiStatus st;
    rc = luz_wifi_connect_wait(45, &st);
    printf("%s\n", st.msg);
    return rc == LUZ_OK ? 0 : 1;
  }
  if (!strcmp(argv[0], "salvas")) {
    LuzSaved saved[LUZ_MAX_NETS];
    int n = luz_wifi_saved_list(saved, LUZ_MAX_NETS);
    for (int i = 0; i < n; i++)
      printf("%-32s %-9s ultimo uso: %ld\n", saved[i].ssid,
             luz_sec_name(saved[i].sec), saved[i].last_used);
    if (!n) printf("(nenhuma rede salva)\n");
    return 0;
  }
  if (!strcmp(argv[0], "esquecer") && argc >= 2) {
    int rc = luz_wifi_forget(argv[1]);
    if (rc < 0) { snprintf(err, sizeof err, "rede '%s' nao esta salva", argv[1]); return fail(err, rc); }
    printf("rede %s esquecida\n", argv[1]);
    return 0;
  }
  if (!strcmp(argv[0], "status")) {
    LuzWifiStatus st;
    luz_wifi_poll(&st);
    printf("radio: %s\nestado: %d\nrede: %s\nip: %s\nmensagem: %s\n",
           luz_wifi_radio_on() == 1 ? "ligado" :
           luz_wifi_radio_on() == 0 ? "desligado" : "desconhecido (sem wlan0?)",
           (int)st.state, st.ssid, st.ip, st.msg);
    return 0;
  }
  if (!strcmp(argv[0], "ligar") || !strcmp(argv[0], "desligar")) {
    int rc = luz_wifi_set_radio(!strcmp(argv[0], "ligar"), err, sizeof err);
    if (rc < 0) return fail(err, rc);
    printf("Wi-Fi %s%s\n", argv[0], luz_mock() ? " (mock)" : "");
    return 0;
  }
  usage();
  return 1;
}
static int cmd_brilho(int argc, char **argv) {
  char err[256] = "";
  if (argc >= 2 && !strcmp(argv[0], "set")) {
    int rc = luz_backlight_set_pct(atoi(argv[1]), err, sizeof err);
    if (rc < 0) return fail(err, rc);
    printf("brilho real ajustado para %d%%\n", atoi(argv[1]));
    return 0;
  }
  LuzBacklight bl;
  if (luz_backlight_info(&bl) == LUZ_OK)
    printf("backlight %s: %d%% (raw %d/%d)\n", bl.name, bl.pct, bl.raw,
           bl.max_raw);
  else
    printf("sem /sys/class/backlight: brilho real indisponivel "
           "(UI usa escurecimento simulado). Ajuste salvo: %d%%\n",
           luz_settings_get_int("brilho", 82));
  return 0;
}
static int cmd_temas(int argc, char **argv) {
  char err[256] = "";
  if (argc < 1) { usage(); return 1; }
  if (!strcmp(argv[0], "listar")) {
    LuzThemeEntry list[LUZ_MAX_THEMES];
    int n = luz_catalog_list(list, LUZ_MAX_THEMES);
    for (int i = 0; i < n; i++)
      printf("%-20s %-22s %-14s %s%s %s\n", list[i].slug, list[i].name,
             list[i].author[0] ? list[i].author : "-",
             list[i].wallpaper[0] ? "[wallpaper]" : "[gerado]",
             list[i].installed ? " [instalado]" : "",
             list[i].current ? "[atual]" : "");
    if (!n) printf("(catalogo vazio - LUZOS_CATALOG_DIR?)\n");
    return 0;
  }
  if (!strcmp(argv[0], "aplicar") && argc >= 2) {
    char installed[512];
    int rc = luz_theme_apply(argv[1], installed, sizeof installed, err, sizeof err);
    if (rc < 0) return fail(err, rc);
    printf("tema aplicado: %s\n", installed);
    return 0;
  }
  if (!strcmp(argv[0], "exportar")) {
    const char *slug = NULL, *out = NULL;
    if (argc == 2) out = argv[1];
    else if (argc >= 3) { slug = argv[1]; out = argv[2]; }
    if (!out) { usage(); return 1; }
    int rc = luz_theme_export(slug, out, err, sizeof err);
    if (rc < 0) return fail(err, rc);
    printf("pacote de tema exportado: %s\n", out);
    return 0;
  }
  if (!strcmp(argv[0], "importar") && argc >= 2) {
    char slug[64] = "";
    int rc = luz_theme_import(argv[1], slug, sizeof slug, err, sizeof err);
    if (rc < 0) return fail(err, rc);
    printf("tema importado: %s\n", slug);
    if (argc >= 3 && !strcmp(argv[2], "--aplicar")) {
      char installed[512];
      rc = luz_theme_apply(slug, installed, sizeof installed, err, sizeof err);
      if (rc < 0) return fail(err, rc);
      printf("tema aplicado: %s\n", installed);
    }
    return 0;
  }
  usage();
  return 1;
}
static int cmd_backup(int argc, char **argv) {
  char err[256] = "";
  if (argc >= 2 && !strcmp(argv[0], "exportar")) {
    int include_wifi = 1;
    for (int i = 2; i < argc; i++)
      if (!strcmp(argv[i], "--sem-wifi")) include_wifi = 0;
    int rc = luz_backup_export(argv[1], include_wifi, err, sizeof err);
    if (rc < 0) return fail(err, rc);
    printf("backup exportado: %s%s\n", argv[1],
           include_wifi ? " (inclui redes salvas: tratar como segredo)" :
                          " (sem Wi-Fi)");
    return 0;
  }
  if (argc >= 2 && !strcmp(argv[0], "importar")) {
    int rc = luz_backup_import(argv[1], err, sizeof err);
    if (rc < 0) return fail(err, rc);
    printf("%s\n", err);
    return 0;
  }
  usage();
  return 1;
}
int main(int argc, char **argv) {
  int i = 1;
  while (i < argc) {
    if (!strcmp(argv[i], "--mock")) { setenv("LUZOS_MOCK", "1", 1); i++; }
    else if (!strcmp(argv[i], "--estado") && i + 1 < argc) {
      setenv("LUZOS_STATE_DIR", argv[i + 1], 1); i += 2;
    } else if (!strcmp(argv[i], "--catalogo") && i + 1 < argc) {
      setenv("LUZOS_CATALOG_DIR", argv[i + 1], 1); i += 2;
    } else break;
  }
  if (i >= argc || !strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
    usage();
    return i >= argc ? 1 : 0;
  }
  luz_init();
  const char *cmd = argv[i];
  int rest = argc - i - 1;
  char **args = argv + i + 1;
  if (!strcmp(cmd, "wifi")) return cmd_wifi(rest, args);
  if (!strcmp(cmd, "brilho")) return cmd_brilho(rest, args);
  if (!strcmp(cmd, "temas")) return cmd_temas(rest, args);
  if (!strcmp(cmd, "backup")) return cmd_backup(rest, args);
  if (!strcmp(cmd, "diagnostico")) {
    char err[256] = "", path[512] = "";
    const char *out = NULL; int completo = 0;
    for (int j = 0; j < rest; j++) {
      if (!strcmp(args[j], "--completo")) completo = 1;
      else out = args[j];
    }
    int rc = luz_diag_generate(out, completo, path, sizeof path, err, sizeof err);
    if (rc < 0) return fail(err, rc);
    printf("relatorio gerado: %s\n", path);
    return 0;
  }
  if (!strcmp(cmd, "config") && rest >= 2 && !strcmp(args[0], "get")) {
    char v[256];
    if (luz_settings_get(args[1], v, sizeof v, NULL) < 0) {
      printf("(sem valor)\n"); return 1;
    }
    printf("%s\n", v);
    return 0;
  }
  if (!strcmp(cmd, "config") && rest >= 3 && !strcmp(args[0], "set")) {
    int rc = luz_settings_set(args[1], args[2]);
    if (rc < 0) { char e[128] = ""; return fail(e, rc); }
    printf("%s=%s\n", args[1], args[2]);
    return 0;
  }
  usage();
  return 1;
}
