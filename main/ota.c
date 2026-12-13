#include "i18n.h"
#include "task_psram.h"
#include "meshcore/mc_port.h"
#include "esp_attr.h"
#include "ota.h"
#include "sdcard.h"
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "nvs.h"
#include "esp_system.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "spi_flash_mmap.h"
#include "esp_app_format.h"
#include "esp_image_format.h"
#include "esp_app_desc.h"
#include "esp_wifi.h"
#include "wifi_mgr.h"
#include "freertos/semphr.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "lwip/sockets.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "app_events.h"
#include "ble.h"
#include "power.h"
#include "net.h"
#include "webrx_cfg.h"

static const char *TAG = "ota";

#define OTA_SSID          "twatch-ultra-OTA"
#define VALIDATE_AFTER_US (30LL * 1000000)
#define IDLE_TIMEOUT_US   (5LL * 60 * 1000000)
#define MIN_BATT_PCT      15

static bool s_pending_verify;
static bool s_rolled_back;
static bool s_active;
static bool s_ble_stopped;     /* Bluetooth arrêté par nous : l'abandon redémarre */
static char s_pass[9];
static char s_new_ver[32];
static volatile bool s_installed;   /* image activée : redémarrage imminent */
static httpd_handle_t s_httpd;
static volatile int64_t s_last_activity_us;
static esp_timer_handle_t s_idle_timer;

/* ------------------------------------------------------------------ */
/* Validation de l'image au démarrage (retour arrière automatique)      */
/* ------------------------------------------------------------------ */
void ota_boot_check(void)
{
    const esp_partition_t *run = esp_ota_get_running_partition();
    esp_ota_img_states_t st;
    if (run && esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
        s_pending_verify = true;
        ESP_LOGW(TAG, "nouveau firmware en essai (%s) : validé après 30 s sans plantage", run->label);
    }
    const esp_partition_t *bad = esp_ota_get_last_invalid_partition();
    if (bad) {
        s_rolled_back = true;
        ESP_LOGW(TAG, "le firmware de %s avait échoué : retour à %s", bad->label, run ? run->label : "?");
    }
    ESP_LOGI(TAG, "démarré sur %s, version %s", run ? run->label : "?", esp_app_get_description()->version);
}

void ota_tick(void)
{
    if (s_pending_verify && esp_timer_get_time() > VALIDATE_AFTER_US) {
        if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
            ESP_LOGI(TAG, "firmware validé");
        }
        s_pending_verify = false;
    }
}

bool ota_rolled_back(void) { return s_rolled_back; }

/* ------------------------------------------------------------------ */
/* Retour à la version précédente (l'autre emplacement OTA)             */
/* ------------------------------------------------------------------ */
static const esp_partition_t *other_slot(void)
{
    const esp_partition_t *run = esp_ota_get_running_partition();
    const esp_partition_t *o = esp_ota_get_next_update_partition(NULL);
    return (o && run && o->address != run->address) ? o : NULL;
}

/* Version de l'autre emplacement si c'est un firmware T-Watch Ultra qui n'a pas
 * été marqué invalide ; NULL sinon (vide, effacé, transfert interrompu…). */
const char *ota_other_version(void)
{
    static char ver[32];
    const esp_partition_t *o = other_slot();
    if (!o) return NULL;
    esp_app_desc_t d;
    if (esp_ota_get_partition_description(o, &d) != ESP_OK) return NULL;
    if (strncmp(d.project_name, esp_app_get_description()->project_name, sizeof(d.project_name))) return NULL;
    esp_ota_img_states_t st;
    if (esp_ota_get_state_partition(o, &st) == ESP_OK &&
        (st == ESP_OTA_IMG_INVALID || st == ESP_OTA_IMG_ABORTED)) return NULL;
    strlcpy(ver, d.version, sizeof(ver));
    return ver;
}

/* Vérifie l'image complète (somme + SHA-256), l'active et redémarre.
 * Ne revient qu'en cas d'échec (message à afficher). */
const char *ota_boot_other(void)
{
    const esp_partition_t *o = other_slot();
    if (!o || !ota_other_version()) return N_("Aucune version précédente utilisable");
    const esp_partition_pos_t pos = { .offset = o->address, .size = o->size };
    esp_image_metadata_t md;
    if (esp_image_verify(ESP_IMAGE_VERIFY, &pos, &md) != ESP_OK) return N_("Version précédente abîmée");
    if (esp_ota_set_boot_partition(o) != ESP_OK) return N_("Impossible d'activer la version précédente");
    ESP_LOGI(TAG, "retour à la version précédente (%s)", o->label);
    ota_reboot_now();
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Page web (en flash)                                                  */
/* ------------------------------------------------------------------ */
/* Page bilingue : français si le navigateur est en français, anglais sinon
 * (bouton FR/EN). Le serveur ne renvoie que des codes d'erreur courts,
 * traduits ici. */
static const char PAGE_HEAD[] =
    "<!doctype html><html><head><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>T-Watch</title><style>"
    "body{font:16px -apple-system,system-ui,sans-serif;background:#111;color:#eee;margin:0;padding:24px;max-width:480px}"
    "h1{font-size:22px;margin:0 0 4px}p{color:#9aa}input{margin:16px 0;color:#eee}"
    "button{font-size:17px;padding:12px 20px;border:0;border-radius:10px;background:#3b82f6;color:#fff;width:100%}"
    "button:disabled{background:#334}progress{width:100%;height:14px;margin-top:16px}"
    "#m{margin-top:12px;min-height:1.4em}.ok{color:#4ade80}.ko{color:#f87171}"
    "#l{float:right;background:none;border:1px solid #445;color:#9aa;width:auto;padding:4px 10px;font-size:13px}"
    "</style></head><body><button id=l onclick=sw()></button><h1 id=t></h1><p><span id=v></span> <b>";
static const char PAGE_TAIL[] =
    "</b></p><p id=h></p>"
    "<input type=file id=f accept='.bin,application/octet-stream'>"
    "<button id=b onclick=go()></button><progress id=p max=100 value=0 hidden></progress>"
    "<div id=m></div><p><a id=w href=/webrx style='color:#9aa'></a></p><script>"
    "var T={fr:{w:'Réglages WebRX →',t:'T-Watch Ultra · mise à jour',v:'Version installée :',"
    "h:'Choisir le fichier <b>twatch-ultra-app.bin</b>. L’ancien firmware reste en place jusqu’à la fin : une coupure ne casse rien.',"
    "b:'Envoyer',nf:'Choisis d’abord le fichier.',s:'Envoi…',ok:'Terminé : la montre redémarre ',"
    "ko:'Échec : ',lost:'Connexion perdue.',"
    "no_slot:'pas d’emplacement de mise à jour (flash USB nécessaire)',bad_size:'taille de fichier invalide',"
    "net:'transfert interrompu, réessayer',not_esp32:'ce fichier n’est pas un firmware ESP32',"
    "not_twatch:'ce n’est pas un firmware T-Watch Ultra',flash_prep:'impossible de préparer la flash',"
    "flash_write:'erreur d’écriture flash',corrupt:'image corrompue',rejected:'image refusée',"
    "activate:'impossible d’activer la nouvelle image',battery:'batterie trop faible (15 % mini) : brancher l’USB',busy:'une mise à jour est déjà en cours'},"
    "en:{w:'WebRX settings →',t:'T-Watch Ultra · update',v:'Installed version:',"
    "h:'Choose the <b>twatch-ultra-app.bin</b> file. The current firmware stays in place until the end: an interruption breaks nothing.',"
    "b:'Send',nf:'Choose the file first.',s:'Sending…',ok:'Done: the watch is restarting ',"
    "ko:'Failed: ',lost:'Connection lost.',"
    "no_slot:'no update slot (USB flash required)',bad_size:'invalid file size',"
    "net:'transfer interrupted, try again',not_esp32:'this file is not an ESP32 firmware',"
    "not_twatch:'this is not a T-Watch Ultra firmware',flash_prep:'could not prepare the flash',"
    "flash_write:'flash write error',corrupt:'corrupted image',rejected:'image rejected',"
    "activate:'could not activate the new image',battery:'battery too low (15 % min): plug in USB',busy:'an update is already running'}};"
    "var L=(navigator.language||'en').slice(0,2)=='fr'?'fr':'en';"
    "function $(i){return document.getElementById(i);}"
    "function tr(k){return T[L][k]||k;}"
    "function draw(){document.documentElement.lang=L;['t','v','b','w'].forEach(function(k){$(k).textContent=tr(k);});"
    "$('h').innerHTML=tr('h');$('l').textContent=L=='fr'?'English':'Français';}"
    "function sw(){L=L=='fr'?'en':'fr';draw();}rows();"
    "function go(){var f=$('f').files[0],m=$('m'),p=$('p'),b=$('b');"
    "if(!f){m.textContent=tr('nf');return;}"
    "b.disabled=true;p.hidden=false;m.className='';m.textContent=tr('s');"
    "var x=new XMLHttpRequest();x.open('POST','/update');x.setRequestHeader('X-TW','1');"
    "x.upload.onprogress=function(e){if(e.lengthComputable)p.value=e.loaded*100/e.total;};"
    "x.onload=function(){if(x.status==200){p.value=100;m.className='ok';"
    "m.textContent=tr('ok')+'('+x.responseText+').';}"
    "else{m.className='ko';m.textContent=tr('ko')+tr(x.responseText);b.disabled=false;}};"
    "x.onerror=function(){m.className='ko';m.textContent=tr('lost');b.disabled=false;};"
    "x.send(f);}draw();</script></body></html>";

/* Réponse d'un bloc avec Content-Length et « Connection: close » : Safari iOS
 * garde sinon plusieurs connexions ouvertes et sature le serveur. */
static esp_err_t page_get(httpd_req_t *r)
{
    EXT_RAM_BSS_ATTR static char page[sizeof(PAGE_HEAD) + sizeof(PAGE_TAIL) + 40];
    s_last_activity_us = esp_timer_get_time();
    int n = snprintf(page, sizeof(page), "%s%s%s", PAGE_HEAD, esp_app_get_description()->version, PAGE_TAIL);
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    httpd_resp_set_hdr(r, "Connection", "close");
    return httpd_resp_send(r, page, n);
}

/* Sondes « y a-t-il Internet ? » d'iOS / Android : on répond « oui », sinon le
 * téléphone traite le réseau comme un portail captif ou le boude. */
static esp_err_t probe_apple(httpd_req_t *r)
{
    httpd_resp_set_type(r, "text/html");
    httpd_resp_set_hdr(r, "Connection", "close");
    return httpd_resp_sendstr(r, "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>");
}

static esp_err_t probe_204(httpd_req_t *r)
{
    httpd_resp_set_status(r, "204 No Content");
    httpd_resp_set_hdr(r, "Connection", "close");
    return httpd_resp_send(r, NULL, 0);
}

static esp_err_t not_found(httpd_req_t *r)
{
    httpd_resp_set_status(r, "404 Not Found");
    httpd_resp_set_hdr(r, "Connection", "close");
    return httpd_resp_send(r, NULL, 0);
}

/* ------------------------------------------------------------------ */
/* Mini serveur DNS : toute question de type A → 192.168.4.1.           */
/* Le téléphone résout ainsi captive.apple.com vers la montre, voit la   */
/* réponse « Success » et considère le réseau comme normal.             */
/* ------------------------------------------------------------------ */
static TaskHandle_t s_dns_task;

static void dns_task(void *arg)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) { s_dns_task = NULL; task_psram_exit(); return; }
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(53), .sin_addr.s_addr = htonl(INADDR_ANY) };
    struct timeval tv = { .tv_sec = 1 };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    if (bind(sock, (struct sockaddr *)&a, sizeof(a)) < 0) { close(sock); s_dns_task = NULL; task_psram_exit(); return; }
    static uint8_t b[512];
    while (s_active) {
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        int n = recvfrom(sock, b, sizeof(b), 0, (struct sockaddr *)&from, &fl);
        if (n < 12 || (b[2] & 0x80) || b[4] != 0 || b[5] != 1) continue;   /* une seule question */
        int q = 12;
        while (q < n && b[q] != 0) q += b[q] + 1;                          /* nom de domaine */
        q += 5;                                                              /* 0 final + type + classe */
        if (q > n || q + 16 > (int)sizeof(b)) continue;
        bool is_a = b[q - 4] == 0 && b[q - 3] == 1;
        b[2] = 0x81; b[3] = 0x80;                                            /* réponse, sans erreur */
        b[6] = 0; b[7] = is_a ? 1 : 0;                                       /* nb de réponses */
        b[8] = b[9] = b[10] = b[11] = 0;
        int len = q;
        if (is_a) {
            static const uint8_t ans[] = { 0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 192, 168, 4, 1 };
            memcpy(b + q, ans, sizeof(ans));
            len += sizeof(ans);
        }
        sendto(sock, b, len, 0, (struct sockaddr *)&from, fl);
    }
    close(sock);
    s_dns_task = NULL;
    task_psram_exit();
}

/* ------------------------------------------------------------------ */
/* Écritures en flash depuis une tâche dont la pile peut être en PSRAM  */
/* ------------------------------------------------------------------ */
/* Le cache est coupé pendant une écriture en flash : une pile en PSRAM
 * devient alors illisible (voir task_psram.h). Le serveur web de la montre
 * a sa pile en PSRAM : ses écritures (image OTA, réglages en NVS) passent
 * par une petite tâche à pile interne, créée à la demande et terminée après
 * 15 s sans travail. */
typedef esp_err_t (*fl_fn_t)(void *arg);
static SemaphoreHandle_t s_fl_mx, s_fl_go, s_fl_done;
static TaskHandle_t s_fl_task;
static fl_fn_t s_fl_fn;
static void *s_fl_arg;
static esp_err_t s_fl_ret;
static portMUX_TYPE s_fl_init_mux = portMUX_INITIALIZER_UNLOCKED;

static void fl_task(void *a)
{
    for (;;) {
        if (xSemaphoreTake(s_fl_go, pdMS_TO_TICKS(15000)) == pdTRUE) {
            s_fl_ret = s_fl_fn(s_fl_arg);
            xSemaphoreGive(s_fl_done);
            continue;
        }
        /* inactive : on s'arrête, sauf si un appel est en train d'arriver */
        if (xSemaphoreTake(s_fl_mx, 0) != pdTRUE) continue;
        s_fl_task = NULL;
        xSemaphoreGive(s_fl_mx);
        vTaskDelete(NULL);
    }
}

static esp_err_t fl_call(fl_fn_t fn, void *arg)
{
    if (!s_fl_mx) {
        SemaphoreHandle_t mx = xSemaphoreCreateMutex(), go = xSemaphoreCreateBinary(), dn = xSemaphoreCreateBinary();
        if (!mx || !go || !dn) {
            if (mx) vSemaphoreDelete(mx);
            if (go) vSemaphoreDelete(go);
            if (dn) vSemaphoreDelete(dn);
            return ESP_ERR_NO_MEM;
        }
        bool mine = false;
        portENTER_CRITICAL(&s_fl_init_mux);
        if (!s_fl_mx) { s_fl_go = go; s_fl_done = dn; s_fl_mx = mx; mine = true; }
        portEXIT_CRITICAL(&s_fl_init_mux);
        if (!mine) { vSemaphoreDelete(mx); vSemaphoreDelete(go); vSemaphoreDelete(dn); }
    }
    xSemaphoreTake(s_fl_mx, portMAX_DELAY);
    if (!s_fl_task && xTaskCreatePinnedToCore(fl_task, "flashw", 4096, NULL, 5, &s_fl_task, tskNO_AFFINITY) != pdPASS) {
        s_fl_task = NULL;
        xSemaphoreGive(s_fl_mx);
        return ESP_ERR_NO_MEM;
    }
    s_fl_fn = fn;
    s_fl_arg = arg;
    xSemaphoreGive(s_fl_go);
    xSemaphoreTake(s_fl_done, portMAX_DELAY);
    esp_err_t r = s_fl_ret;
    xSemaphoreGive(s_fl_mx);
    return r;
}

typedef struct {
    const esp_partition_t *dst;
    size_t size;
    esp_ota_handle_t h;
    const void *buf;
    size_t len;
    size_t wrote, erased;               /* octets écrits / effacés depuis le début de l'emplacement */
} fl_ota_t;

/* Effacement au fil de l'eau, par blocs de 64 Ko juste avant d'écrire.
 * Tout effacer d'un coup (~3,5 Mo, 10-20 s cache coupé presque en continu)
 * privait le Wi-Fi de processeur assez longtemps pour que le téléphone
 * quitte le point d'accès avant le premier octet écrit. Un bloc coupe le
 * cache ~150 ms, puis TCP reprend ; 4 Ko à la fois (ancienne méthode)
 * faisait 860 pauses au lieu de 55. */
#define OTA_ERASE_BLK (64 * 1024)
static esp_err_t fl_ota_begin(void *a)
{
    fl_ota_t *o = a;
    o->wrote = 0;
    o->erased = SPI_FLASH_SEC_SIZE;     /* esp_ota_begin efface le premier secteur, et lui seul */
    return esp_ota_begin(o->dst, 1, &o->h);
}
static esp_err_t fl_ota_write(void *a)
{
    fl_ota_t *o = a;
    size_t need = o->wrote + o->len;
    size_t end = (o->size + SPI_FLASH_SEC_SIZE - 1) & ~(size_t)(SPI_FLASH_SEC_SIZE - 1);
    while (o->erased < need && o->erased < end) {
        size_t to = (o->erased / OTA_ERASE_BLK + 1) * OTA_ERASE_BLK;   /* bloc aligné suivant */
        if (to > end) to = end;
        esp_err_t e = esp_partition_erase_range(o->dst, o->erased, to - o->erased);
        if (e != ESP_OK) return e;
        o->erased = to;
    }
    if (need > end) return ESP_ERR_INVALID_SIZE;
    esp_err_t e = esp_ota_write(o->h, o->buf, o->len);
    if (e == ESP_OK) o->wrote = need;
    return e;
}
static esp_err_t fl_ota_end(void *a) { fl_ota_t *o = a; return esp_ota_end(o->h); }
static esp_err_t fl_ota_abort(void *a) { fl_ota_t *o = a; return esp_ota_abort(o->h); }
static esp_err_t fl_ota_boot(void *a) { fl_ota_t *o = a; return esp_ota_set_boot_partition(o->dst); }
static esp_err_t fl_ota_slot(void *a) { fl_ota_t *o = a; o->dst = esp_ota_get_next_update_partition(NULL); return ESP_OK; }
/* lectures NVS des pages réseaux (tâche httpd du serveur web : pile en PSRAM) */
static esp_err_t fl_wrx_load(void *a) { wrx_cfg_load(a); return ESP_OK; }
static esp_err_t fl_rad_load(void *a) { rad_cfg_load(a); return ESP_OK; }

/* ------------------------------------------------------------------ */
/* Réception d'une image (point d'accès ou serveur web)                 */
/* ------------------------------------------------------------------ */
/* transfert en cours / activation de l'image */
static volatile bool s_receiving, s_finishing, s_web_rx, s_rx_abort;
static portMUX_TYPE s_rx_mux = portMUX_INITIALIZER_UNLOCKED;

static void post_ev(int32_t code)
{
    app_post_simple(EV_OTA, code);
}

static esp_err_t reply_err(httpd_req_t *r, const char *status, const char *msg)
{
    httpd_resp_set_status(r, status);
    httpd_resp_set_type(r, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(r, "Connection", "close");
    return httpd_resp_sendstr(r, msg);
}

static esp_err_t fail(httpd_req_t *r, fl_ota_t *o, int32_t code, const char *msg)
{
    if (o && o->h) { fl_call(fl_ota_abort, o); o->h = 0; }
    ESP_LOGW(TAG, "échec : %s", msg);
    post_ev(code);
    s_web_rx = false;
    s_receiving = false;
    return reply_err(r, "400 Bad Request", msg);
}

bool ota_web_receiving(void) { return s_web_rx; }

/* En-tête ESP32 + descripteur d'application du premier bloc : bien un
 * firmware T-Watch Ultra ? NULL si oui (version retenue dans s_new_ver),
 * sinon la cause. */
static const char *image_check(const char *buf, size_t n)
{
    const size_t off = sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t);
    const esp_image_header_t *ih = (const esp_image_header_t *)buf;
    if (n < off + sizeof(esp_app_desc_t) || ih->magic != ESP_IMAGE_HEADER_MAGIC ||
        ih->chip_id != ESP_CHIP_ID_ESP32S3) {
        return "not_esp32";
    }
    const esp_app_desc_t *d = (const esp_app_desc_t *)(buf + off);
    if (d->magic_word != ESP_APP_DESC_MAGIC_WORD ||
        strncmp(d->project_name, esp_app_get_description()->project_name, sizeof(d->project_name))) {
        return "not_twatch";
    }
    memcpy(s_new_ver, d->version, sizeof(s_new_ver) - 1);
    s_new_ver[sizeof(s_new_ver) - 1] = 0;
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Image téléchargée par la montre (GitHub, ota_gh.c)                   */
/* ------------------------------------------------------------------ */
/* Mêmes étapes et mêmes vérifications que la réception par le point
 * d'accès ou le serveur web, et le même verrou : une seule image à la fois. */
static fl_ota_t s_img;
static size_t s_img_done;
static int s_img_pct;

int ota_img_begin(size_t total)
{
    bool busy;
    portENTER_CRITICAL(&s_rx_mux);
    busy = s_receiving || s_finishing || s_active;
    if (!busy) { s_receiving = true; s_rx_abort = false; }
    portEXIT_CRITICAL(&s_rx_mux);
    if (busy) return OTA_EV_ERR_BUSY;
    if (!power_vbus() && power_percent() < MIN_BATT_PCT) { s_receiving = false; return OTA_EV_ERR_BATT; }
    memset(&s_img, 0, sizeof s_img);
    if (fl_call(fl_ota_slot, &s_img) != ESP_OK || !s_img.dst) { s_receiving = false; return OTA_EV_ERR_WRITE; }
    if (total <= sizeof(esp_image_header_t) || total > s_img.dst->size) { s_receiving = false; return OTA_EV_ERR_SIZE; }
    s_img.size = total;
    s_img_done = 0;
    s_img_pct = -1;
    s_new_ver[0] = 0;
    ESP_LOGI(TAG, "téléchargement de %u octets vers %s", (unsigned)total, s_img.dst->label);
    return 0;
}

int ota_img_write(const void *buf, size_t n)
{
    if (!s_receiving || s_img_done + n > s_img.size) return OTA_EV_ERR_SIZE;
    if (!s_img_done) {
        if (image_check(buf, n)) return OTA_EV_ERR_IMAGE;
        if (fl_call(fl_ota_begin, &s_img) != ESP_OK) { s_img.h = 0; return OTA_EV_ERR_WRITE; }
    }
    s_img.buf = buf;
    s_img.len = n;
    if (fl_call(fl_ota_write, &s_img) != ESP_OK) return OTA_EV_ERR_WRITE;
    s_img_done += n;
    int pct = (int)((uint64_t)s_img_done * 100 / s_img.size);
    if (pct != s_img_pct) { s_img_pct = pct; post_ev(pct); }
    return 0;
}

void ota_img_abort(void)
{
    if (s_img.h) { fl_call(fl_ota_abort, &s_img); s_img.h = 0; }
    s_receiving = false;
}

int ota_img_end(void)
{
    if (!s_receiving || s_img_done != s_img.size || !s_img.h) { ota_img_abort(); return OTA_EV_ERR_NET; }
    portENTER_CRITICAL(&s_rx_mux);
    s_finishing = true;
    s_receiving = false;
    portEXIT_CRITICAL(&s_rx_mux);
    esp_err_t e = fl_call(fl_ota_end, &s_img);   /* SHA-256 de l'image complète */
    s_img.h = 0;
    if (e == ESP_OK) e = fl_call(fl_ota_boot, &s_img);
    if (e != ESP_OK) {
        s_finishing = false;
        return e == ESP_ERR_OTA_VALIDATE_FAILED ? OTA_EV_ERR_IMAGE : OTA_EV_ERR_WRITE;
    }
    ESP_LOGI(TAG, "image %s installée sur %s", s_new_ver, s_img.dst->label);
    s_installed = true;
    return 0;
}

void ota_http_abort(void) { s_rx_abort = true; }

/* Réception en flux : 4 Ko à la fois, écrits dans l'emplacement libre.
 * Vérifications : en-tête ESP32 et nom de projet dès le premier bloc, taille
 * bornée par l'emplacement, puis somme et SHA-256 de l'image complète
 * (esp_ota_end) avant de l'activer. L'image courante n'est jamais touchée. */
esp_err_t ota_http_update(httpd_req_t *r, bool web)
{
    EXT_RAM_BSS_ATTR static char buf[4096];   /* PSRAM : esp_ota_write recopie par blocs */
    static fl_ota_t o;
    s_last_activity_us = esp_timer_get_time();
    bool busy;
    portENTER_CRITICAL(&s_rx_mux);
    busy = s_receiving || s_finishing;
    if (!busy) { s_receiving = true; s_web_rx = web; s_rx_abort = false; }
    portEXIT_CRITICAL(&s_rx_mux);
    if (busy) return reply_err(r, "409 Conflict", "busy");
    memset(&o, 0, sizeof o);
    if (fl_call(fl_ota_slot, &o) != ESP_OK) o.dst = NULL;
    if (web && !power_vbus() && power_percent() < MIN_BATT_PCT) {
        s_receiving = s_web_rx = false;
        return reply_err(r, "400 Bad Request", "battery");
    }
    if (!o.dst) return fail(r, NULL, OTA_EV_ERR_WRITE, "no_slot");
    if (r->content_len <= sizeof(esp_image_header_t) || r->content_len > o.dst->size) {
        return fail(r, NULL, OTA_EV_ERR_SIZE, "bad_size");
    }
    ESP_LOGI(TAG, "réception de %u octets vers %s (%s)", (unsigned)r->content_len, o.dst->label,
             web ? "serveur web" : "point d'accès");

    size_t left = r->content_len, done = 0;
    int last_pct = -1, timeouts = 0;
    bool checked = false;
    while (left > 0) {
        if (s_rx_abort) return fail(r, &o, OTA_EV_ERR_NET, "net");
        int n = httpd_req_recv(r, buf, left < sizeof(buf) ? left : sizeof(buf));
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 5 && !s_rx_abort) continue;
        if (n <= 0) return fail(r, &o, OTA_EV_ERR_NET, "net");
        timeouts = 0;
        s_last_activity_us = esp_timer_get_time();
        if (!checked) {
            const char *why = image_check(buf, (size_t)n);
            if (why) return fail(r, NULL, OTA_EV_ERR_IMAGE, why);
            /* l'emplacement s'efface par blocs de 64 Ko au fil de la réception
             * (fl_ota_write) */
            o.size = r->content_len;
            if (fl_call(fl_ota_begin, &o) != ESP_OK) {
                o.h = 0;
                return fail(r, NULL, OTA_EV_ERR_WRITE, "flash_prep");
            }
            post_ev(0);                    /* l'écran montre tout de suite que ça commence */
            last_pct = 0;
            s_last_activity_us = esp_timer_get_time();
            checked = true;
        }
        o.buf = buf;
        o.len = (size_t)n;
        if (fl_call(fl_ota_write, &o) != ESP_OK) return fail(r, &o, OTA_EV_ERR_WRITE, "flash_write");
        left -= n;
        done += n;
        int pct = (int)(done * 100 / r->content_len);
        if (pct != last_pct) { last_pct = pct; post_ev(pct); }
    }
    portENTER_CRITICAL(&s_rx_mux);
    s_finishing = true;                    /* plus d'annulation : otadata va être écrit */
    s_receiving = false;
    portEXIT_CRITICAL(&s_rx_mux);
    esp_err_t e = fl_call(fl_ota_end, &o);  /* vérifie l'image complète (SHA-256) ; libère le handle */
    o.h = 0;
    if (e != ESP_OK) {
        s_finishing = false;
        return fail(r, NULL, OTA_EV_ERR_IMAGE, e == ESP_ERR_OTA_VALIDATE_FAILED ? "corrupt" : "rejected");
    }
    if (fl_call(fl_ota_boot, &o) != ESP_OK) {
        s_finishing = false;
        return fail(r, NULL, OTA_EV_ERR_WRITE, "activate");
    }
    ESP_LOGI(TAG, "image %s installée sur %s", s_new_ver, o.dst->label);
    httpd_resp_set_type(r, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(r, "Connection", "close");
    httpd_resp_sendstr(r, s_new_ver);
    s_installed = true;
    post_ev(OTA_EV_DONE);
    return ESP_OK;
}

/* point d'accès : en-tête X-TW exigé (pas de formulaire d'un autre site) */
static bool has_tw_header(httpd_req_t *r)
{
    char v[4];
    return httpd_req_get_hdr_value_str(r, "X-TW", v, sizeof v) == ESP_OK && !strcmp(v, "1");
}

static esp_err_t update_post(httpd_req_t *r)
{
    if (!has_tw_header(r)) return reply_err(r, "403 Forbidden", "csrf");
    return ota_http_update(r, false);
}

/* ------------------------------------------------------------------ */
/* Page « Réglages WebRX » : réseaux Wi-Fi connus et adresse du serveur */
/* ------------------------------------------------------------------ */
static int s_page;                         /* OTA_PAGE_* : page servie sur « / » */
#define SCAN_MAX 16
static char (*s_scan)[33];                 /* réseaux vus au démarrage du point d'accès (PSRAM) */
static int s_nscan;

void ota_set_page(int page) { s_page = page; }
int ota_get_page(void) { return s_page; }

static const char WRX_HEAD[] =
    "<!doctype html><html><head><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>T-Watch</title><style>"
    "body{font:16px -apple-system,system-ui,sans-serif;background:#111;color:#eee;margin:0;padding:24px;max-width:480px}"
    "h1{font-size:22px;margin:0 0 4px}p{color:#9aa}h2{font-size:15px;color:#9aa;margin:20px 0 4px;font-weight:600}"
    "input{width:100%;box-sizing:border-box;font-size:16px;padding:10px;margin:4px 0;background:#1d2026;"
    "color:#eee;border:1px solid #3a3d44;border-radius:8px}"
    "button{font-size:17px;padding:12px 20px;border:0;border-radius:10px;background:#3b82f6;color:#fff;width:100%;margin-top:20px}"
    "button:disabled{background:#334}#m{margin-top:12px;min-height:1.4em}.ok{color:#4ade80}.ko{color:#f87171}"
    "#l{float:right;background:none;border:1px solid #445;color:#9aa;width:auto;padding:4px 10px;font-size:13px;margin:0}"
    "a{color:#9aa}.h{font-size:13px;margin:0 0 4px}.sv{margin:0 0 12px}.sv input{margin:2px 0}"
    "#ad{background:none;border:1px dashed #445;color:#9aa;margin-top:4px;font-size:15px;padding:10px}"
    "</style></head><body><button id=l type=button onclick=sw()></button><h1 id=t></h1><p id=h></p><form id=f onsubmit='return go()'>";
static const char WRX_TAIL[] =
    "<button id=b></button></form><div id=m></div><p><a id=o href=/update.html></a></p><script>"
    "var T={fr:{t:'Wi-Fi, WebRX et radios',h:'Réseaux Wi-Fi que la montre peut utiliser (dans l’ordre de préférence), "
    "serveurs OpenWebRX (app WebRX) et webradios (app Radio).',r:'Webradios',rh:'Nom et adresse du flux : MP3 ou AAC, http ou https ; les listes .m3u et .pls sont acceptées.',ad:'+ Ajouter une radio',"
    "n:'Wi-Fi ',s:'Nom du réseau',p:'Mot de passe',k:'•••• enregistré (vide = inchangé)',"
    "u:'Serveurs OpenWebRX',uh:'Nom et adresse ; le premier est écouté au départ, les autres se choisissent sur la montre.',nm:'Nom (facultatif)',srv:'indiquer au moins un serveur ou une radio',b:'Enregistrer',w:'Enregistrement…',ok:'Enregistré : la montre redémarre.',okw:'Enregistré.',"
    "ko:'Échec : ',lost:'Connexion perdue.',url:'l’adresse doit commencer par http:// ou https://',"
    "net:'indiquer au moins un réseau',size:'champ trop long',nvs:'écriture impossible',o:'Mise à jour du firmware →'},"
    "en:{t:'Wi-Fi, WebRX and radios',h:'Wi-Fi networks the watch may use (in order of preference), "
    "OpenWebRX servers (WebRX app) and web radios (Radio app).',r:'Web radios',rh:'Name and stream address: MP3 or AAC, http or https; .m3u and .pls playlists are accepted.',ad:'+ Add a radio',"
    "n:'Wi-Fi ',s:'Network name',p:'Password',k:'•••• saved (empty = unchanged)',"
    "u:'OpenWebRX servers',uh:'Name and address; the first one is used at first, the others are picked on the watch.',nm:'Name (optional)',srv:'enter at least one server or radio',b:'Save',w:'Saving…',ok:'Saved: the watch restarts.',okw:'Saved.',"
    "ko:'Failed: ',lost:'Connection lost.',url:'the address must start with http:// or https://',"
    "net:'enter at least one network',size:'field too long',nvs:'could not save',o:'Firmware update →'}};"
    "var L=(navigator.language||'en').slice(0,2)=='fr'?'fr':'en';"
    "function $(i){return document.getElementById(i);}"
    "function tr(k){return T[L][k]||k;}"
    "var R=1;for(var k=0;k<12;k++)if($('r'+k).value||$('q'+k).value)R=k+2;"
    "function rows(){for(var k=0;k<12;k++)$('rq'+k).hidden=k>=R;$('ad').hidden=R>=12;}"
    "function more(){R++;rows();$('q'+(R-1)).focus();}"
    "function draw(){document.documentElement.lang=L;['t','b','u','uh','r','rh','o','ad'].forEach(function(k){$(k).textContent=tr(k);});"
    "$('h').innerHTML=tr('h');$('l').textContent=L=='fr'?'English':'Français';"
    "for(var i=0;i<5;i++){$('n'+i).textContent=tr('n')+(i+1);var s=$('s'+i),p=$('p'+i);s.placeholder=tr('s');"
    "p.placeholder=p.dataset.k?tr('k'):tr('p');}for(var j=0;j<4;j++)$('m'+j).placeholder=tr('nm');for(j=0;j<12;j++)$('q'+j).placeholder=tr('nm');}"
    "function sw(){L=L=='fr'?'en':'fr';draw();}rows();"
    "function go(){var f=$('f'),m=$('m'),b=$('b'),q=[];"
    "for(var i=0;i<f.elements.length;i++){var e=f.elements[i];if(e.name)q.push(e.name+'='+encodeURIComponent(e.value));}"
    "b.disabled=true;m.className='';m.textContent=tr('w');"
    "var x=new XMLHttpRequest();x.open('POST','/webrx');x.setRequestHeader('X-TW','1');"
    "x.setRequestHeader('Content-Type','application/x-www-form-urlencoded');"
    "x.onload=function(){if(x.status==200){m.className='ok';m.textContent=tr(x.responseText=='ok'?'ok':'okw');b.disabled=x.responseText=='ok';}"
    "else{m.className='ko';m.textContent=tr('ko')+tr(x.responseText);b.disabled=false;}};"
    "x.onerror=function(){m.className='ko';m.textContent=tr('lost');b.disabled=false;};"
    "x.send(q.join('&'));return false;}draw();</script></body></html>";

/* copie échappée pour un attribut HTML entre apostrophes */
static size_t esc(char *o, size_t cap, const char *s)
{
    size_t n = 0;
    for (; *s; s++) {
        const char *r = NULL;
        switch (*s) {
        case '&': r = "&amp;"; break;
        case '<': r = "&lt;"; break;
        case '>': r = "&gt;"; break;
        case '\'': r = "&#39;"; break;
        case '"': r = "&quot;"; break;
        }
        size_t l = r ? strlen(r) : 1;
        if (n + l + 1 > cap) break;
        if (r) memcpy(o + n, r, l); else o[n] = *s;
        n += l;
    }
    o[n] = 0;
    return n;
}

static esp_err_t webrx_get(httpd_req_t *r)
{
    s_last_activity_us = esp_timer_get_time();
    static wrx_cfg_t *cp;                  /* PSRAM, gardé pour la session */
    if (!cp) cp = heap_caps_malloc(sizeof *cp, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!cp) return httpd_resp_send_500(r);
#define c (*cp)
    if (fl_call(fl_wrx_load, &c) != ESP_OK) return httpd_resp_send_500(r);
    const size_t cap = sizeof(WRX_HEAD) + sizeof(WRX_TAIL) + 20480;
    char *pg = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!pg) pg = malloc(cap);
    if (!pg) return httpd_resp_send_500(r);
    size_t n = strlcpy(pg, WRX_HEAD, cap);
    char e[6 * sizeof c.srv[0].url];
    for (int i = 0; i < WRX_NETS; i++) {
        esc(e, sizeof e, c.ssid[i]);
        n += snprintf(pg + n, cap - n,
                      "<h2 id=n%d></h2><input id=s%d name=s%d list=ss maxlength=32 autocapitalize=off "
                      "autocomplete=off value='%s'><input id=p%d name=p%d type=password maxlength=64%s>",
                      i, i, i, e, i, i, c.pass[i][0] ? " data-k=1" : "");
    }
    n += snprintf(pg + n, cap - n, "<h2 id=u></h2><p id=uh class=h></p>");
    for (int i = 0; i < WRX_SRV; i++) {
        esc(e, sizeof e, c.srv[i].name);
        n += snprintf(pg + n, cap - n, "<div class=sv><input id=m%d name=m%d maxlength=31 value='%s'>", i, i, e);
        esc(e, sizeof e, c.srv[i].url);
        n += snprintf(pg + n, cap - n, "<input name=u%d type=url maxlength=190 autocapitalize=off "
                      "placeholder='https://' value='%s'></div>", i, e);
    }
    /* webradios */
    static rad_station_t *rs;
    if (!rs) rs = heap_caps_malloc(RAD_MAX * sizeof *rs, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (rs && fl_call(fl_rad_load, rs) != ESP_OK) memset(rs, 0, RAD_MAX * sizeof *rs);
    n += snprintf(pg + n, cap - n, "<h2 id=r></h2><p id=rh class=h></p>");
    for (int i = 0; i < RAD_MAX; i++) {
        esc(e, sizeof e, rs ? rs[i].name : "");
        n += snprintf(pg + n, cap - n, "<div class=sv id=rq%d><input id=q%d name=q%d maxlength=31 value='%s'>", i, i, i, e);
        esc(e, sizeof e, rs ? rs[i].url : "");
        n += snprintf(pg + n, cap - n, "<input id=r%d name=r%d type=url maxlength=190 autocapitalize=off "
                      "placeholder='https://' value='%s'></div>", i, i, e);
    }
    n += snprintf(pg + n, cap - n, "<button id=ad type=button onclick=more()></button><datalist id=ss>");
    for (int i = 0; i < s_nscan && n < cap - 200; i++) {
        esc(e, sizeof e, s_scan[i]);
        n += snprintf(pg + n, cap - n, "<option value='%s'>", e);
    }
    n += snprintf(pg + n, cap - n, "</datalist>%s", WRX_TAIL);
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    httpd_resp_set_hdr(r, "Connection", "close");
    esp_err_t ret = httpd_resp_send(r, pg, n < cap ? n : cap - 1);
    free(pg);
    return ret;
#undef c
}

static esp_err_t webrx_bad(httpd_req_t *r, const char *code);

static esp_err_t root_get(httpd_req_t *r)
{
    return s_page == OTA_PAGE_WEBRX ? webrx_get(r) : page_get(r);
}

static int hexv(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 :
           c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* valeur décodée du champ `key` d'un corps x-www-form-urlencoded :
 * 1 trouvée, 0 absente (out vide), -1 trop longue */
static int form_get(const char *body, const char *key, char *out, size_t cap)
{
    size_t kl = strlen(key);
    for (const char *p = body; p && *p; p = strchr(p, '&') ? strchr(p, '&') + 1 : NULL) {
        if (strncmp(p, key, kl) || p[kl] != '=') continue;
        p += kl + 1;
        size_t n = 0;
        while (*p && *p != '&') {
            char c = *p++;
            if (c == '+') c = ' ';
            else if (c == '%' && hexv(p[0]) >= 0 && hexv(p[1]) >= 0) { c = (char)(hexv(p[0]) * 16 + hexv(p[1])); p += 2; }
            if (n + 1 >= cap) { out[0] = 0; return -1; }
            out[n++] = c;
        }
        out[n] = 0;
        return 1;
    }
    out[0] = 0;
    return 0;
}

static esp_err_t webrx_bad(httpd_req_t *r, const char *code)
{
    httpd_resp_set_status(r, "400 Bad Request");
    httpd_resp_set_type(r, "text/plain; charset=utf-8");
    return httpd_resp_sendstr(r, code);
}

typedef struct { const wrx_cfg_t *cfg; const rad_station_t *rs; } fl_wrx_t;

static esp_err_t fl_wrx_save(void *a)
{
    const fl_wrx_t *w = a;
    esp_err_t e = rad_cfg_save(w->rs);
    if (e == ESP_OK) e = wrx_cfg_save(w->cfg);
    return e;
}

static esp_err_t webrx_save(httpd_req_t *r, bool web);
static esp_err_t webrx_save_locked(httpd_req_t *r, bool web);
static esp_err_t webrx_post(httpd_req_t *r)
{
    if (!has_tw_header(r)) return webrx_bad(r, "csrf");
    return webrx_save(r, false);
}

esp_err_t ota_webrx_page(httpd_req_t *r) { return webrx_get(r); }
esp_err_t ota_webrx_save(httpd_req_t *r) { return webrx_save(r, true); }

/* une seule sauvegarde à la fois (tampons statiques) */
static esp_err_t webrx_save(httpd_req_t *r, bool web)
{
    static SemaphoreHandle_t mx;
    static portMUX_TYPE mmx = portMUX_INITIALIZER_UNLOCKED;
    if (!mx) {
        SemaphoreHandle_t m = xSemaphoreCreateMutex();
        portENTER_CRITICAL(&mmx);
        if (!mx) { mx = m; m = NULL; }
        portEXIT_CRITICAL(&mmx);
        if (m) vSemaphoreDelete(m);
        if (!mx) return webrx_bad(r, "nvs");
    }
    xSemaphoreTake(mx, portMAX_DELAY);
    esp_err_t ret = webrx_save_locked(r, web);
    xSemaphoreGive(mx);
    return ret;
}

static esp_err_t webrx_save_locked(httpd_req_t *r, bool web)
{
    s_last_activity_us = esp_timer_get_time();
    #define BODY_MAX 16384
    static char *body;                     /* en PSRAM, gardé pour la session */
    if (!body) body = heap_caps_malloc(BODY_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!body) return webrx_bad(r, "nvs");
    if (r->content_len <= 0 || r->content_len >= BODY_MAX) return webrx_bad(r, "size");
    int got = 0;
    while (got < (int)r->content_len) {
        int n = httpd_req_recv(r, body + got, r->content_len - got);
        if (n <= 0) return webrx_bad(r, "net");
        got += n;
    }
    body[got] = 0;
    static wrx_cfg_t *op, *cp;             /* PSRAM, gardés pour la session */
    if (!op) op = heap_caps_malloc(sizeof *op, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!cp) cp = heap_caps_malloc(sizeof *cp, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!op || !cp) return webrx_bad(r, "nvs");
#define old (*op)
#define c (*cp)
    if (fl_call(fl_wrx_load, &old) != ESP_OK) return webrx_bad(r, "nvs");
    memset(&c, 0, sizeof c);
    bool ok = true, any = false;
    for (int i = 0; i < WRX_NETS; i++) {
        char k[4] = { 's', (char)('0' + i), 0 };
        if (form_get(body, k, c.ssid[i], sizeof c.ssid[i]) < 0) ok = false;
        k[0] = 'p';
        if (form_get(body, k, c.pass[i], sizeof c.pass[i]) < 0) ok = false;
        /* mot de passe laissé vide pour un réseau déjà enregistré : on le garde */
        if (!c.pass[i][0] && c.ssid[i][0]) {
            for (int j = 0; j < WRX_NETS; j++)
                if (!strcmp(old.ssid[j], c.ssid[i])) { strlcpy(c.pass[i], old.pass[j], sizeof c.pass[i]); break; }
        }
        if (!c.ssid[i][0]) c.pass[i][0] = 0;
        any |= c.ssid[i][0] != 0;
    }
    int nsrv = 0;
    for (int i = 0; i < WRX_SRV; i++) {
        char k[4] = { 'u', (char)('0' + i), 0 };
        char url[sizeof c.srv[0].url], name[sizeof c.srv[0].name];
        if (form_get(body, k, url, sizeof url) < 0) ok = false;
        k[0] = 'm';
        if (form_get(body, k, name, sizeof name) < 0) ok = false;
        /* espaces autour de l'adresse (copier-coller) */
        char *u = url;
        while (*u == ' ') u++;
        memmove(url, u, strlen(u) + 1);
        for (size_t l = strlen(url); l && url[l - 1] == ' '; l--) url[l - 1] = 0;
        if (!url[0]) continue;                       /* ligne vide : ignorée */
        if (strncmp(url, "http://", 7) && strncmp(url, "https://", 8)) return webrx_bad(r, "url");
        strlcpy(c.srv[nsrv].url, url, sizeof c.srv[0].url);
        strlcpy(c.srv[nsrv].name, name, sizeof c.srv[0].name);
        nsrv++;
    }
    if (!ok) return webrx_bad(r, "size");
    if (!any) return webrx_bad(r, "net");
    /* webradios : même règles que les serveurs */
    static rad_station_t *rs;
    if (!rs) rs = heap_caps_malloc(RAD_MAX * sizeof *rs, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!rs) return webrx_bad(r, "nvs");
    memset(rs, 0, RAD_MAX * sizeof *rs);
    int nrad = 0;
    for (int i = 0; i < RAD_MAX; i++) {
        char k[4];
        char url[sizeof rs[0].url], name[sizeof rs[0].name];
        snprintf(k, sizeof k, "r%d", i);
        if (form_get(body, k, url, sizeof url) < 0) return webrx_bad(r, "size");
        snprintf(k, sizeof k, "q%d", i);
        if (form_get(body, k, name, sizeof name) < 0) return webrx_bad(r, "size");
        char *u = url;
        while (*u == ' ') u++;
        memmove(url, u, strlen(u) + 1);
        for (size_t l = strlen(url); l && url[l - 1] == ' '; l--) url[l - 1] = 0;
        if (!url[0]) continue;
        if (strncmp(url, "http://", 7) && strncmp(url, "https://", 8)) return webrx_bad(r, "url");
        strlcpy(rs[nrad].url, url, sizeof rs[0].url);
        strlcpy(rs[nrad].name, name, sizeof rs[0].name);
        nrad++;
    }
    if (!nsrv && !nrad && !web) return webrx_bad(r, "srv");
    /* réseaux tassés vers le haut (ordre de préférence conservé) */
    for (int i = 0, j = 0; i < WRX_NETS; i++) {
        if (!c.ssid[i][0]) continue;
        if (i != j) {
            memcpy(c.ssid[j], c.ssid[i], sizeof c.ssid[j]);
            memcpy(c.pass[j], c.pass[i], sizeof c.pass[j]);
            c.ssid[i][0] = c.pass[i][0] = 0;
        }
        j++;
    }
    fl_wrx_t w = { .cfg = &c, .rs = rs };
    esp_err_t e = fl_call(fl_wrx_save, &w);
    memset(&old, 0, sizeof old);                        /* mots de passe */
    memset(&c, 0, sizeof c);
    memset(body, 0, BODY_MAX);
    if (e != ESP_OK) return webrx_bad(r, "nvs");
    ESP_LOGI(TAG, "réseaux Wi-Fi, serveurs et radios enregistrés");
    httpd_resp_set_type(r, "text/plain; charset=utf-8");
    httpd_resp_set_hdr(r, "Connection", "close");
    if (web) {
        httpd_resp_sendstr(r, "saved");
        wifi_request_reload();                          /* réseaux relus, reconnexion si besoin */
    } else {
        httpd_resp_sendstr(r, "ok");
        post_ev(OTA_EV_SAVED);
    }
    return ESP_OK;
#undef old
#undef c
}

/* réseaux visibles, proposés dans la page (point d'accès + station) */
static void scan_networks(void)
{
    s_nscan = 0;
    if (!s_scan) s_scan = heap_caps_malloc(SCAN_MAX * sizeof *s_scan, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_scan) return;
    wifi_scan_config_t sc = { .show_hidden = false };
    if (esp_wifi_scan_start(&sc, true) != ESP_OK) return;
    uint16_t n = 20;
    wifi_ap_record_t *rec = heap_caps_calloc(n, sizeof *rec, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!rec) { esp_wifi_clear_ap_list(); return; }
    if (esp_wifi_scan_get_ap_records(&n, rec) == ESP_OK) {
        for (int i = 0; i < n && s_nscan < SCAN_MAX; i++) {
            const char *ss = (const char *)rec[i].ssid;
            if (!ss[0]) continue;
            bool dup = false;
            for (int j = 0; j < s_nscan; j++) dup |= !strcmp(s_scan[j], ss);
            if (!dup) strlcpy(s_scan[s_nscan++], ss, sizeof s_scan[0]);
        }
    }
    free(rec);
}

/* toute autre adresse renvoie la page (pratique si l'iPhone teste le réseau) */

/* Mot de passe du point d'accès : tiré au sort une seule fois puis gardé
 * en NVS, pour que l'iPhone se reconnecte tout seul aux mises à jour
 * suivantes (conservé par les OTA et la mise à jour USB sans effacement). */
static void load_or_create_password(void)
{
    nvs_handle_t h;
    size_t len = sizeof(s_pass);
    if (nvs_open("tw", NVS_READWRITE, &h) != ESP_OK) {
        snprintf(s_pass, sizeof(s_pass), "%08lu", (unsigned long)(esp_random() % 100000000UL));
        return;
    }
    if (nvs_get_str(h, "otapw", s_pass, &len) != ESP_OK || strlen(s_pass) != 8) {
        snprintf(s_pass, sizeof(s_pass), "%08lu", (unsigned long)(esp_random() % 100000000UL));
        nvs_set_str(h, "otapw", s_pass);
        nvs_commit(h);
        ESP_LOGI(TAG, "mot de passe du point d'accès créé");
    }
    nvs_close(h);
}

/* ------------------------------------------------------------------ */
/* Point d'accès                                                        */
/* ------------------------------------------------------------------ */
static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == WIFI_EVENT_AP_STACONNECTED) {
        s_last_activity_us = esp_timer_get_time();
        post_ev(OTA_EV_CLIENT);
    }
}

static void idle_cb(void *arg)
{
    if (s_active && esp_timer_get_time() - s_last_activity_us > IDLE_TIMEOUT_US) post_ev(OTA_EV_TIMEOUT);
}

const char *ota_start(void)
{
    if (s_active) return NULL;
    if (s_page == OTA_PAGE_UPDATE && !power_vbus() && power_percent() < MIN_BATT_PCT) return N_("Batterie trop faible (15 % mini) : brancher l'USB");
    if (!esp_ota_get_next_update_partition(NULL)) return N_("Table de partitions sans OTA : un flash USB est nécessaire");

    wifi_mgr_shutdown();                         /* Wi-Fi global et services réseau : arrêtés */
    ble_stop();                                  /* libère la radio et la RAM du Bluetooth */
    s_ble_stopped = true;
    /* CPU (et donc bus APB) à pleine vitesse pendant toute la session : sinon
     * l'économiseur redescend à 10 MHz 1,5 s après le dernier toucher et le
     * Wi-Fi rame. Libéré par le redémarrage qui termine toujours la session. */
    power_hold_active(true);

    static bool net_inited;
    if (!net_inited) {
        if (net_base_init() != ESP_OK) return N_("Erreur réseau (boucle d'événements)");
        esp_netif_t *apif = net_ap_netif();
        if (!apif) return N_("Erreur réseau (boucle d'événements)");
        /* le DHCP annonce la montre comme serveur DNS (voir dns_task) */
        esp_netif_dhcps_stop(apif);
        esp_netif_dns_info_t dns = { 0 };
        dns.ip.type = ESP_IPADDR_TYPE_V4;
        dns.ip.u_addr.ip4.addr = ESP_IP4TOADDR(192, 168, 4, 1);
        esp_netif_set_dns_info(apif, ESP_NETIF_DNS_MAIN, &dns);
        uint8_t offer_dns = 1;
        esp_netif_dhcps_option(apif, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &offer_dns, sizeof(offer_dns));
        esp_netif_dhcps_start(apif);
        esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_AP_STACONNECTED, wifi_event, NULL);
        net_inited = true;
    }
    wifi_init_config_t wc = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&wc) != ESP_OK) return N_("Erreur Wi-Fi (mémoire ?)");
    esp_wifi_set_storage(WIFI_STORAGE_RAM);

    load_or_create_password();
    wifi_config_t ap = { 0 };
    strlcpy((char *)ap.ap.ssid, OTA_SSID, sizeof(ap.ap.ssid));
    ap.ap.ssid_len = strlen(OTA_SSID);
    strlcpy((char *)ap.ap.password, s_pass, sizeof(ap.ap.password));
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ap.ap.channel = 6;
    ap.ap.max_connection = 2;
    /* réglages WebRX : station en plus, pour proposer les réseaux visibles */
    esp_wifi_set_mode(s_page == OTA_PAGE_WEBRX ? WIFI_MODE_APSTA : WIFI_MODE_AP);
    esp_wifi_set_config(WIFI_IF_AP, &ap);
    if (esp_wifi_start() != ESP_OK) return N_("Le point d'accès n'a pas démarré");
    esp_wifi_set_max_tx_power(wifi_power_qdbm());
    if (s_page == OTA_PAGE_WEBRX) {
        scan_networks();
        esp_wifi_set_mode(WIFI_MODE_AP);       /* station inutile ensuite : sa RAM est rendue */
    }

    httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
    hc.stack_size = 6144;
    hc.max_uri_handlers = 14;
    hc.recv_wait_timeout = 10;
    hc.lru_purge_enable = true;        /* Safari ouvre des connexions en avance : on recycle */
    hc.uri_match_fn = httpd_uri_match_wildcard;
    hc.max_open_sockets = 4;           /* chaque socket coûte de la RAM interne */
    esp_err_t he = httpd_start(&s_httpd, &hc);
    if (he != ESP_OK) {
        /* note la cause et la mémoire dans le journal (À propos), puis un
         * second essai plus sobre */
        ble_diag("OTA serveur web : %s, libre %u Ko, bloc %u Ko", esp_err_to_name(he),
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                 (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
        hc.stack_size = 4608;
        hc.max_open_sockets = 2;
        he = httpd_start(&s_httpd, &hc);
        if (he != ESP_OK) {
            ble_diag("OTA serveur web (2e essai) : %s, libre %u Ko, bloc %u Ko", esp_err_to_name(he),
                     (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                     (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
            return N_("Le serveur web n'a pas démarré");
        }
    }
    static const httpd_uri_t uris[] = {
        { .uri = "/update", .method = HTTP_POST, .handler = update_post },
        { .uri = "/", .method = HTTP_GET, .handler = root_get },
        { .uri = "/index.html", .method = HTTP_GET, .handler = root_get },
        { .uri = "/update.html", .method = HTTP_GET, .handler = page_get },
        { .uri = "/webrx", .method = HTTP_GET, .handler = webrx_get },
        { .uri = "/webrx", .method = HTTP_POST, .handler = webrx_post },
        { .uri = "/hotspot-detect.html", .method = HTTP_GET, .handler = probe_apple },
        { .uri = "/library/test/success.html", .method = HTTP_GET, .handler = probe_apple },
        { .uri = "/generate_204", .method = HTTP_GET, .handler = probe_204 },
        { .uri = "/*", .method = HTTP_GET, .handler = not_found },
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) httpd_register_uri_handler(s_httpd, &uris[i]);
    s_active = true;                   /* avant la tâche DNS, qui boucle tant que actif */
    task_psram(dns_task, "dns", 3072, NULL, 4, &s_dns_task, tskNO_AFFINITY);

    s_last_activity_us = esp_timer_get_time();
    if (!s_idle_timer) {
        const esp_timer_create_args_t ta = { .callback = idle_cb, .name = "ota_idle" };
        esp_timer_create(&ta, &s_idle_timer);
    }
    esp_timer_start_periodic(s_idle_timer, 10 * 1000000);
    s_new_ver[0] = 0;
    s_active = true;
    ESP_LOGI(TAG, "point d'accès %s prêt, http://192.168.4.1", OTA_SSID);
    return NULL;
}

void ota_reboot_now(void)
{
    mc_stop();                             /* sauve la file de l'app et l'historique MeshCore */
    sd_flush_wait(2000);                   /* journal et archive sur la carte */
    if (s_httpd) httpd_stop(s_httpd);
    esp_wifi_stop();
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_restart();
}

/* L'abandon redémarre : retour garanti à un état propre (Bluetooth compris) */
void ota_cancel(void)
{
    if (!s_active && !s_ble_stopped) return;
    if (s_finishing) return;               /* image en cours d'activation : on laisse finir */
    ESP_LOGI(TAG, "mise à jour abandonnée");
    if (s_receiving) {
        /* La tâche httpd est dans update_post, le client envoie encore :
         * httpd_stop() attendrait la fin du transfert, à l'infini (montre
         * figée). Redémarrage direct : l'image partielle est dans
         * l'emplacement inactif, jamais activé, rien à défaire. */
        mc_stop();
        esp_restart();
    }
    ota_reboot_now();
}

bool ota_active(void) { return s_active; }
const char *ota_ssid(void) { return OTA_SSID; }
const char *ota_password(void) { return s_pass; }
const char *ota_new_version(void) { return s_new_ver; }
bool ota_installed(void) { return s_installed; }
