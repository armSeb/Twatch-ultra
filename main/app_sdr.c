/*
 * app_sdr.c — « Spectre » : analyseur de spectre et waterfall 2,4 GHz à partir
 * des échantillons I/Q bruts de la radio Wi-Fi de l'ESP32-S3 (voir sdr_rx.c).
 * Reprise améliorée de l'app SDR de la T-Watch 2020.
 *
 * L'app vit en « mode SDR » (sdr_mode.h) : l'ouvrir redémarre la montre sans
 * Bluetooth ni Wi-Fi global, la quitter redémarre en mode normal.
 *
 *   ┌‹ titre ─────────────── [vue] [gain]┐  54 px
 *   │ spectre (trace + maintien de crête) │ 110 px
 *   │ waterfall (la plus récente en haut) │ 230 px   ou vue « Canaux » :
 *   │ graduation des fréquences           │          occupation des canaux
 *   └ marqueur / canal conseillé ─────────┘          Wi-Fi 1 à 13
 *
 * Toucher : marqueur (fréquence, niveau). Appui long (vue bande) : zoom sur le
 * canal touché. Vue zoom : glisser ← → change de canal. Titre : pause.
 * Quitter : « ‹ » ou le bouton (un glissé sur le waterfall ne quitte pas).
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "esp_attr.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "app.h"
#include "ui_kit.h"
#include "i18n.h"
#include "display.h"
#include "sdr_mode.h"
#include "sdr_rx.h"

extern const app_t app_sdr;

#define SDR_X   ((BOARD_LCD_W - SDR_W) / 2)
#define TOP_Y   UI_PAD_Y
#define TOP_H   54
#define SPEC_Y  (TOP_Y + TOP_H)
#define SPEC_H  110
#define WF_Y    (SPEC_Y + SPEC_H)
#define WF_H    230
#define AXIS_Y  (WF_Y + WF_H + 4)
#define INFO_Y  (AXIS_Y + 24)
#define SPAN_DB 48.0f                /* dynamique affichée */
#define ACCENT  0xA855F7

enum { V_BAND = SDR_VIEW_BAND, V_ZOOM = SDR_VIEW_ZOOM, V_CHAN };   /* V_CHAN : captures de la bande */
#define NCH 13

/* modèle (survit à la veille) */
static int   m_view = V_BAND, m_ch = 6, m_gain = 0;
static bool  m_paused, m_started;
static int   m_mark = -1;            /* colonne du marqueur, -1 = aucun */
static float m_floor = -90.0f;       /* bruit de fond estimé (dBFS) */
EXT_RAM_BSS_ATTR static float m_last[SDR_W];
EXT_RAM_BSS_ATTR static float m_peak[SDR_W];
static float m_occ[NCH];             /* puissance moyenne lissée par canal (linéaire) */
static bool  m_have, m_sat;
static esp_timer_handle_t m_boot_t;

/* vue */
static lv_obj_t *v_mline, *v_title, *v_sat, *v_info, *v_view, *v_gain, *v_spec, *v_wf, *v_touch, *v_axis[5], *v_msg;
static lv_obj_t *v_chan, *v_bar[NCH], *v_barl[NCH];
static uint16_t *v_spec_buf, *v_wf_buf;
static lv_timer_t *v_tick;
EXT_RAM_BSS_ATTR static uint16_t s_pal[256];

static int rx_view(void) { return m_view == V_ZOOM ? SDR_VIEW_ZOOM : SDR_VIEW_BAND; }

static uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return lv_color_to_u16(lv_color_make(r, g, b));
}

/* palette « waterfall » : noir → bleu → cyan → jaune → rouge → blanc */
static void palette_init(void)
{
    static const struct { float t; uint8_t r, g, b; } K[] = {
        { 0.00f, 0, 0, 8 }, { 0.20f, 10, 20, 110 }, { 0.42f, 0, 150, 210 },
        { 0.62f, 240, 220, 40 }, { 0.82f, 240, 60, 20 }, { 1.00f, 255, 255, 255 },
    };
    for (int i = 0; i < 256; i++) {
        float t = i / 255.0f;
        int k = 0;
        while (k < 4 && t > K[k + 1].t) k++;
        float u = (t - K[k].t) / (K[k + 1].t - K[k].t);
        s_pal[i] = rgb565((uint8_t)(K[k].r + u * (K[k + 1].r - K[k].r)),
                          (uint8_t)(K[k].g + u * (K[k + 1].g - K[k].g)),
                          (uint8_t)(K[k].b + u * (K[k + 1].b - K[k].b)));
    }
}

static inline int level(float db)
{
    float t = (db - (m_floor - 3.0f)) / SPAN_DB;
    int v = (int)(t * 255.0f);
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

/* ------------------------------------------------------------------ */
/* rendu                                                                */
/* ------------------------------------------------------------------ */
static int cmpf(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

static void track_floor(const float *db)
{
    EXT_RAM_BSS_ATTR static float tmp[SDR_W];
    memcpy(tmp, db, sizeof tmp);
    qsort(tmp, SDR_W, sizeof(float), cmpf);
    float p = tmp[SDR_W / 5];                    /* 20e centile ≈ bruit de fond */
    m_floor = m_have ? m_floor + 0.08f * (p - m_floor) : p;
}

/* nouvelles lignes en haut du waterfall : un seul décalage par lot */
static void wf_push(const sdr_row_t *rows, int n)
{
    if (!v_wf_buf || n <= 0) return;
    if (n > WF_H) n = WF_H;
    memmove(v_wf_buf + SDR_W * n, v_wf_buf, SDR_W * (WF_H - n) * sizeof(uint16_t));
    for (int i = 0; i < n; i++) {               /* rows[n-1] = la plus récente, en haut */
        uint16_t *d = v_wf_buf + SDR_W * (n - 1 - i);
        for (int x = 0; x < SDR_W; x++) d[x] = s_pal[level(rows[i].db[x])];
    }
}

/* occupation des canaux Wi-Fi : puissance moyenne sur ±10 MHz, lissée */
static void occ_update(const float *db)
{
    for (int c = 0; c < NCH; c++) {
        float fc = 2412.0f + 5.0f * c;
        int x0 = (int)sdr_rx_x(SDR_VIEW_BAND, 1, fc - 10.0f), x1 = (int)sdr_rx_x(SDR_VIEW_BAND, 1, fc + 10.0f);
        if (x0 < 0) x0 = 0;
        if (x1 > SDR_W - 1) x1 = SDR_W - 1;
        float s = 0;
        for (int x = x0; x <= x1; x++) s += powf(10.0f, db[x] * 0.1f);
        s /= (x1 - x0 + 1);
        m_occ[c] = m_have && m_occ[c] > 0 ? m_occ[c] + 0.15f * (s - m_occ[c]) : s;
    }
}

static int best_channel(void)
{
    static const int C[3] = { 1, 6, 11 };     /* les seuls canaux sans recouvrement */
    int best = C[0];
    for (int i = 1; i < 3; i++) if (m_occ[C[i] - 1] < m_occ[best - 1]) best = C[i];
    return best;
}

static void chan_draw(void)
{
    if (!v_chan) return;
    int best = m_have ? best_channel() : -1;
    int hmax = SPEC_H + WF_H - 40;
    for (int c = 0; c < NCH; c++) {
        float db = m_have ? 10.0f * log10f(m_occ[c] + 1e-12f) : m_floor;
        float t = (db - m_floor) / 30.0f;      /* 0 = bruit de fond, 1 = +30 dB */
        int h = 6 + (int)((t < 0 ? 0 : t > 1 ? 1 : t) * (hmax - 6));
        lv_obj_set_height(v_bar[c], h);
        lv_obj_set_y(v_bar[c], SPEC_H + WF_H - 34 - h);
        lv_color_t col = c + 1 == best ? C_OK : t > 0.6f ? C_BAD : t > 0.3f ? C_WARN : lv_color_hex(0x0EA5E9);
        lv_obj_set_style_bg_color(v_bar[c], col, 0);
        lv_obj_set_style_text_color(v_barl[c], c + 1 == best ? C_OK : C_FG, 0);
    }
}

static void spec_draw(void)
{
    if (!v_spec_buf) return;
    static uint16_t bg, grid, fill, line, peak, mark;
    if (!bg) {
        bg = rgb565(4, 6, 12); grid = rgb565(28, 32, 42); fill = rgb565(14, 70, 92);
        line = rgb565(94, 234, 212); peak = rgb565(250, 204, 21); mark = rgb565(255, 255, 255);
    }
    for (int i = 0; i < SDR_W * SPEC_H; i++) v_spec_buf[i] = bg;
    /* lignes tous les 12 dB */
    for (int k = 1; k < 4; k++) {
        int y = SPEC_H * k / 4;
        for (int x = 0; x < SDR_W; x += 2) v_spec_buf[y * SDR_W + x] = grid;
    }
    if (m_have) {
        int prev = -1;
        for (int x = 0; x < SDR_W; x++) {
            int y = SPEC_H - 1 - level(m_last[x]) * (SPEC_H - 2) / 255;
            int yp = SPEC_H - 1 - level(m_peak[x]) * (SPEC_H - 2) / 255;
            for (int r = y + 1; r < SPEC_H; r++) v_spec_buf[r * SDR_W + x] = fill;
            int a = prev < 0 ? y : prev, b = y;      /* trace continue */
            if (a > b) { int t = a; a = b; b = t; }
            for (int r = a; r <= b; r++) v_spec_buf[r * SDR_W + x] = line;
            if (yp >= 0 && yp < y) v_spec_buf[yp * SDR_W + x] = peak;
            prev = y;
        }
        if (m_mark >= 0 && m_mark < SDR_W)
            for (int r = 0; r < SPEC_H; r += 2) v_spec_buf[r * SDR_W + m_mark] = mark;
    }
    if (v_mline) {                               /* le marqueur prolongé sur le waterfall */
        if (m_mark >= 0 && m_view != V_CHAN) {
            lv_obj_set_x(v_mline, SDR_X + m_mark);
            lv_obj_remove_flag(v_mline, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(v_mline, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void set_text(lv_obj_t *l, const char *t)
{
    if (l && strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t);
}

static void title_refresh(void)
{
    if (!v_title || !sdr_mode_active()) return;
    char b[64];
    const char *err = sdr_rx_error();
    if (err) snprintf(b, sizeof b, "%s", _("Erreur radio"));
    else if (m_paused) snprintf(b, sizeof b, "%s", _("En pause"));
    else if (m_view == V_BAND) snprintf(b, sizeof b, "2,4 GHz");
    else if (m_view == V_CHAN) snprintf(b, sizeof b, "%s", _("Canaux"));
    else snprintf(b, sizeof b, _("Canal %d"), m_ch);
    set_text(v_title, b);

    /* ligne du bas : marqueur, ou canal conseillé */
    if (m_view == V_CHAN) {
        if (m_have) snprintf(b, sizeof b, _("Canal conseillé : %d"), best_channel());
        else b[0] = 0;
    } else if (m_mark >= 0 && m_have) {
        int f10 = (int)lrintf(sdr_rx_mhz(rx_view(), m_ch, m_mark + 0.5f) * 10.0f);
        snprintf(b, sizeof b, "%d,%d MHz  %d dB", f10 / 10, f10 % 10, (int)lrintf(m_last[m_mark]));
    } else {
        snprintf(b, sizeof b, "%s", m_view == V_BAND ? _("Appui long : zoom") : _("Glisser : canal voisin"));
    }
    set_text(v_info, b);
    lv_obj_set_style_text_color(v_info, (m_mark >= 0 || m_view == V_CHAN) ? C_FG : C_DIM, 0);
    if (m_sat) lv_obj_remove_flag(v_sat, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(v_sat, LV_OBJ_FLAG_HIDDEN);
}

static void axis_refresh(void)
{
    if (!v_axis[0]) return;
    int n = 0;
    char b[24];
    if (m_view == V_BAND) {
        static const int F[] = { 2410, 2430, 2450, 2470 };
        for (; n < 4; n++) {
            snprintf(b, sizeof b, "%d", F[n]);
            lv_label_set_text(v_axis[n], b);
            lv_obj_set_x(v_axis[n], SDR_X + (int)sdr_rx_x(SDR_VIEW_BAND, m_ch, F[n]) - 25);
            lv_obj_remove_flag(v_axis[n], LV_OBJ_FLAG_HIDDEN);
        }
    } else if (m_view == V_ZOOM) {
        int fc = 2407 + 5 * m_ch;
        const int D[] = { -8, -4, 0, 4, 8 };
        for (; n < 5; n++) {
            snprintf(b, sizeof b, "%d", fc + D[n]);
            lv_label_set_text(v_axis[n], b);
            lv_obj_set_x(v_axis[n], SDR_X + (int)sdr_rx_x(SDR_VIEW_ZOOM, m_ch, fc + D[n]) - 25);
            lv_obj_remove_flag(v_axis[n], LV_OBJ_FLAG_HIDDEN);
        }
    }
    for (; n < 5; n++) lv_obj_add_flag(v_axis[n], LV_OBJ_FLAG_HIDDEN);

    bool chan = m_view == V_CHAN;
    if (v_chan) {
        if (chan) lv_obj_remove_flag(v_chan, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(v_chan, LV_OBJ_FLAG_HIDDEN);
    }
    if (v_view) lv_label_set_text(lv_obj_get_child(v_view, 0),
                                  m_view == V_ZOOM ? SYM_MINUS : chan ? SYM_CHART : LV_SYMBOL_LIST);
    if (v_gain) {
        if (m_gain == 0) lv_label_set_text(lv_obj_get_child(v_gain, 0), "AGC");
        else { snprintf(b, sizeof b, "G%d", m_gain); lv_label_set_text(lv_obj_get_child(v_gain, 0), b); }
    }
}

static void reset_view(void)
{
    m_have = false;
    if (v_wf_buf) for (int i = 0; i < SDR_W * WF_H; i++) v_wf_buf[i] = s_pal[0];
    for (int x = 0; x < SDR_W; x++) m_peak[x] = -200.0f;
    memset(m_occ, 0, sizeof m_occ);
    if (v_wf) lv_obj_invalidate(v_wf);
}

static void apply_config(void)
{
    sdr_rx_config(rx_view(), m_ch, m_gain);
    reset_view();
    axis_refresh();
    title_refresh();
    spec_draw();
    chan_draw();
    if (v_spec) lv_obj_invalidate(v_spec);
}

static void tick_cb(lv_timer_t *t)
{
    EXT_RAM_BSS_ATTR static sdr_row_t rows[8];   /* 13 Ko : hors pile, en PSRAM */
    int got = 0;
    bool sat = false;
    while (got < 8 && sdr_rx_pop(&rows[got])) {
        sdr_row_t *r = &rows[got];
        if (r->view != rx_view() || (m_view == V_ZOOM && r->ch != m_ch) || m_paused) continue;
        track_floor(r->db);
        if (m_view == V_CHAN) occ_update(r->db);
        m_have = true;
        memcpy(m_last, r->db, sizeof m_last);
        for (int x = 0; x < SDR_W; x++) {
            m_peak[x] -= 0.4f;                   /* crête qui retombe doucement */
            if (r->db[x] > m_peak[x]) m_peak[x] = r->db[x];
        }
        sat |= r->sat;
        got++;
    }
    if (got) {
        m_sat = sat;
        if (m_view == V_CHAN) {
            chan_draw();
        } else {
            wf_push(rows, got);
            lv_obj_invalidate(v_wf);
        }
        spec_draw();
        lv_obj_invalidate(v_spec);
    }
    title_refresh();
    if (v_msg) {                                 /* cause exacte, pour une photo ou un rapport */
        const char *err = sdr_rx_error();
        if (err) {
            char b[128];
            snprintf(b, sizeof b, "%s\n%s", _("La radio ne répond pas."), err);
            set_text(v_msg, b);
            lv_obj_remove_flag(v_msg, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(v_msg, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

/* ------------------------------------------------------------------ */
/* interaction                                                          */
/* ------------------------------------------------------------------ */
static int touch_x(void)
{
    lv_point_t p;
    lv_indev_t *in = lv_indev_active();
    if (!in) return -1;
    lv_indev_get_point(in, &p);
    int x = p.x - SDR_X;
    return x < 0 ? 0 : x >= SDR_W ? SDR_W - 1 : x;
}

static int chan_at(int x)
{
    float f = sdr_rx_mhz(SDR_VIEW_BAND, m_ch, x + 0.5f);
    int ch = (int)lrintf((f - 2407.0f) / 5.0f);
    return ch < 1 ? 1 : ch > 13 ? 13 : ch;
}

static void tap_cb(lv_event_t *e)
{
    if (m_view == V_CHAN) return;
    int x = touch_x();
    if (x < 0) return;
    m_mark = (m_mark >= 0 && abs(x - m_mark) < 10) ? -1 : x;   /* toucher le marqueur l'enlève */
    spec_draw();
    lv_obj_invalidate(v_spec);
    title_refresh();
}

static void long_cb(lv_event_t *e)
{
    if (m_view == V_ZOOM) return;
    int x = touch_x();
    if (x < 0) return;
    if (m_view == V_CHAN) {                      /* barre touchée : zoom sur ce canal */
        int c = x * NCH / SDR_W + 1;
        m_ch = c < 1 ? 1 : c > 13 ? 13 : c;
    } else {
        m_ch = chan_at(x);
    }
    m_view = V_ZOOM;
    m_mark = -1;
    apply_config();
    lv_indev_wait_release(lv_indev_active());
}

static void gesture_cb(lv_event_t *e)
{
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_dir_t d = lv_indev_get_gesture_dir(in);
    if (m_view == V_ZOOM && (d == LV_DIR_LEFT || d == LV_DIR_RIGHT)) {
        int ch = m_ch + (d == LV_DIR_LEFT ? 1 : -1);
        if (ch >= 1 && ch <= 13) { m_ch = ch; m_mark = -1; apply_config(); }
        lv_indev_wait_release(in);
    }
    /* quitter redémarre la montre : seulement par « ‹ » ou le bouton, jamais
     * par un geste accidentel */
}

/* bouton de vue : bande ⇄ canaux ; en zoom, retour à la bande */
static void view_cb(lv_event_t *e)
{
    m_view = m_view == V_BAND ? V_CHAN : V_BAND;
    m_mark = -1;
    apply_config();
}

static void gain_cb(lv_event_t *e)
{
    m_gain = (m_gain + 1) % SDR_GAIN_LEVELS;
    apply_config();
}

static void pause_cb(lv_event_t *e)
{
    m_paused = !m_paused;
    sdr_rx_pause(m_paused);
    title_refresh();
}

static void back_cb(lv_event_t *e) { app_close(); }

/* ------------------------------------------------------------------ */
/* construction                                                         */
/* ------------------------------------------------------------------ */
static lv_obj_t *top_btn(lv_obj_t *scr, const char *txt, int w, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_button_create(scr);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, 44);
    lv_obj_set_style_radius(b, 22, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, C_CARD, 0);
    lv_obj_set_style_bg_color(b, C_SEL, LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(b, 6);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = ui_label(b, &font_text, C_FG, txt);
    lv_obj_center(l);
    return b;
}

static lv_obj_t *mk_canvas(lv_obj_t *scr, uint16_t **buf, int h, int y)
{
    *buf = heap_caps_malloc(SDR_W * h * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    lv_obj_t *c = lv_canvas_create(scr);
    if (*buf) lv_canvas_set_buffer(c, *buf, SDR_W, h, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(c, SDR_X, y);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
    return c;
}

static int my_index(void)
{
    for (int i = 0; i < g_app_count; i++) if (g_apps[i] == &app_sdr) return i;
    return -1;
}

static void boot_cb(void *arg) { sdr_mode_reboot(true, my_index()); }

static void create_splash(lv_obj_t *scr)
{
    lv_obj_t *ic = ui_label(scr, &font_title, lv_color_hex(ACCENT), SYM_CHART);
    lv_obj_align(ic, LV_ALIGN_CENTER, 0, -90);
    lv_obj_t *t = ui_label(scr, g_ui_pal.title, C_FG, _("Mode SDR"));
    lv_obj_align(t, LV_ALIGN_CENTER, 0, -40);
    lv_obj_t *m = ui_label(scr, &font_text, C_DIM,
                           _("Redémarrage sans Bluetooth pour libérer la radio…"));
    lv_label_set_long_mode(m, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(m, 320);
    lv_obj_set_style_text_align(m, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(m, LV_ALIGN_CENTER, 0, 30);
    lv_obj_t *sp = lv_spinner_create(scr);
    lv_obj_set_size(sp, 44, 44);
    lv_obj_set_style_arc_width(sp, 5, LV_PART_MAIN);
    lv_obj_set_style_arc_width(sp, 5, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(sp, C_OFF, LV_PART_MAIN);
    lv_obj_set_style_arc_color(sp, lv_color_hex(ACCENT), LV_PART_INDICATOR);
    lv_obj_align(sp, LV_ALIGN_CENTER, 0, 120);
}

static void create(lv_obj_t *scr)
{
    if (!sdr_mode_active()) { create_splash(scr); return; }
    ui_bg_solid(scr, lv_color_hex(0x000000));    /* fond noir : le spectre ressort, AMOLED sobre */
    lv_obj_set_style_pad_all(scr, 0, 0);         /* coordonnées de l'écran : la mise en page évite les coins */
    palette_init();

    lv_obj_t *back = lv_button_create(scr);
    lv_obj_remove_style_all(back);
    lv_obj_set_size(back, 56, TOP_H);
    lv_obj_set_pos(back, 34, TOP_Y);
    lv_obj_add_event_cb(back, back_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ar = ui_label(back, &font_title, C_ACC, LV_SYMBOL_LEFT);
    lv_obj_align(ar, LV_ALIGN_CENTER, 0, 0);

    lv_obj_t *tb = lv_button_create(scr);       /* titre : toucher = pause */
    lv_obj_remove_style_all(tb);
    lv_obj_set_size(tb, 150, TOP_H);
    lv_obj_set_pos(tb, 92, TOP_Y);
    lv_obj_add_event_cb(tb, pause_cb, LV_EVENT_CLICKED, NULL);
    v_title = ui_label(tb, &font_text, C_FG, "");
    lv_label_set_long_mode(v_title, LV_LABEL_LONG_DOT);
    lv_obj_set_size(v_title, 150, lv_font_get_line_height(&font_text));
    lv_obj_align(v_title, LV_ALIGN_LEFT_MID, 0, 0);

    v_view = top_btn(scr, LV_SYMBOL_LIST, 56, view_cb);
    lv_obj_set_pos(v_view, 246, TOP_Y + 5);
    v_gain = top_btn(scr, "AGC", 76, gain_cb);
    lv_obj_set_pos(v_gain, 308, TOP_Y + 5);

    v_spec = mk_canvas(scr, &v_spec_buf, SPEC_H, SPEC_Y);
    v_wf = mk_canvas(scr, &v_wf_buf, WF_H, WF_Y);
    v_mline = lv_obj_create(scr);
    lv_obj_remove_style_all(v_mline);
    lv_obj_set_size(v_mline, 1, WF_H);
    lv_obj_set_y(v_mline, WF_Y);
    lv_obj_set_style_bg_color(v_mline, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(v_mline, LV_OPA_50, 0);
    lv_obj_remove_flag(v_mline, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(v_mline, LV_OBJ_FLAG_HIDDEN);

    /* vue « Canaux » : par-dessus spectre et waterfall */
    v_chan = lv_obj_create(scr);
    lv_obj_remove_style_all(v_chan);
    lv_obj_set_size(v_chan, SDR_W, SPEC_H + WF_H);
    lv_obj_set_pos(v_chan, SDR_X, SPEC_Y);
    lv_obj_set_style_bg_color(v_chan, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(v_chan, LV_OPA_COVER, 0);
    lv_obj_remove_flag(v_chan, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    int cw = SDR_W / NCH;
    for (int c = 0; c < NCH; c++) {
        v_bar[c] = lv_obj_create(v_chan);
        lv_obj_remove_style_all(v_bar[c]);
        lv_obj_set_style_bg_opa(v_bar[c], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(v_bar[c], 4, 0);
        lv_obj_set_width(v_bar[c], cw - 8);
        lv_obj_set_x(v_bar[c], c * cw + 4 + (SDR_W - cw * NCH) / 2);
        char b[4];
        snprintf(b, sizeof b, "%d", c + 1);
        v_barl[c] = ui_label(v_chan, &font_text, C_FG, b);
        lv_obj_set_width(v_barl[c], cw);
        lv_obj_set_style_text_align(v_barl[c], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(v_barl[c], c * cw + (SDR_W - cw * NCH) / 2, SPEC_H + WF_H - 30);
    }
    lv_obj_add_flag(v_chan, LV_OBJ_FLAG_HIDDEN);

    /* saturation du convertisseur : baisser le gain */
    v_sat = ui_label(scr, &font_small, lv_color_hex(0xFFFFFF), _("SATURÉ · baisser le gain"));
    lv_obj_set_style_bg_color(v_sat, lv_color_hex(0xB91C1C), 0);
    lv_obj_set_style_bg_opa(v_sat, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(v_sat, 6, 0);
    lv_obj_set_style_radius(v_sat, 4, 0);
    lv_obj_align(v_sat, LV_ALIGN_TOP_MID, 0, SPEC_Y + 4);
    lv_obj_add_flag(v_sat, LV_OBJ_FLAG_HIDDEN);

    /* surface tactile au-dessus du spectre et du waterfall */
    v_touch = lv_obj_create(scr);
    lv_obj_remove_style_all(v_touch);
    lv_obj_set_size(v_touch, SDR_W, SPEC_H + WF_H);
    lv_obj_set_pos(v_touch, SDR_X, SPEC_Y);
    lv_obj_add_flag(v_touch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(v_touch, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(v_touch, tap_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(v_touch, long_cb, LV_EVENT_LONG_PRESSED, NULL);
    lv_obj_add_event_cb(v_touch, gesture_cb, LV_EVENT_GESTURE, NULL);

    for (int i = 0; i < 5; i++) {
        v_axis[i] = ui_label(scr, &font_small, C_DIM, "");
        lv_obj_set_width(v_axis[i], 50);
        lv_obj_set_style_text_align(v_axis[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_y(v_axis[i], AXIS_Y);
    }
    v_info = ui_label(scr, &font_text, C_FG, "");
    lv_obj_set_width(v_info, 320);
    lv_obj_set_style_text_align(v_info, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(v_info, LV_ALIGN_TOP_MID, 0, INFO_Y);

    v_msg = ui_label(scr, &font_text, C_FG, "");
    lv_label_set_long_mode(v_msg, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(v_msg, 330);
    lv_obj_set_style_text_align(v_msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_bg_color(v_msg, lv_color_hex(0x3F1D1D), 0);
    lv_obj_set_style_bg_opa(v_msg, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(v_msg, 12, 0);
    lv_obj_set_style_radius(v_msg, 14, 0);
    lv_obj_center(v_msg);
    lv_obj_add_flag(v_msg, LV_OBJ_FLAG_HIDDEN);

    reset_view();
    axis_refresh();
    title_refresh();
    spec_draw();
    chan_draw();
    v_tick = lv_timer_create(tick_cb, 33, NULL);
    lv_timer_pause(v_tick);
}

static void destroy(void)
{
    if (v_tick) lv_timer_delete(v_tick);
    v_tick = NULL;
    heap_caps_free(v_spec_buf);
    heap_caps_free(v_wf_buf);
    v_spec_buf = v_wf_buf = NULL;
    v_mline = v_title = v_sat = v_info = v_view = v_gain = v_spec = v_wf = v_touch = v_msg = v_chan = NULL;
    memset(v_axis, 0, sizeof v_axis);
    memset(v_bar, 0, sizeof v_bar);
    memset(v_barl, 0, sizeof v_barl);
}

static void on_show(void)
{
    if (!sdr_mode_active()) {
        /* mode normal : courte annonce, puis redémarrage en mode SDR */
        if (!m_boot_t) {
            const esp_timer_create_args_t a = { .callback = boot_cb, .name = "sdr_boot" };
            esp_timer_create(&a, &m_boot_t);
        }
        if (m_boot_t) esp_timer_start_once(m_boot_t, 1200 * 1000);
        return;
    }
    if (!m_started) {
        m_started = sdr_rx_start() == ESP_OK;
        sdr_rx_config(rx_view(), m_ch, m_gain);
        sdr_rx_pause(m_paused);
    }
    if (v_tick) lv_timer_resume(v_tick);
    title_refresh();
}

static void stop_radio(void)
{
    if (v_tick) lv_timer_pause(v_tick);
    if (m_started) { sdr_rx_stop(); m_started = false; }
}

static void on_hide(void)
{
    if (!sdr_mode_active()) {
        if (m_boot_t) esp_timer_stop(m_boot_t);  /* parti avant le redémarrage */
        return;
    }
    stop_radio();                                /* écran éteint, centre de contrôle : radio coupée */
    if (app_leaving_for_good()) sdr_mode_reboot(false, -1);   /* retour au mode normal (Bluetooth) */
}

/* quittée depuis le centre de contrôle sans être réaffichée */
static void on_leave(void)
{
    if (sdr_mode_active()) { stop_radio(); sdr_mode_reboot(false, -1); }
}

const app_t app_sdr = {
    .name = "SDR",
    .icon = SYM_CHART,
    .color = ACCENT,
    .create = create,
    .destroy = destroy,
    .on_show = on_show,
    .on_hide = on_hide,
    .on_leave = on_leave,
    .screen_timeout_ms = 5 * 60 * 1000,
};
