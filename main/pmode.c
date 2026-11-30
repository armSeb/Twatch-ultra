#include "pmode.h"
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "settings.h"
#include "power.h"
#include "display.h"
#include "motion.h"
#include "ble.h"
#include "wifi_mgr.h"
#include "gnss.h"
#include "ota.h"
#include "wclock.h"
#include "ui.h"
#include "ui_kit.h"
#include "i18n.h"
#include "meshcore/mc_port.h"

static const char *TAG = "pmode";

#define ECO_PCT          20          /* économie automatique : à ce % ou moins */
#define ECO_EXIT_PCT     25          /* … jusqu'à ce % (ou la recharge) */
#define ECO_BRIGHT_MAX   102         /* 40 % */
#define NIGHT_IDLE_US    (10LL * 60 * 1000000)   /* écran éteint depuis */
#define NIGHT_SAMPLE_US  (5LL * 60 * 1000000)    /* entre deux vérifications « à plat » */
#define NIGHT_FLAT_N     2           /* vérifications réussies d'affilée */

static pmode_t s_mode = PMODE_NORMAL;            /* en vigueur */
static bool s_auto_night, s_auto_eco;
static bool s_night_dismissed;   /* sorti de la nuit auto : pas avant la prochaine plage */
static bool s_eco_dismissed;     /* sorti de l'éco auto : pas avant la recharge */
static int64_t s_active_us;      /* dernier instant écran allumé */
static int64_t s_sample_us;
static int s_flat_n;

static pmode_t compute(void)
{
    const settings_t *st = settings_get();
    if (st->pmode == PMODE_NIGHT || s_auto_night) return PMODE_NIGHT;
    if (st->pmode == PMODE_ECO || s_auto_eco) return PMODE_ECO;
    return PMODE_NORMAL;
}

pmode_t pmode_get(void) { return s_mode; }
bool pmode_is_auto(void) { return s_mode != (pmode_t)settings_get()->pmode; }

bool pmode_tap_wake(void) { return settings_get()->tap_wake && s_mode == PMODE_NORMAL; }
bool pmode_wrist_wake(void) { return settings_get()->wrist_wake && s_mode != PMODE_NIGHT; }
bool pmode_ble_allowed(void) { return s_mode != PMODE_NIGHT; }

uint8_t pmode_brightness(uint8_t level)
{
    return (s_mode != PMODE_NORMAL && level > ECO_BRIGHT_MAX) ? ECO_BRIGHT_MAX : level;
}

/* Passage d'un mode à l'autre : chaque sous-système ne bouge que si son
 * état voulu change. */
static void apply(pmode_t old, pmode_t m, bool boot)
{
    const settings_t *st = settings_get();
    bool was_night = old == PMODE_NIGHT, night = m == PMODE_NIGHT;
    ESP_LOGI(TAG, "mode %d -> %d%s", old, m, pmode_is_auto() ? " (auto)" : "");
    if (boot) return;                   /* main.c démarre BLE / MeshCore selon le mode */

    if (old == PMODE_NORMAL && m != PMODE_NORMAL) {
        if (wifi_user_on() && !ota_active()) wifi_user_set(false);   /* pas en pleine mise à jour */
        if (gnss_is_on()) gnss_set(false);
    }
    if (!display_is_on()) display_tap_enable(pmode_tap_wake());
    display_set_brightness(st->brightness);
    if (night != was_night) {
        motion_apply();
        if (night) {
            if (ble_running()) ble_stop();
            if (!st->night_lora && mc_running()) mc_stop();
        } else {
            if (st->ble_enabled && !ble_running() && !wifi_ble_held()) ble_start();
            if (st->meshcore && !mc_running() && mc_start() != ESP_OK) ESP_LOGE(TAG, "MeshCore indisponible");
        }
    }
    ui_on_power();
}

static void update(void)
{
    pmode_t m = compute();
    if (m == s_mode) return;
    pmode_t old = s_mode;
    s_mode = m;
    apply(old, m, false);
}

void pmode_init(void)
{
    s_active_us = esp_timer_get_time();
    s_mode = compute();
    apply(PMODE_NORMAL, s_mode, true);
}

void pmode_set(pmode_t m)
{
    settings_t *st = settings_get();
    /* revenir en arrière pendant un automatisme : il ne revient pas */
    if (s_auto_night && m != PMODE_NIGHT) { s_auto_night = false; s_night_dismissed = true; }
    if (s_auto_eco && m == PMODE_NORMAL) { s_auto_eco = false; s_eco_dismissed = true; }
    if (st->pmode != m) { st->pmode = (uint8_t)m; settings_save(); }
    update();
}

void pmode_settings_changed(void)
{
    if (!settings_get()->night_auto) s_auto_night = false;
    if (!settings_get()->eco_auto) s_auto_eco = false;
    s_flat_n = 0;
    update();
    pmode_tick();
}

static bool in_window(void)
{
    const settings_t *st = settings_get();
    if (!wclock_time_valid() || st->night_from == st->night_to) return false;
    struct tm tm;
    wclock_local_tm(&tm);
    int h = tm.tm_hour;
    return st->night_from > st->night_to ? (h >= st->night_from || h < st->night_to)
                                         : (h >= st->night_from && h < st->night_to);
}

/* Montre à plat (écran vers le haut ou vers le bas) et immobile pendant
 * ~0,3 s. Capteur absent : on ne sait pas, on se fie à l'écran éteint. */
static bool lying_flat(void)
{
    if (!motion_accel_begin()) return true;
    int n = 0, zmin = 99999, zmax = -99999, xy = 0;
    for (int i = 0; i < 30 && n < 6; i++) {
        int16_t x, y, z;
        vTaskDelay(pdMS_TO_TICKS(50));
        if (!motion_accel_read(&x, &y, &z)) continue;
        int az = z < 0 ? -z : z;
        if (az < zmin) zmin = az;
        if (az > zmax) zmax = az;
        int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
        if (ax > xy) xy = ax;
        if (ay > xy) xy = ay;
        n++;
    }
    motion_accel_end();
    if (n < 3) return true;
    /* 1024 = 1 g : gravité sur Z (inclinaison < ~12°), sans secousse */
    bool flat = zmin > 960 && xy < 210 && zmax - zmin < 60;
    ESP_LOGI(TAG, "à plat : %s (z %d..%d, xy %d, %d éch.)", flat ? "oui" : "non", zmin, zmax, xy, n);
    return flat;
}

void pmode_tick(void)
{
    const settings_t *st = settings_get();
    int64_t now = esp_timer_get_time();
    if (display_is_on()) s_active_us = now;

    /* économie automatique */
    int pct = power_percent();
    bool vbus = power_vbus();
    if (vbus || pct > ECO_EXIT_PCT) { s_auto_eco = false; s_eco_dismissed = false; }
    else if (st->eco_auto && !s_eco_dismissed && pct >= 0 && pct <= ECO_PCT && !s_auto_eco) {
        s_auto_eco = true;
        if (display_is_on() && s_mode == PMODE_NORMAL) ui_toast(_("Batterie faible : mode Économie"));
    }

    /* nuit automatique */
    if (!in_window()) {
        s_auto_night = false;
        s_night_dismissed = false;
        s_flat_n = 0;
    } else if (st->night_auto && !s_auto_night && !s_night_dismissed && st->pmode != PMODE_NIGHT) {
        if (display_is_on() || now - s_active_us < NIGHT_IDLE_US || ble_mc_link_fast()) {
            s_flat_n = 0;
        } else if (now - s_sample_us >= NIGHT_SAMPLE_US) {
            s_sample_us = now;
            s_flat_n = lying_flat() ? s_flat_n + 1 : 0;
            if (s_flat_n >= NIGHT_FLAT_N) s_auto_night = true;
        }
    }
    update();
}

/* Écran rallumé pendant la nuit automatique : si la montre n'est plus
 * posée à plat, on la porte, la nuit est finie pour cette plage. */
void pmode_on_wake(void)
{
    s_active_us = esp_timer_get_time();
    s_flat_n = 0;
    if (!s_auto_night || lying_flat()) return;
    s_auto_night = false;
    s_night_dismissed = true;
    update();
    ui_toast(_("Bonjour : mode nuit terminé"));
}
