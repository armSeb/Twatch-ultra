/*
 * ota_gh.c — mise à jour depuis la dernière release GitHub (voir ota_gh.h).
 *
 * Une tâche à pile en PSRAM fait le réseau (TLS avec le paquet de racines
 * d'ESP-IDF, déjà utilisé par la radio) ; l'écriture flash passe par
 * ota_img_* (tâche flash interne de ota.c). La RAM interne ne sert qu'aux
 * tampons du client HTTP et à TLS, le temps de la connexion.
 */
#include "ota_gh.h"
#include "ota.h"
#include "wifi_mgr.h"
#include "power.h"
#include "app_events.h"
#include "i18n.h"
#include "task_psram.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_log.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_attr.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"

static const char *TAG = "ota_gh";

#define GH_API    "https://api.github.com/repos/armSeb/Twatch-ultra/releases/latest"
#define GH_ASSET  "/twatch-ultra-app.bin"
#define JSON_MAX  (64 * 1024)          /* réponse de l'API (notes de version comprises) */
#define URL_MAX   1024
#define CHUNK     4096

enum { JOB_CHECK, JOB_INSTALL };

static volatile bool s_busy, s_quit;
static int s_job;
static char s_latest[32];
static const char *s_err = "";
static char *s_url;                    /* PSRAM : lien du binaire de la release */

static void post(int32_t code) { app_post_simple(EV_OTA, code); }

/* « v0.11.2 » ou « 0.11.2 » -> 0x000B02 ; -1 si illisible */
static long ver_num(const char *v)
{
    unsigned a, b, c;
    if (*v == 'v' || *v == 'V') v++;
    if (sscanf(v, "%u.%u.%u", &a, &b, &c) != 3 || a > 255 || b > 255 || c > 255) return -1;
    return (long)(a << 16 | b << 8 | c);
}

/* valeur de "clé":"…" (première occurrence après p) ; les guillemets des
 * textes libres (notes de version) sont échappés, donc pas de faux positif */
static const char *json_str(const char *p, const char *key, char *out, size_t cap)
{
    char k[32];
    snprintf(k, sizeof k, "\"%s\":\"", key);
    const char *s = strstr(p, k);
    if (!s) return NULL;
    s += strlen(k);
    const char *e = strchr(s, '"');
    if (!e || (size_t)(e - s) >= cap) return NULL;
    memcpy(out, s, e - s);
    out[e - s] = 0;
    return e;
}

static esp_http_client_handle_t open_url(const char *url, int64_t *len)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 15000,
        .buffer_size = 2048,
        .buffer_size_tx = 2048,            /* le lien signé de la redirection est long */
        .user_agent = "twatch-ultra",
        .keep_alive_enable = false,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return NULL;
    esp_http_client_set_header(c, "Accept", strstr(url, "api.github.com") ? "application/vnd.github+json"
                                                                        : "application/octet-stream");
    for (int hop = 0; hop < 5 && !s_quit; hop++) {
        if (esp_http_client_open(c, 0) != ESP_OK) break;
        int64_t n = esp_http_client_fetch_headers(c);
        int st = esp_http_client_get_status_code(c);
        if (st >= 300 && st < 400 && esp_http_client_set_redirection(c) == ESP_OK) {
            esp_http_client_close(c);
            continue;
        }
        if (st != 200) { ESP_LOGW(TAG, "HTTP %d", st); break; }
        *len = n;
        return c;
    }
    esp_http_client_cleanup(c);
    return NULL;
}

/* remplit buf jusqu'à cap octets (ou la fin) ; -1 si erreur */
static int read_full(esp_http_client_handle_t c, char *buf, int cap)
{
    int n = 0;
    while (n < cap && !s_quit) {
        int r = esp_http_client_read(c, buf + n, cap - n);
        if (r < 0) return -1;
        if (r == 0) break;
        n += r;
    }
    return n;
}

static void wifi_cb(bool fail, const char *msg, const char *detail)
{
    if (fail) s_err = msg ? msg : N_("Connexion Wi-Fi impossible");
}

static int do_check(void)
{
    char *js = heap_caps_malloc(JSON_MAX + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!js) return OTA_EV_ERR_GH;
    int64_t len = 0;
    int n = -1;
    esp_http_client_handle_t c = open_url(GH_API, &len);
    if (c) {
        n = read_full(c, js, JSON_MAX);
        esp_http_client_close(c);
        esp_http_client_cleanup(c);
    }
    int code = OTA_EV_ERR_GH;
    s_err = N_("GitHub injoignable");
    if (n > 0) {
        js[n] = 0;
        char tag[32];
        if (!json_str(js, "tag_name", tag, sizeof tag) || ver_num(tag) < 0) {
            s_err = N_("Aucune release lisible");
        } else {
            /* lien du binaire d'application parmi les pièces jointes */
            const char *p = js;
            s_url[0] = 0;
            while ((p = json_str(p, "browser_download_url", s_url, URL_MAX))) {
                size_t l = strlen(s_url), k = strlen(GH_ASSET);
                if (l > k && !strcmp(s_url + l - k, GH_ASSET)) break;
                s_url[0] = 0;
            }
            strlcpy(s_latest, tag[0] == 'v' || tag[0] == 'V' ? tag + 1 : tag, sizeof s_latest);
            if (!s_url[0]) {
                s_err = N_("Release sans fichier twatch-ultra-app.bin");
            } else {
                s_err = "";
                code = ver_num(tag) > ver_num(esp_app_get_description()->version) ? OTA_EV_GH_NEW
                                                                                  : OTA_EV_GH_UPTODATE;
                ESP_LOGI(TAG, "dernière release %s (installée %s)", s_latest, esp_app_get_description()->version);
            }
        }
    }
    free(js);
    return code;
}

static int do_install(void)
{
    static EXT_RAM_BSS_ATTR char buf[CHUNK];
    int64_t len = 0;
    s_err = N_("Téléchargement impossible");
    esp_http_client_handle_t c = open_url(s_url, &len);
    if (!c) return OTA_EV_ERR_GH;
    int code = len > 0 ? ota_img_begin((size_t)len) : OTA_EV_ERR_SIZE;
    if (!code) {
        post(OTA_EV_GH_DL);
        int64_t left = len;
        while (left > 0 && !code) {
            int n = read_full(c, buf, left < CHUNK ? (int)left : CHUNK);
            if (s_quit || n <= 0) code = OTA_EV_ERR_NET;
            else { code = ota_img_write(buf, (size_t)n); left -= n; }
        }
        if (!code) code = ota_img_end();
        else ota_img_abort();
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    if (!code) s_err = "";
    return code ? code : OTA_EV_DONE;
}

static void gh_task(void *arg)
{
    power_hold_active(true);           /* CPU à pleine vitesse : TLS et débit */
    int code;
    if (!wifi_wait_up(&s_quit, wifi_cb)) code = OTA_EV_ERR_WIFI;
    else code = s_job == JOB_CHECK ? do_check() : do_install();
    power_hold_active(false);
    if (!s_quit) post(code);
    post(OTA_EV_GH_END);
    task_psram_exit();
}

static const char *start(int job)
{
    if (s_busy) return NULL;
    if (ota_active() || ota_web_receiving()) return N_("Une mise à jour est déjà en cours");
    if (job == JOB_INSTALL && !power_vbus() && power_percent() < 15)
        return N_("Batterie trop faible (15 % mini) : brancher l'USB");
    if (!s_url) s_url = heap_caps_calloc(1, URL_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_url) return N_("Mémoire insuffisante");
    if (job == JOB_INSTALL && !s_url[0]) return N_("Chercher d'abord la mise à jour");
    if (wifi_acquire(WIFI_HOLD_OTA, WIFI_ACQ_PAUSE_BLE | WIFI_ACQ_PERF) != ESP_OK)
        return N_("Wi-Fi indisponible (mémoire ?)");
    s_job = job;
    s_quit = false;
    s_err = "";
    s_busy = true;
    if (task_psram(gh_task, "ota_gh", 8192, NULL, 5, NULL, tskNO_AFFINITY) != pdPASS) {
        s_busy = false;
        wifi_release(WIFI_HOLD_OTA);
        return N_("Mémoire insuffisante");
    }
    return NULL;
}

const char *ota_gh_check(void) { return start(JOB_CHECK); }
const char *ota_gh_install(void) { return start(JOB_INSTALL); }
void ota_gh_cancel(void) { if (s_busy) s_quit = true; }
bool ota_gh_busy(void) { return s_busy; }
const char *ota_gh_latest(void) { return s_latest; }
const char *ota_gh_error(void) { return s_err; }

void ota_gh_end(void)
{
    s_busy = false;
    wifi_release(WIFI_HOLD_OTA);
}
