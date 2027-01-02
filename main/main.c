/*
 * T-Watch Ultra — firmware ESP-IDF + LVGL 9 + NimBLE (ANCS)
 *
 * Tâches :
 *   - « app » (cœur 1) : seule propriétaire de LVGL, de l'UI et du stockage
 *     des notifications. Bloquée sur sa file d'événements quand l'écran est
 *     éteint (réveil au plus toutes les 60 s pour la batterie).
 *   - hôte NimBLE (cœur 0) : GAP/GATT/ANCS, ne fait que poster des événements.
 *   - esp_timer : motif du vibreur uniquement.
 */
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "esp_heap_caps.h"
#include "lvgl.h"

#include "app_events.h"
#include "voice.h"
#include "settings.h"
#include "gnss.h"
#include "sound.h"
#include "i2c_bus.h"
#include "axp2101.h"
#include "power.h"
#include "wclock.h"
#include "display.h"
#include "ui.h"
#include "ble.h"
#include "meshcore/mc_port.h"
#include "ota.h"
#include "ota_gh.h"
#include "crashlog.h"
#include "sdcard.h"
#include "sdlog.h"
#include "boot_app.h"
#include "sdr_mode.h"
#include "app.h"
#include "ancs.h"
#include "notif_store.h"
#include "motion.h"
#include "pmode.h"
#include "wifi_mgr.h"
#include "netsvc.h"
#include "ui_kit.h"
#include "i18n.h"
#include "mc_alert.h"
#include "freertos/semphr.h"

#ifndef TW_DIAG_BARE
#define TW_DIAG_BARE 0
#endif
#ifndef TW_DIAG_BLE_ONLY
#define TW_DIAG_BLE_ONLY TW_DIAG_BARE
#endif

static const char *TAG = "app";
static QueueHandle_t s_app_q;

#define BATT_PERIOD_ON_US   (10LL * 1000000)
#define BATT_PERIOD_OFF_US  (60LL * 1000000)
#define IDLE_WAIT_OFF_MS    60000
#define MAX_WAIT_ON_MS      50

bool app_post(const app_event_t *ev)
{
    if (!s_app_q) return false;
    if (xQueueSend(s_app_q, ev, 0) != pdTRUE) {
        ESP_LOGW(TAG, "file app pleine (ev %d)", ev->type);
        return false;
    }
    return true;
}

/* ---- exécution d'une fonction sur la tâche app (serveur web…) ---- */
typedef struct app_call_s {
    void (*fn)(void *);
    void *arg;
    SemaphoreHandle_t done;
    int state;                          /* 0 en attente, 1 en cours, 2 fini, 3 abandonné */
} app_call_t;
static portMUX_TYPE s_call_mux = portMUX_INITIALIZER_UNLOCKED;

bool app_call(void (*fn)(void *), void *arg, int timeout_ms)
{
    app_call_t *c = heap_caps_calloc(1, sizeof *c, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!c) return false;
    c->fn = fn;
    c->arg = arg;
    c->done = xSemaphoreCreateBinary();
    if (!c->done) { free(c); return false; }
    app_event_t ev = { .type = EV_CALL, .a = 0, .t = (int64_t)(intptr_t)c };
    if (!app_post(&ev)) { vSemaphoreDelete(c->done); free(c); return false; }
    if (xSemaphoreTake(c->done, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        /* pas encore commencé : abandonné (la tâche app le libérera) ;
         * déjà en cours : on attend la fin, arg est encore utilisé */
        bool abandon = false;
        portENTER_CRITICAL(&s_call_mux);
        if (c->state == 0) { c->state = 3; abandon = true; }
        portEXIT_CRITICAL(&s_call_mux);
        if (abandon) return false;
        xSemaphoreTake(c->done, portMAX_DELAY);
    }
    vSemaphoreDelete(c->done);
    free(c);
    return true;
}

static void run_call(app_call_t *c)
{
    bool run;
    portENTER_CRITICAL(&s_call_mux);
    run = c->state == 0;
    if (run) c->state = 1;
    portEXIT_CRITICAL(&s_call_mux);
    if (!run) {                         /* abandonné par l'appelant */
        vSemaphoreDelete(c->done);
        free(c);
        return;
    }
    c->fn(c->arg);
    portENTER_CRITICAL(&s_call_mux);
    c->state = 2;
    portEXIT_CRITICAL(&s_call_mux);
    xSemaphoreGive(c->done);
}

bool app_post_from_isr(const app_event_t *ev, BaseType_t *hp)
{
    return s_app_q && xQueueSendFromISR(s_app_q, ev, hp) == pdTRUE;
}

static void wake_to_pending_or_home(void);

static void screen_wake(void)
{
    display_glance_end();                /* coup d'œil en cours : réveil complet */
    if (!display_is_on()) {
        crashlog_mark('I', 0, 0);
        wclock_resync();                 /* l'heure affichée vient de la RTC */
        ui_on_wake();
        display_set_on(true);
    }
    lv_display_trigger_activity(NULL);
}

static void handle_axp(void)
{
    uint32_t m = power_handle_irq();
    if (m & (AXP_IRQ_PEK_SHORT | AXP_IRQ_PEK_LONG)) ESP_LOGI("main", "bouton : appui %s", (m & AXP_IRQ_PEK_SHORT) ? "court" : "long");
    if (m & AXP_IRQ_PEK_SHORT) {
        if (display_is_glance()) {
            display_glance_end();            /* comme un toucher : réveil complet */
        } else if (!display_is_on()) {
            wake_to_pending_or_home();
        } else if (mc_alert_back()) {
            lv_display_trigger_activity(NULL);   /* carte MeshCore fermée, écran gardé */
        } else if (!ui_is_home() && !ui_button_sleeps()) {
            ui_go_home();
            lv_display_trigger_activity(NULL);
        } else {
            crashlog_mark('K', 1, 0);
            display_set_on(false);
            ui_release_idle();
            crashlog_heap_check('k');
        }
    }
    if (m & AXP_IRQ_PEK_LONG) {
        screen_wake();
    }
    if (m & (AXP_IRQ_VBUS_CONNECT | AXP_IRQ_VBUS_REMOVED | AXP_IRQ_CHG_START | AXP_IRQ_CHG_DONE)) {
        power_update();
        ui_on_power();
        if (m & (AXP_IRQ_VBUS_CONNECT | AXP_IRQ_VBUS_REMOVED)) {
            screen_wake();
            if (settings_get()->vibrate) power_vibrate(VIB_SHORT);
        }
    }
    if (m & (AXP_IRQ_SOC_WARN1 | AXP_IRQ_SOC_WARN2)) {
        ESP_LOGW(TAG, "batterie faible (AXP)");
        power_update();
        ui_on_power();
    }
}

static void handle_notifs(void)
{
    static ancs_notif_t n;     /* 450 o : hors pile */
    while (xQueueReceive(g_notif_queue, &n, 0) == pdTRUE) {
        bool alert = false;
        notif_entry_t *e = ns_add(&n, &alert);
        ESP_LOGI(TAG, "notif [%s] « %s » flags=0x%02x alerte=%d (%d en mémoire)",
                 e->n.app_name, e->n.title, e->n.flags, alert, ns_count());
        if (ui_on_notif(e, alert)) screen_wake();   /* e n'est plus valide après */
    }
}

static bool s_tapping;
static int64_t s_glance_off_us;          /* fin du dernier coup d'œil sans interaction */
uint32_t g_wake_cnt[EV_COUNT];

static void wake_to_pending_or_home(void)
{
    if (!ui_open_pending()) ui_go_home_or_app();   /* dernière notif non vue, sinon cadran (ou app active) */
    screen_wake();
    pmode_on_wake();                     /* nuit automatique : montre reprise en main ? */
}

/* écran allumé : poignet baissé ou montre retournée = éteindre (motion.c).
 * Rallumé aussitôt autrement qu'au poignet : l'extinction n'était pas voulue,
 * on ne recommence pas avant le prochain allumage. */
#define VIEW_PERIOD_US 150000
static int64_t s_view_off_us;            /* dernière extinction par ce geste */
static bool s_wrist_woken;               /* allumé par le poignet */

static bool view_wants_off(void)
{
    static bool s_on, s_watch;
    static int64_t s_start, s_last;
    int64_t now = esp_timer_get_time();
    if (!display_is_on()) {
        if (s_on) { motion_test(false); motion_view_end(); s_on = s_watch = false; }
        return false;
    }
    if (!s_on) {
        s_on = true;
        s_start = s_last = now;
        bool undo = s_view_off_us && now - s_view_off_us < 6000000 && !s_wrist_woken;
        s_wrist_woken = false;
        s_watch = !undo && motion_view_begin();
        return false;
    }
    if (!s_watch || now - s_last < VIEW_PERIOD_US) return false;
    s_last = now;
    view_ev_t e = motion_view_poll(ui_touching());
    if (e == VIEW_NONE) return false;
    bool ring = ui_ringing();
    if (!ring && !ui_wrist_off_ok()) return false;
    if (e == VIEW_LOWERED && (ring || power_vbus())) return false;   /* sonnerie : il faut retourner la montre */
    /* touché ou réveillé par un événement depuis l'allumage, il y a moins de 3 s */
    uint32_t idle = lv_display_get_inactive_time(NULL);
    if (!ring && idle < 3000 && (int64_t)idle * 1000 < now - s_start - 500000) return false;
    ESP_LOGI(TAG, "écran éteint : %s", e == VIEW_FLIPPED ? "montre retournée" : "poignet baissé");
    if (ring) power_vibrate(VIB_NONE);
    s_view_off_us = now;
    return true;
}

/* lever le poignet : coup d'œil (tamisé, bref, CPU au minimum) ou réveil normal */

static void wrist_wake(void)
{
    const settings_t *st = settings_get();
    s_wrist_woken = true;
    if (!st->glance) { wake_to_pending_or_home(); return; }
    if (!ui_open_pending()) ui_go_home_or_app();
    crashlog_mark('I', 1, 0);
    wclock_resync();
    ui_on_wake();
    int lvl = st->glance_pct * 255 / 100;
    display_set_glance((uint8_t)(lvl < 6 ? 6 : lvl));
}

static void handle_event(const app_event_t *ev)
{
    switch (ev->type) {
    case EV_AXP_IRQ:
        handle_axp();
        break;
    case EV_MEDIA:
        ui_on_media();
        break;
    case EV_WIFI:
        if (ev->a == WIFI_EV_RELOAD) wifi_load_cfg();
        netsvc_update();                  /* serveur web, serveur TCP MeshCore */
        ui_on_wifi(ev->a == WIFI_EV_RELOAD);
        break;
    case EV_CALL:
        run_call((app_call_t *)(intptr_t)ev->t);
        break;
    case EV_OTA:
        if (ev->a == OTA_EV_TIMEOUT) { ota_cancel(); break; }
        if (ev->a == OTA_EV_GH_END) { ota_gh_end(); ui_on_ota_gh_end(); break; }
        screen_wake();                    /* garder l'écran sur la progression */
        ui_on_ota(ev->a);
        break;
    case EV_TOUCH_INT:
        if (display_tap_begin()) s_tapping = true;
        break;
    case EV_APP:
        if (ui_on_app_event(ev->a)) screen_wake();   /* alarme d'app : montrer l'app */
        break;
    case EV_NOTIF:
        handle_notifs();
        break;
    case EV_SD:
        ui_sd_event(ev->a);                           /* n'allume pas l'écran */
        break;
    case EV_MESH_ALERT:
        mc_alert_on_event((uint32_t)ev->a, (uint8_t)ev->t);   /* n'allume pas l'écran */
        break;
    case EV_MOTION: {
        /* poignet levé : comme un appui sur le bouton, écran éteint seulement */
        int g = motion_on_irq();
        if (g && !display_is_on() &&
            esp_timer_get_time() - s_glance_off_us > 1500000 &&   /* pas de rallumage en rafale */
            motion_wrist_confirm(settings_get()->wrist_sens, g)) {
            crashlog_mark('W', 0, 0);
            wrist_wake();
        }
        break;
    }
    case EV_NOTIF_REMOVED:
        ui_on_notif_removed((uint32_t)ev->a);
        break;
    case EV_BLE_STATE:
        wifi_ble_changed();               /* light sleep : voir wifi_mgr.c */
        ui_on_ble_state(ev->a);
        break;
    case EV_PASSKEY:
        ui_show_passkey((uint32_t)ev->a);
        screen_wake();
        break;
    case EV_PAIRING_DONE:
        ui_pairing_done(ev->a);
        break;
    case EV_TIME_SYNC: {
        int32_t off = (ev->a != INT32_MIN) ? ev->a : wclock_tz_offset_min();
        wclock_set_tz_offset_min(off);
        wclock_set_utc((time_t)(ev->t - (int64_t)off * 60));
        ui_on_time_changed();
        ESP_LOGI(TAG, "heure synchronisée, fuseau UTC%c%ld:%02ld", off < 0 ? '-' : '+', labs((long)off) / 60, labs((long)off) % 60);
        break;
    }
    default:
        break;
    }
}

static void app_task(void *arg)
{
    ui_on_wake();
    display_set_on(true);
    int64_t last_batt = esp_timer_get_time();

    for (;;) {
        uint32_t wait_ms;
        bool off = view_wants_off();
        if (display_is_on()) {
            display_perf_tick();
            uint32_t next = lv_timer_handler();
            if (display_glance_take_touch()) display_glance_end();   /* toucher en coup d'œil */
            static int64_t s_last_hchk;
            int64_t tn = esp_timer_get_time();
            if (tn - s_last_hchk > 2000000) { s_last_hchk = tn; crashlog_heap_check('t'); }
            bool glance = display_is_glance();
            uint32_t tmo = glance ? settings_get()->glance_s * 1000u : ui_timeout_ms();
            if (off || lv_display_get_inactive_time(NULL) > tmo) {
                crashlog_mark('O', 0, 0);
                if (glance) s_glance_off_us = esp_timer_get_time();
                display_set_on(false);
                ui_go_home_or_app();         /* cadran, ou app active (chrono…) */
                ui_release_idle();
                crashlog_heap_check('o');
                continue;
            }
            wait_ms = (next == LV_NO_TIMER_READY || next > MAX_WAIT_ON_MS) ? MAX_WAIT_ON_MS : next;
            if (wait_ms == 0) wait_ms = 1;
        } else {
            wait_ms = s_tapping ? display_tap_sample_ms() : IDLE_WAIT_OFF_MS;
        }

        app_event_t ev;
        if (xQueueReceive(s_app_q, &ev, pdMS_TO_TICKS(wait_ms)) == pdTRUE) {
            do {
                if (!display_is_on() && ev.type < EV_COUNT) g_wake_cnt[ev.type]++;
                if (ev.type != EV_TOUCH_INT) crashlog_mark('E', ev.type, ev.a);
                handle_event(&ev);
            } while (xQueueReceive(s_app_q, &ev, 0) == pdTRUE);
            if (display_is_on()) crashlog_heap_check('e');
        }

        ota_tick();                       /* validation du firmware après 30 s */
        if (s_tapping) {
            int r = display_tap_poll();
            if (r) s_tapping = false;
            if (r == 1) wake_to_pending_or_home();
        }

        int64_t now = esp_timer_get_time();
        if (now - last_batt >= (display_is_on() ? BATT_PERIOD_ON_US : BATT_PERIOD_OFF_US)) {
            last_batt = now;
            wclock_resync();
            power_update();
            if (wifi_battery_check(power_percent(), power_vbus())) ui_toast(_("Batterie sous 30 % : Wi-Fi coupé"));
            motion_tick();                /* minuit, sauvegarde des pas */
            pmode_tick();                 /* nuit / économie automatiques */
            ble_set_battery((uint8_t)power_percent());
            ui_on_power();
        }
    }
}

#if TW_DIAG_BLE_ONLY
/* Build de diagnostic : BLE + ANCS seuls, sans écran / LVGL / tactile. */
static void app_task_diag(void *arg)
{
    for (;;) {
        app_event_t ev;
        if (xQueueReceive(s_app_q, &ev, pdMS_TO_TICKS(60000)) != pdTRUE) continue;
        switch (ev.type) {
        case EV_AXP_IRQ: if (!TW_DIAG_BARE) power_handle_irq(); break;
        case EV_NOTIF: {
            static ancs_notif_t n;
            while (xQueueReceive(g_notif_queue, &n, 0) == pdTRUE) {
                bool alert;
                notif_entry_t *e = ns_add(&n, &alert);
                ESP_LOGI(TAG, "notif [%s] « %s » alerte=%d", e->n.app_name, e->n.title, alert);
            }
            break;
        }
        case EV_BLE_STATE: ESP_LOGI(TAG, "état BLE %ld", (long)ev.a); break;
        case EV_TIME_SYNC: {
            if (TW_DIAG_BARE) { ESP_LOGI(TAG, "CTS reçu (non appliqué)"); break; }
            int32_t off = (ev.a != INT32_MIN) ? ev.a : wclock_tz_offset_min();
            wclock_set_tz_offset_min(off);
            wclock_set_utc((time_t)(ev.t - (int64_t)off * 60));
            break;
        }
        default: break;
        }
    }
}
#endif

void app_main(void)
{
    sdlog_init();                       /* journal copié pour la carte SD, dès le démarrage */
    boot_app_init();
    sdr_mode_boot();                    /* banc SRAM de la radio : rendu au tas sauf en mode SDR */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ota_boot_check();
    settings_load();
    pmode_init();                       /* mode d'énergie (avant capteur, écran, BLE, MeshCore) */
    sound_set_master(settings_get()->volume, settings_get()->silent);
#if CONFIG_BT_NIMBLE_LOG_LEVEL == 0
    esp_log_level_set("NimBLE", ESP_LOG_DEBUG);   /* build de diagnostic SMP */
#endif

    s_app_q = xQueueCreate(24, sizeof(app_event_t));
    assert(s_app_q);

    ble_diag_boot();                    /* journal BLE gardé après un plantage ; avant power_init
                                         * pour garder un échec du capteur au démarrage */
#if TW_DIAG_BARE
    ESP_LOGW(TAG, "DIAGNOSTIC NU : aucun I2C/AXP/GPIO, BLE seul");
#else
    ESP_ERROR_CHECK(i2c_bus_init());
    ESP_ERROR_CHECK(power_init());
    if (wclock_init() != ESP_OK) ESP_LOGE(TAG, "RTC indisponible");
    sd_init();                          /* carte SD : détection, montage à chaud */
    sdlog_attach();
#endif
    crashlog_init();
    ancs_module_init();
#if !TW_DIAG_BLE_ONLY
    ESP_ERROR_CHECK(display_init());
    ui_init();
    voice_button_init();                /* bouton BOOT : lancer une appli à la voix */
#else
    ESP_LOGW(TAG, "DIAGNOSTIC : BLE seul, écran non initialisé");
#endif

    if (sdr_mode_active()) {
        ESP_LOGW(TAG, "mode SDR : BLE non démarré");
    } else if (settings_get()->ble_enabled && pmode_ble_allowed()) {
        ble_start();
    } else {
        ESP_LOGW(TAG, "mode avion : BLE non démarré");
    }
#if !TW_DIAG_BARE
    gnss_init();                        /* GNSS s'il était allumé */
    mc_alert_init();                    /* avant MeshCore : alertes privé / mention */
    if (settings_get()->meshcore && (pmode_get() != PMODE_NIGHT || settings_get()->night_lora) && mc_start() != ESP_OK) ESP_LOGE(TAG, "MeshCore indisponible");
    if (!sdr_mode_active()) wifi_mgr_init();   /* Wi-Fi global s'il était allumé (sauf batterie faible) */
#endif
    int reopen = boot_app_get();        /* retour dans l'app après ses réglages */
    if (reopen >= 0 && reopen < g_app_count) app_open(g_apps[reopen]);
#if !TW_DIAG_BARE
    ble_set_battery((uint8_t)power_percent());
#endif

    ESP_LOGI(TAG, "tas interne libre %u o (plus grand bloc %u o)",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));

#if TW_DIAG_BLE_ONLY
    xTaskCreatePinnedToCore(app_task_diag, "app", 6144, NULL, 5, NULL, 1);
#else
    xTaskCreatePinnedToCore(app_task, "app", 8192, NULL, 5, NULL, 1);
#endif
}
