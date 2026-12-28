/*
 * app_talkie.c — « Talkie » : talkie-walkie numérique sur la radio Wi-Fi
 * 2,4 GHz, par ESP-NOW (paquets diffusés à tous, sans réseau ni appairage).
 *
 *   ‹ Talkie
 *     [ − ]   Canal 1   [ + ]      canaux Wi-Fi 1 à 13
 *            Écoute                état : écoute / réception / émission
 *        2412 MHz · −60 dBm
 *        [   🎤  Parler   ]        maintenir pour parler (ou le bouton BOOT)
 *
 * Par défaut la montre écoute ; tant que l'on maintient le bouton, elle
 * émet la voix du micro. La radio Wi-Fi n'émet que des paquets numériques :
 * pas de FM analogique possible, la voix est numérisée.
 *
 * Format compatible avec le talkie ESP-NOW d'atomic14
 * (github.com/atomic14/esp32-walkie-talkie), le plus répandu : diffusion
 * vers FF:FF:FF:FF:FF:FF, PCM 8 bits non signé à 16 kHz (128 = silence),
 * paquets de 250 octets sans en-tête, canal 1 par défaut. Tout appareil
 * qui le fait tourner, réglé sur le même canal, parle avec la montre.
 *
 * Écran éteint, l'écoute continue (app en fond) ; le bouton BOOT émet
 * même écran éteint. Quitter l'app coupe tout. Écouter tient la radio Wi-Fi
 * allumée en permanence : ≈ 60 à 100 mA, l'app est faite pour des sessions.
 *
 * Si le Wi-Fi global est connecté à un réseau, le canal est celui de la
 * box (le pilote ne peut pas en changer) : il est affiché, non réglable.
 */
#include <string.h>
#include <stdio.h>
#include <math.h>
#include "app.h"
#include "ui_kit.h"
#include "i18n.h"
#include "board.h"
#include "sound.h"
#include "power.h"
#include "wifi_mgr.h"
#include "voice.h"
#include "task_psram.h"
#include "talkie.h"
#include "nvs.h"
#include "esp_now.h"
#include "esp_coexist.h"
#include "esp_wifi.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "driver/i2s_pdm.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "talkie";

#define RATE        16000
#define PKT         250                 /* octets = échantillons par paquet (15,6 ms) */
#define RING        16384               /* ≈ 1 s de réception, en PSRAM */
#define PREBUF      2400                /* 150 ms avant de commencer à jouer */
#define CHUNK       256                 /* échantillons joués par écriture */
#define IDLE_CLOSE  30                  /* écritures vides (≈ 0,5 s) avant de couper l'ampli */
#define RX_SHOW_US  600000              /* « Réception » affiché après le dernier paquet */
#define CH_MIN      1
#define CH_MAX      13
#define CH_DEF      1                   /* canal par défaut d'atomic14 */
/* gain automatique par paquet, comme le magnétophone : le micro PDM est
 * très faible (crêtes brutes de quelques centaines), il faut jusqu'à +48 dB */
#define AGC_LIM     28000.0f            /* crête au-dessus : gain baissé aussitôt */
#define AGC_LOW     14000.0f            /* crête en dessous : gain remonté après AGC_HOLD_US */
#define AGC_MAX     251.0f              /* +48 dB */
#define AGC_START   32.0f               /* +30 dB d'entrée : la parole y est */
#define AGC_UP_DBS  6.0f                /* remontée, dB par seconde */
#define AGC_HOLD_US 500000LL

static const uint8_t BCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

typedef enum { T_OFF, T_ON, T_ERR } t_state_t;

static t_state_t s_state;
static const char *s_err;               /* N_() : cause d'échec */
static uint8_t s_ch = CH_DEF;           /* canal voulu (réglage) */
static volatile uint8_t s_ch_cur;       /* canal de la radio (0 = inconnu) */
static volatile bool s_ch_forced;       /* imposé par la connexion Wi-Fi */
static bool s_loaded;

static volatile bool s_quit;
static volatile bool s_task_run;
static TaskHandle_t s_task;
static volatile bool s_ptt_touch;       /* bouton de l'écran maintenu */
static volatile bool s_ptt_boot;        /* bouton BOOT maintenu (relu par la tâche) */
static volatile bool s_tx;              /* émission en cours */
static volatile bool s_mic_fail;

/* réception : anneau en PSRAM rempli par le rappel ESP-NOW (tâche Wi-Fi) */
static uint8_t *s_ring;
static volatile uint32_t s_wr, s_rd;    /* compteurs libres, RING puissance de 2 */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile int64_t s_last_rx_us;
static volatile int8_t s_rssi;
static volatile uint32_t s_rx_pkts, s_tx_pkts;

static lv_obj_t *v_ch, *v_minus, *v_plus, *v_state, *v_info, *v_btn, *v_btn_lbl;
static lv_timer_t *v_tick;
static bool s_shown;

/* ------------------------------------------------------------------ */
static void load(void)
{
    if (s_loaded) return;
    s_loaded = true;
    nvs_handle_t h;
    if (nvs_open("talkie", NVS_READONLY, &h) != ESP_OK) return;
    uint8_t c;
    if (nvs_get_u8(h, "ch", &c) == ESP_OK && c >= CH_MIN && c <= CH_MAX) s_ch = c;
    nvs_close(h);
}

static void save(void)
{
    nvs_handle_t h;
    if (nvs_open("talkie", NVS_READWRITE, &h) != ESP_OK) return;
    uint8_t old = 0;
    if (nvs_get_u8(h, "ch", &old) != ESP_OK || old != s_ch) {
        nvs_set_u8(h, "ch", s_ch);
        nvs_commit(h);
    }
    nvs_close(h);
}

/* ------------------------------------------------------------------ */
/* Radio                                                                */
/* ------------------------------------------------------------------ */
static void recv_cb(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    if (s_tx || len <= 0 || len > PKT || !s_ring) return;
    portENTER_CRITICAL(&s_mux);
    uint32_t used = s_wr - s_rd;
    if (used + (uint32_t)len <= RING) {
        for (int i = 0; i < len; i++) s_ring[(s_wr + i) & (RING - 1)] = data[i];
        s_wr += len;
    }
    portEXIT_CRITICAL(&s_mux);
    s_last_rx_us = esp_timer_get_time();
    if (info && info->rx_ctrl) s_rssi = info->rx_ctrl->rssi;
    s_rx_pkts++;
    TaskHandle_t t = s_task;
    if (t) xTaskNotifyGive(t);
}

static uint32_t ring_avail(void)
{
    portENTER_CRITICAL(&s_mux);
    uint32_t n = s_wr - s_rd;
    portEXIT_CRITICAL(&s_mux);
    return n;
}

static void ring_flush(void)
{
    portENTER_CRITICAL(&s_mux);
    s_rd = s_wr;
    portEXIT_CRITICAL(&s_mux);
}

/* canal de la radio : celui voulu, sauf connexion Wi-Fi (canal de la box) */
static void channel_sync(void)
{
    uint8_t cur = 0;
    wifi_second_chan_t sec;
    if (esp_wifi_get_channel(&cur, &sec) != ESP_OK) cur = 0;
    bool forced = wifi_is_up();
    if (!forced && cur != s_ch) {
        if (esp_wifi_set_channel(s_ch, WIFI_SECOND_CHAN_NONE) == ESP_OK) cur = s_ch;
    }
    s_ch_forced = forced;
    s_ch_cur = cur;
}

/* ------------------------------------------------------------------ */
/* Micro (PDM, I2S0) → paquets                                          */
/* ------------------------------------------------------------------ */
static void mic_pins_idle(void)
{
    const gpio_num_t pins[] = { BOARD_MIC_CLK, BOARD_MIC_DAT };
    for (int i = 0; i < 2; i++) {
        gpio_reset_pin(pins[i]);
        gpio_set_pull_mode(pins[i], GPIO_FLOATING);
        gpio_set_direction(pins[i], GPIO_MODE_DISABLE);
    }
    gpio_set_pull_mode(BOARD_MIC_CLK, GPIO_PULLDOWN_ONLY);
}

static bool ptt_held(void)
{
    if (s_ptt_boot && gpio_get_level(BOARD_BOOT_BTN)) s_ptt_boot = false;
    return (s_ptt_touch || s_ptt_boot) && !s_quit;
}

static void transmit(void)
{
    i2s_chan_handle_t rx = NULL;
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    cc.dma_desc_num = 8;                                /* 8 × 15,6 ms : un gel de 120 ms ne perd rien */
    cc.dma_frame_num = PKT;
    i2s_pdm_rx_config_t pc = {
        .clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(RATE),
        .slot_cfg = I2S_PDM_RX_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = { .clk = BOARD_MIC_CLK, .din = BOARD_MIC_DAT },
    };
    pc.clk_cfg.dn_sample_mode = I2S_PDM_DSR_16S;        /* comme le magnétophone et la voix */
    esp_err_t e = i2s_new_channel(&cc, NULL, &rx);
    if (e == ESP_OK) e = i2s_channel_init_pdm_rx_mode(rx, &pc);
    if (e == ESP_OK) e = i2s_channel_enable(rx);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "micro : %s", esp_err_to_name(e));
        if (rx) i2s_del_channel(rx);
        mic_pins_idle();
        s_mic_fail = true;
        while (ptt_held()) vTaskDelay(pdMS_TO_TICKS(50));
        return;
    }
    s_mic_fail = false;
    s_tx = true;

    int16_t pcm[PKT];
    uint8_t pkt[PKT];
    float x1 = 0, y1 = 0, g = AGC_START, raw_pk = 0;
    const float hp = expf(-2.0f * (float)M_PI * 120.0f / RATE);    /* continu du PDM + souffle grave */
    const float up = powf(10.0f, AGC_UP_DBS * PKT / RATE / 20.0f);
    int64_t calm_since = 0;
    int warm = 4;                                       /* 60 ms : le PDM se stabilise */
    uint32_t sent = 0, lost = 0;
    float y[PKT];
    int read_fail = 0;
    while (ptt_held()) {
        /* un paquet entier, quitte à lire en plusieurs fois ; une lecture
         * manquée (tâche gelée par une écriture en flash…) n'arrête pas
         * l'émission : seul un micro muet 1 s durant est une panne */
        size_t have = 0;
        while (have < sizeof pcm && ptt_held()) {
            size_t got = 0;
            esp_err_t re = i2s_channel_read(rx, (uint8_t *)pcm + have, sizeof pcm - have, &got, 250);   /* en ms, pas en ticks */
            have += got;
            if (re == ESP_OK || got) { read_fail = 0; continue; }
            ESP_LOGW(TAG, "lecture micro : %s", esp_err_to_name(re));
            if (++read_fail >= 4) break;
        }
        if (read_fail >= 4) { s_mic_fail = true; break; }
        if (have < sizeof pcm) break;                   /* bouton relâché en cours de paquet */
        float pk = 0;
        for (int i = 0; i < PKT; i++) {
            float x = pcm[i];
            float v = hp * (y1 + x - x1);
            x1 = x; y1 = v;
            y[i] = v;
            if (fabsf(v) > pk) pk = fabsf(v);
        }
        if (warm > 0) { warm--; continue; }
        if (pk > raw_pk) raw_pk = pk;
        /* gain du paquet, interpolé d'un bout à l'autre (pas de « zip ») */
        int64_t now = esp_timer_get_time();
        float g0 = g;
        if (pk * g > AGC_LIM) { g = AGC_LIM / pk; calm_since = now; }
        else if (pk * g < AGC_LOW && now - calm_since > AGC_HOLD_US) g *= up;
        if (g > AGC_MAX) g = AGC_MAX;
        if (g < 1.0f) g = 1.0f;
        float step = (g - g0) / PKT, gi = g0;
        for (int i = 0; i < PKT; i++) {
            gi += step;
            float v = y[i] * gi;
            /* arrondi au plus proche (le bruit de quantification 8 bits reste centré) */
            int q = (int)lrintf(v / 256.0f) + 128;
            pkt[i] = (uint8_t)(q < 0 ? 0 : q > 255 ? 255 : q);
        }
        /* file ESP-NOW pleine (radio prise par le Bluetooth) : on attend un
         * peu plutôt que de perdre le paquet ; la lecture du micro a du jeu
         * (4 tampons DMA de 15 ms) */
        e = esp_now_send(BCAST, pkt, PKT);
        for (int k = 0; k < 4 && e == ESP_ERR_ESPNOW_NO_MEM; k++) {
            vTaskDelay(pdMS_TO_TICKS(2));
            e = esp_now_send(BCAST, pkt, PKT);
        }
        if (e == ESP_OK) { sent++; s_tx_pkts++; }
        else lost++;
    }
    ESP_LOGI(TAG, "émission : %lu paquets envoyés, %lu perdus, crête brute %.0f, gain %.0f dB",
             (unsigned long)sent, (unsigned long)lost, raw_pk, 20.0f * log10f(g));
    i2s_channel_disable(rx);
    i2s_del_channel(rx);
    mic_pins_idle();
    vTaskDelay(pdMS_TO_TICKS(20));                      /* derniers paquets partis */
    s_tx = false;
    ring_flush();
}

/* ------------------------------------------------------------------ */
/* Tâche : lecture de l'anneau sur le haut-parleur, émission sur PTT     */
/* ------------------------------------------------------------------ */
static void talk_task(void *arg)
{
    bool open = false, playing = false;
    int idle = 0;
    int64_t next_sync = 0;
    int16_t buf[CHUNK];
    uint8_t raw[CHUNK];
    while (!s_quit) {
        int64_t now = esp_timer_get_time();
        if (now >= next_sync) { channel_sync(); next_sync = now + 1000000; }

        if (ptt_held()) {
            if (open) { sound_stream_write(NULL, CHUNK, 0); sound_stream_close(); open = false; }
            playing = false;
            transmit();
            continue;
        }

        uint32_t n = ring_avail();
        if (!playing && n >= PREBUF) { playing = true; idle = 0; }
        if (playing && !open) open = sound_stream_open(RATE) == ESP_OK;
        if (!playing) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
            continue;
        }
        if (n >= CHUNK) {
            portENTER_CRITICAL(&s_mux);
            for (int i = 0; i < CHUNK; i++) raw[i] = s_ring[(s_rd + i) & (RING - 1)];
            s_rd += CHUNK;
            portEXIT_CRITICAL(&s_mux);
            for (int i = 0; i < CHUNK; i++) buf[i] = (int16_t)(((int)raw[i] - 128) << 8);
            idle = 0;
            if (open) sound_stream_write(buf, CHUNK, 4096);
            else vTaskDelay(pdMS_TO_TICKS(CHUNK * 1000 / RATE));
        } else {
            /* trou ou fin de parole : silence au rythme du son, puis ampli coupé */
            if (open) sound_stream_write(NULL, CHUNK, 0);
            else vTaskDelay(pdMS_TO_TICKS(CHUNK * 1000 / RATE));
            if (++idle >= IDLE_CLOSE) {
                if (open) sound_stream_close();
                open = false;
                playing = false;
                ring_flush();
            }
        }
    }
    if (open) { sound_stream_write(NULL, CHUNK, 0); sound_stream_close(); }
    s_task = NULL;
    s_task_run = false;
    task_psram_exit();
}

/* ------------------------------------------------------------------ */
/* Marche / arrêt (tâche app)                                           */
/* ------------------------------------------------------------------ */
static void talk_fail(const char *why)
{
    s_state = T_ERR;
    s_err = why;
}

static void talk_stop(void)
{
    if (s_state != T_ON) { if (s_state == T_ERR) s_state = T_OFF; return; }
    s_quit = true;
    s_ptt_touch = s_ptt_boot = false;
    TaskHandle_t t = s_task;
    if (t) xTaskNotifyGive(t);
    for (int i = 0; i < 100 && s_task_run; i++) vTaskDelay(pdMS_TO_TICKS(10));
    esp_now_unregister_recv_cb();
    esp_now_deinit();
    esp_coex_preference_set(ESP_COEX_PREFER_BALANCE);
    wifi_release(WIFI_HOLD_TALK);
    power_hold_nosleep(false);
    if (!s_task_run) {                                  /* tâche finie : l'anneau n'est plus lu */
        heap_caps_free(s_ring);
        s_ring = NULL;
    }
    s_state = T_OFF;
}

static void talk_start(void)
{
    if (s_state == T_ON) return;
    s_err = NULL;
    if (s_task_run) { talk_fail(N_("Occupé, réessayer")); return; }
    if (!s_ring) s_ring = heap_caps_malloc(RING, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_ring) { talk_fail(N_("Mémoire insuffisante")); return; }
    s_wr = s_rd = 0;
    s_last_rx_us = 0;
    s_rx_pkts = s_tx_pkts = 0;
    s_mic_fail = false;
    esp_err_t e = wifi_acquire(WIFI_HOLD_TALK, WIFI_ACQ_PAUSE_BLE | WIFI_ACQ_PERF);
    if (e != ESP_OK) {
        talk_fail(e == ESP_ERR_NO_MEM ? N_("Mémoire insuffisante") : N_("Wi-Fi indisponible"));
        return;
    }
    channel_sync();
    e = esp_now_init();
    if (e == ESP_OK) e = esp_now_register_recv_cb(recv_cb);
    if (e == ESP_OK && !esp_now_is_peer_exist(BCAST)) {
        esp_now_peer_info_t p = { 0 };
        memcpy(p.peer_addr, BCAST, 6);
        p.ifidx = WIFI_IF_STA;
        e = esp_now_add_peer(&p);
    }
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "ESP-NOW : %s", esp_err_to_name(e));
        esp_now_deinit();
        wifi_release(WIFI_HOLD_TALK);
        talk_fail(N_("Erreur Wi-Fi"));
        return;
    }
    power_hold_nosleep(true);                           /* l'horloge I2S et la radio tournent */
    /* avec le Bluetooth : plus de créneaux radio pour le Wi-Fi, sinon la
     * file ESP-NOW déborde et la voix arrive hachée */
    esp_coex_preference_set(ESP_COEX_PREFER_WIFI);
    s_quit = false;
    s_task_run = true;
    if (task_psram(talk_task, "talkie", 6144, NULL, 6, &s_task, 1) != pdPASS) {
        s_task_run = false;
        s_task = NULL;
        s_state = T_ON;
        talk_stop();
        talk_fail(N_("Mémoire insuffisante"));
        return;
    }
    s_state = T_ON;
    ESP_LOGI(TAG, "écoute canal %u", s_ch_cur);
}

bool talkie_tx_busy(void) { return s_tx || s_ptt_touch || s_ptt_boot; }

/* bouton BOOT (voice.c → app_voice) : true = pris pour parler */
bool talkie_boot_ptt(void)
{
    if (s_state != T_ON) return false;
    voice_button_rearm();                               /* réarmé une fois relâché */
    s_ptt_boot = true;
    TaskHandle_t t = s_task;
    if (t) xTaskNotifyGive(t);
    return true;
}

/* ------------------------------------------------------------------ */
/* Vue                                                                  */
/* ------------------------------------------------------------------ */
static void btn_look(bool tx)
{
    if (!v_btn) return;
    lv_obj_set_style_bg_color(v_btn, tx ? C_BAD : C_ACC, 0);
    lv_obj_set_style_text_color(v_btn_lbl, tx ? lv_color_white() : C_ON_ACC, 0);
}

static void refresh(void)
{
    if (!v_ch) return;
    char b[48];
    uint8_t ch = s_ch_forced && s_ch_cur ? s_ch_cur : s_ch;
    snprintf(b, sizeof b, _("Canal %u"), (unsigned)ch);
    lv_label_set_text(v_ch, b);
    bool lock = s_ch_forced;
    lv_obj_set_state(v_minus, LV_STATE_DISABLED, lock || ch <= CH_MIN);
    lv_obj_set_state(v_plus, LV_STATE_DISABLED, lock || ch >= CH_MAX);

    int64_t now = esp_timer_get_time();
    bool rx = s_state == T_ON && s_last_rx_us && now - s_last_rx_us < RX_SHOW_US;
    const char *st;
    lv_color_t col = C_FG;
    if (s_state == T_ERR) { st = _(s_err ? s_err : "Erreur Wi-Fi"); col = C_BAD; }
    else if (s_state != T_ON) st = _("Arrêté");
    else if (s_mic_fail) { st = _("Micro indisponible"); col = C_BAD; }
    else if (s_tx) { st = _("Émission"); col = C_BAD; }
    else if (rx) { st = _("Réception"); col = C_OK; }
    else st = _("Écoute");
    lv_label_set_text(v_state, st);
    lv_obj_set_style_text_color(v_state, col, 0);

    int mhz = 2407 + 5 * ch;
    if (lock) strlcpy(b, _("Canal du Wi-Fi connecté"), sizeof b);
    else if (rx) snprintf(b, sizeof b, "%d MHz · %d dBm", mhz, s_rssi);
    else snprintf(b, sizeof b, "%d MHz", mhz);
    lv_label_set_text(v_info, b);
    btn_look(s_tx || s_ptt_touch);
}

#define PTT_REL_US 400000                               /* doigt levé depuis 0,4 s : fin d'émission */

static void tick_cb(lv_timer_t *t)
{
    static int64_t rel_since;
    if (s_ptt_touch) {
        bool down = false;
        for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in))
            if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER && lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED) down = true;
        int64_t now = esp_timer_get_time();
        if (down) rel_since = 0;
        else if (!rel_since) rel_since = now;
        else if (now - rel_since >= PTT_REL_US) { s_ptt_touch = false; rel_since = 0; refresh(); }
    } else {
        rel_since = 0;
    }
    static int n;
    if (++n % 4 == 0) refresh();                        /* 50 ms pour le doigt, 200 ms pour l'affichage */
}

static void set_channel(int dir)
{
    int c = s_ch + dir;
    if (c < CH_MIN || c > CH_MAX || s_ch_forced) return;
    s_ch = (uint8_t)c;
    if (s_state == T_ON) channel_sync();
    refresh();
}

static void minus_cb(lv_event_t *e) { set_channel(-1); }
static void plus_cb(lv_event_t *e)  { set_channel(+1); }

static void ptt_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) {
        if (s_state != T_ON) { talk_start(); refresh(); if (s_state != T_ON) return; }
        s_ptt_touch = true;
        TaskHandle_t t = s_task;
        if (t) xTaskNotifyGive(t);
    }
    /* RELEASED / PRESS_LOST n'arrêtent pas l'émission : un doigt immobile
     * n'est plus signalé par le CST9217 et LVGL croit à un relâchement
     * (émission hachée toutes les secondes). tick_cb arrête quand le doigt
     * est levé depuis PTT_REL_US. */
    refresh();
}

static lv_obj_t *side_btn(lv_obj_t *scr, const char *sym, lv_event_cb_t cb, int x, int y)
{
    lv_obj_t *b = lv_button_create(scr);
    lv_obj_set_size(b, S(52), S(52));
    lv_obj_align(b, LV_ALIGN_TOP_MID, x, y);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_bg_color(b, C_OFF, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    ui_bubble(b);
    lv_obj_t *l = ui_label(b, &font_title, C_FG, sym);
    lv_obj_center(l);
    return b;
}

static void create(lv_obj_t *scr)
{
    load();
    int y = ui_header(scr, "Talkie");

    v_minus = side_btn(scr, SYM_MINUS, minus_cb, -S(88), y + S(4));
    v_plus = side_btn(scr, SYM_PLUS, plus_cb, S(88), y + S(4));
    v_ch = ui_label(scr, &font_title, C_FG, "");
    lv_obj_align(v_ch, LV_ALIGN_TOP_MID, 0, y + S(16));

    v_state = ui_label(scr, &font_title, C_FG, "");
    lv_obj_align(v_state, LV_ALIGN_TOP_MID, 0, y + S(70));
    v_info = ui_label(scr, &font_text, C_DIM, "");
    lv_obj_align(v_info, LV_ALIGN_TOP_MID, 0, y + S(100));

    v_btn = lv_button_create(scr);
    lv_obj_set_size(v_btn, S(180), S(64));
    lv_obj_align(v_btn, LV_ALIGN_BOTTOM_MID, 0, -S(12));
    lv_obj_set_style_radius(v_btn, S(32), 0);
    lv_obj_set_style_shadow_width(v_btn, 0, 0);
    v_btn_lbl = ui_label(v_btn, &font_title, C_ON_ACC, "");
    lv_label_set_text_fmt(v_btn_lbl, SYM_MIC "  %s", _("Parler"));
    lv_obj_center(v_btn_lbl);
    lv_obj_add_event_cb(v_btn, ptt_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(v_btn, ptt_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(v_btn, ptt_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_remove_flag(v_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);   /* pas de geste de retour en parlant */
    lv_obj_remove_flag(v_btn, LV_OBJ_FLAG_SCROLL_CHAIN);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);         /* un glissé ne vole pas l'appui */

    talk_start();
    refresh();
}

static void destroy(void)
{
    if (v_tick) { lv_timer_delete(v_tick); v_tick = NULL; }
    talk_stop();
    save();
    v_ch = v_minus = v_plus = v_state = v_info = v_btn = v_btn_lbl = NULL;
    s_shown = false;
}

static void on_show(void)
{
    s_shown = true;
    if (s_state == T_OFF) talk_start();
    if (!v_tick) v_tick = lv_timer_create(tick_cb, 50, NULL);
    refresh();
}

static void on_hide(void)
{
    s_shown = false;
    s_ptt_touch = false;
    if (v_tick) { lv_timer_delete(v_tick); v_tick = NULL; }
    if (app_leaving_for_good()) talk_stop();            /* écran éteint : l'écoute continue */
    save();
}

static void on_leave(void) { talk_stop(); }

static bool running(void) { return s_state == T_ON; }

const app_t app_talkie = {
    .name = "Talkie",
    .icon = SYM_PODCAST,
    .color = 0xF97316,
    .create = create,
    .destroy = destroy,
    .on_show = on_show,
    .on_hide = on_hide,
    .on_leave = on_leave,
    .busy = running,
    .background = running,
    .screen_timeout_ms = 60 * 1000,
};
