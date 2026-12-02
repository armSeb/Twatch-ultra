/*
 * app_mod.c — Modules : lecteur de musiques « tracker » (.mod, .xm, .s3m,
 * .it) rangées dans le dossier MODS de la carte SD (moteur : modplayer.c).
 *
 *   Lecteur                                  Liste (à gauche du lecteur)
 *     Titre du module (défile)                 ‹ Modules
 *     3 / 12 · XM · 8 canaux                   ♪ Titre du module
 *   ┌───────────────────────────┐                 fichier.xm
 *   │  visuel (toucher : suivant)│               Titre…
 *   │  canaux · spectre · motif  │
 *   └───────────────────────────┘
 *     nom de l'instrument frappé
 *     1:23  ━━━━━━━━━━━━━━  4:05
 *   [🔁]  [⏮]  ( ⏯ )  [⏭]  [≡]
 *
 * Visuels : un VU par canal (pic à chaque note, retombée), un spectre
 * (FFT 512 points, bandes logarithmiques, en miroir) et la vue motif façon
 * tracker (4 canaux, la ligne jouée au milieu). Tous dessinés par un seul
 * objet (DRAW_MAIN), découpés à la bande de rendu, 30 images/s.
 *
 * La lecture continue écran éteint et après avoir quitté l'app ; on la
 * retrouve en rouvrant l'app.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "app.h"
#include "ui_kit.h"
#include "src/misc/lv_area_private.h"
#include "i18n.h"
#include "modplayer.h"
#include "sdcard.h"
#include "esp_heap_caps.h"

extern const app_t app_mod;

#define C_MOD    lv_color_hex(0xA855F7)
#define VIZ_Y    76
#define VIZ_H    226
#define FRAME_MS 33
#define SLIDE_MS 220
#define NBANDS   24
#define PAT_ROWS 7                            /* lignes montrées (≤ MP_PAT_ROWS) */

enum { VIZ_CHANNELS, VIZ_SPECTRUM, VIZ_PATTERN, VIZ_N };

/* modèle */
static int m_viz = VIZ_CHANNELS;
static mp_err_t m_err_seen = MP_OK;
static mp_status_t m_st;                      /* dernière copie de l'état */
static uint32_t m_ins_seq;
static float m_lvl[MP_VIS_CH], m_pk[MP_VIS_CH];
static uint8_t m_pk_hold[MP_VIS_CH];
static float m_band[NBANDS], m_bpk[NBANDS];
static float *m_fft;                          /* PSRAM : re/im 512 + fenêtre 512 + cos/sin 256 */
static int m_list_n = -2;                     /* -2 : pas encore lue */

/* vue */
static lv_obj_t *v_title, *v_sub, *v_viz, *v_ins, *v_pos, *v_len, *v_bar;
static lv_obj_t *v_play, *v_mode;
static lv_obj_t *v_list, *v_list_col;
static lv_timer_t *v_tmr;
static uint32_t v_ins_until;                  /* lv_tick du moment où l'instrument s'efface */
static int v_slow;                            /* textes rafraîchis une image sur 8 */

static const char *const FMT_NAME[] = { "MOD", "XM", "S3M", "IT" };

static void set_text(lv_obj_t *l, const char *t)
{
    if (l && strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t);
}

static void fmt_time(char *b, size_t n, uint32_t ms)
{
    uint32_t s = ms / 1000;
    snprintf(b, n, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

static const char *err_text(mp_err_t e)
{
    switch (e) {
    case MP_ERR_NO_SD:   return _("Pas de carte SD");
    case MP_ERR_READ:    return _("Lecture du fichier impossible");
    case MP_ERR_TOO_BIG: return _("Module trop gros pour la mémoire");
    case MP_ERR_FORMAT:  return _("Module illisible");
    case MP_ERR_MEM:     return _("Mémoire insuffisante");
    case MP_ERR_AUDIO:   return _("Haut-parleur occupé (radio…)");
    default:             return "";
    }
}

static const char *mode_icon(mp_mode_t m)
{
    switch (m) {
    case MP_REPEAT_ONE: return "\xF0\x9F\x94\x82";   /* 🔂 */
    case MP_SHUFFLE:    return "\xF0\x9F\x94\x80";   /* 🔀 */
    default:            return "\xF0\x9F\x94\x81";   /* 🔁 */
    }
}

static void slide(lv_obj_t *o, int32_t from, int32_t to, lv_anim_completed_cb_t done)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, (lv_anim_exec_xcb_t)lv_obj_set_x);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, SLIDE_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    if (done) lv_anim_set_completed_cb(&a, done);
    lv_anim_start(&a);
}

/* ------------------------------------------------------------------ */
/* Spectre                                                              */
/* ------------------------------------------------------------------ */
#define FFT_N 512

static bool fft_init(void)
{
    if (m_fft) return true;
    m_fft = heap_caps_malloc((2 * FFT_N + FFT_N + FFT_N) * sizeof(float), MALLOC_CAP_SPIRAM);
    if (!m_fft) return false;
    float *win = m_fft + 2 * FFT_N, *tw = win + FFT_N;
    for (int i = 0; i < FFT_N; i++) win[i] = 0.5f - 0.5f * cosf(2 * (float)M_PI * i / (FFT_N - 1));
    for (int i = 0; i < FFT_N / 2; i++) {
        tw[2 * i] = cosf(2 * (float)M_PI * i / FFT_N);
        tw[2 * i + 1] = -sinf(2 * (float)M_PI * i / FFT_N);
    }
    return true;
}

/* FFT complexe radix 2 sur place (re, im entrelacés) */
static void fft_run(float *x, const float *tw)
{
    for (int i = 1, j = 0; i < FFT_N; i++) {
        int bit = FFT_N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = x[2 * i]; x[2 * i] = x[2 * j]; x[2 * j] = t;
            t = x[2 * i + 1]; x[2 * i + 1] = x[2 * j + 1]; x[2 * j + 1] = t;
        }
    }
    for (int len = 2; len <= FFT_N; len <<= 1) {
        int step = FFT_N / len;
        for (int i = 0; i < FFT_N; i += len)
            for (int k = 0; k < len / 2; k++) {
                float wr = tw[2 * k * step], wi = tw[2 * k * step + 1];
                float *a = &x[2 * (i + k)], *b = &x[2 * (i + k + len / 2)];
                float br = b[0] * wr - b[1] * wi, bi = b[0] * wi + b[1] * wr;
                b[0] = a[0] - br; b[1] = a[1] - bi;
                a[0] += br; a[1] += bi;
            }
    }
}

static void spectrum_update(bool playing)
{
    if (!playing || !fft_init()) {
        for (int b = 0; b < NBANDS; b++) m_band[b] *= 0.8f;
        return;
    }
    static int16_t pcm[MP_SCOPE_N];
    mp_scope(pcm);
    float *x = m_fft, *win = m_fft + 2 * FFT_N, *tw = win + FFT_N;
    for (int i = 0; i < FFT_N; i++) { x[2 * i] = pcm[i] * win[i]; x[2 * i + 1] = 0; }
    fft_run(x, tw);
    /* bandes logarithmiques de 80 Hz à 12 kHz (casiers de 62,5 Hz) */
    const float f0 = 80, f1 = 12000, hz = (float)MP_RATE / FFT_N;
    for (int b = 0; b < NBANDS; b++) {
        int k0 = (int)(f0 * powf(f1 / f0, (float)b / NBANDS) / hz);
        int k1 = (int)(f0 * powf(f1 / f0, (float)(b + 1) / NBANDS) / hz);
        if (k1 <= k0) k1 = k0 + 1;
        float e = 0;
        for (int k = k0; k < k1 && k < FFT_N / 2; k++) {
            float m = x[2 * k] * x[2 * k] + x[2 * k + 1] * x[2 * k + 1];
            if (m > e) e = m;
        }
        /* pleine échelle (sinus 0 dBFS, fenêtre de Hann) ≈ (32768·N/4)² */
        float db = 10 * log10f(e / (4194304.0f * 4194304.0f) + 1e-12f);
        float v = (db + 66) / 60;
        v = v < 0 ? 0 : v > 1 ? 1 : v;
        m_band[b] = v > m_band[b] ? v : m_band[b] * 0.82f + v * 0.18f;
    }
}

/* ------------------------------------------------------------------ */
/* Dessin                                                               */
/* ------------------------------------------------------------------ */
static bool visible(lv_layer_t *layer, const lv_area_t *a)
{
    lv_area_t r;
    return lv_area_intersect(&r, a, &layer->_clip_area);
}

static void bar(lv_layer_t *layer, int x1, int y1, int x2, int y2, lv_color_t top, lv_color_t bot, int radius)
{
    lv_area_t a = { x1, y1, x2, y2 };
    if (x2 < x1 || y2 < y1 || !visible(layer, &a)) return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = radius;
    d.bg_color = top;
    if (!lv_color_eq(top, bot)) {
        d.bg_grad.dir = LV_GRAD_DIR_VER;
        d.bg_grad.stops_count = 2;
        d.bg_grad.stops[0].color = top;
        d.bg_grad.stops[0].frac = 0;
        d.bg_grad.stops[0].opa = LV_OPA_COVER;
        d.bg_grad.stops[1].color = bot;
        d.bg_grad.stops[1].frac = 255;
        d.bg_grad.stops[1].opa = LV_OPA_COVER;
    }
    lv_draw_rect(layer, &d, &a);
}

/* teinte par canal : du cyan au violet puis au rose */
static lv_color_t ch_color(int c, int n, uint8_t light)
{
    int h = n > 1 ? 185 + c * 140 / (n - 1) : 200;
    return lv_color_hsv_to_rgb(h % 360, 75, light);
}

static void draw_channels(lv_layer_t *layer, const lv_area_t *o)
{
    int n = m_st.chn < MP_VIS_CH ? m_st.chn : MP_VIS_CH;
    if (n <= 0) return;
    int w = lv_area_get_width(o), h = lv_area_get_height(o);
    int gap = n <= 8 ? 8 : n <= 16 ? 4 : 2;
    int bw = (w - (n - 1) * gap) / n;
    int x = o->x1 + (w - (bw * n + gap * (n - 1))) / 2;
    int r = bw >= 16 ? 6 : bw >= 8 ? 3 : 0;
    for (int c = 0; c < n; c++, x += bw + gap) {
        bar(layer, x, o->y1, x + bw - 1, o->y2, C_CARD, C_CARD, r);          /* rail */
        int bh = (int)(m_lvl[c] * h);
        if (bh > 1) bar(layer, x, o->y2 - bh + 1, x + bw - 1, o->y2, ch_color(c, n, 100), ch_color(c, n, 45), r);
        int py = o->y2 - (int)(m_pk[c] * h);
        if (m_pk[c] > 0.02f) bar(layer, x, py - 3, x + bw - 1, py, C_FG, C_FG, 0);
    }
}

static void draw_spectrum(lv_layer_t *layer, const lv_area_t *o)
{
    int w = lv_area_get_width(o), h = lv_area_get_height(o);
    int mid = o->y1 + h / 2;
    int gap = 4, bw = (w - (NBANDS - 1) * gap) / NBANDS;
    int x = o->x1 + (w - (bw * NBANDS + gap * (NBANDS - 1))) / 2;
    for (int b = 0; b < NBANDS; b++, x += bw + gap) {
        lv_color_t hi = lv_color_hsv_to_rgb((330 + b * 70 / NBANDS) % 360, 80, 100);
        lv_color_t lo = lv_color_hsv_to_rgb((330 + b * 70 / NBANDS) % 360, 85, 40);
        int bh = (int)(m_band[b] * (h / 2 - 4));
        if (bh < 2) bh = 2;
        bar(layer, x, mid - bh, x + bw - 1, mid - 1, hi, lo, 0);      /* en haut */
        bar(layer, x, mid + 1, x + bw - 1, mid + bh / 2, lo, C_BG, 0);  /* reflet */
        int py = mid - (int)(m_bpk[b] * (h / 2 - 4));
        if (m_bpk[b] > 0.03f) bar(layer, x, py - 3, x + bw - 1, py - 1, C_FG, C_FG, 0);
    }
}

static void note_name(char *b, uint8_t n)
{
    static const char *const NN[] = { "C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-" };
    if (n == 0) strcpy(b, "\xC2\xB7\xC2\xB7\xC2\xB7");             /* ··· */
    else if (n >= 0x80) strcpy(b, "off");
    else snprintf(b, 8, "%s%d", NN[(n - 1) % 12], ((n - 1) / 12) % 10);
}

static void draw_pattern(lv_layer_t *layer, const lv_area_t *o)
{
    int w = lv_area_get_width(o), h = lv_area_get_height(o);
    int rh = h / PAT_ROWS;
    int y0 = o->y1 + (h - rh * PAT_ROWS) / 2;
    int nch = m_st.chn < MP_PAT_CH ? m_st.chn : MP_PAT_CH;
    if (nch <= 0) return;
    const int numw = 46;
    int cw = (w - numw) / nch;
    /* ligne jouée */
    int cy = y0 + rh * (PAT_ROWS / 2);
    bar(layer, o->x1, cy, o->x2, cy + rh - 1, C_CARD, C_CARD, 8);

    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = &font_text;
    d.align = LV_TEXT_ALIGN_CENTER;
    int off = MP_PAT_ROWS / 2 - PAT_ROWS / 2;
    for (int r = 0; r < PAT_ROWS; r++) {
        const mp_cell_t *row = m_st.pat[r + off];
        if (row[0].note == 0xFF) continue;                      /* hors du motif */
        int y = y0 + r * rh + (rh - font_text.line_height) / 2;
        bool cur = r == PAT_ROWS / 2;
        char b[12];
        snprintf(b, sizeof b, "%02d", (m_st.row - PAT_ROWS / 2 + r) % 100);
        lv_area_t a = { o->x1, y, o->x1 + numw - 1, y + font_text.line_height - 1 };
        if (visible(layer, &a)) {
            d.color = cur ? C_FG : C_OFF;
            d.text = b;
            d.text_local = 1;
            lv_draw_label(layer, &d, &a);
        }
        for (int c = 0; c < nch; c++) {
            lv_area_t ca = { o->x1 + numw + c * cw, y, o->x1 + numw + (c + 1) * cw - 1, y + font_text.line_height - 1 };
            if (!visible(layer, &ca)) continue;
            note_name(b, row[c].note);
            d.color = row[c].note ? (cur ? ch_color(c, nch, 100) : ch_color(c, nch, 70)) : C_OFF;
            d.text = b;
            d.text_local = 1;
            lv_draw_label(layer, &d, &ca);
        }
    }
}

static void viz_draw_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t o;
    lv_obj_get_coords(lv_event_get_target(e), &o);
    if (!visible(layer, &o)) return;
    if (m_st.state == MP_STOPPED || m_st.state == MP_LOADING) {
        if (m_st.state == MP_LOADING) {
            lv_draw_label_dsc_t d;
            lv_draw_label_dsc_init(&d);
            d.font = &font_text;
            d.color = C_DIM;
            d.align = LV_TEXT_ALIGN_CENTER;
            d.text = _("Chargement…");
            lv_area_t a = { o.x1, o.y1 + lv_area_get_height(&o) / 2 - 14, o.x2, o.y1 + lv_area_get_height(&o) / 2 + 14 };
            lv_draw_label(layer, &d, &a);
        }
        return;
    }
    if (m_viz == VIZ_CHANNELS) draw_channels(layer, &o);
    else if (m_viz == VIZ_SPECTRUM) draw_spectrum(layer, &o);
    else draw_pattern(layer, &o);
}

/* ------------------------------------------------------------------ */
/* Lecteur                                                              */
/* ------------------------------------------------------------------ */
static void refresh_texts(void)
{
    if (!v_title) return;
    char b[64], l[16];
    bool on = m_st.state != MP_STOPPED;
    const mp_file_t *f = on ? mp_file(m_st.idx) : NULL;
    set_text(v_title, on ? m_st.title : _("Modules"));
    if (on && f) {
        if (m_st.chn) snprintf(b, sizeof b, "%d / %d · %s · %d %s", m_st.idx + 1, mp_count(), FMT_NAME[m_st.fmt & 3],
                               m_st.chn, _("canaux"));
        else snprintf(b, sizeof b, "%d / %d · %s", m_st.idx + 1, mp_count(), FMT_NAME[m_st.fmt & 3]);
    } else strlcpy(b, _("Choisir un module dans la liste"), sizeof b);
    set_text(v_sub, b);
    fmt_time(b, sizeof b, on ? m_st.time_ms : 0);
    set_text(v_pos, b);
    fmt_time(l, sizeof l, on ? m_st.total_ms : 0);
    set_text(v_len, l);
    int prog = on && m_st.total_ms ? (int)((uint64_t)m_st.time_ms * 1000 / m_st.total_ms) : 0;
    lv_bar_set_value(v_bar, prog > 1000 ? 1000 : prog, LV_ANIM_OFF);
    set_text(lv_obj_get_child(v_play, 0), m_st.state == MP_PLAYING || m_st.state == MP_LOADING ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    set_text(lv_obj_get_child(v_mode, 0), mode_icon(m_st.mode));
}

static void tick_cb(lv_timer_t *t)
{
    uint32_t seq = m_st.seq;
    mp_state_t was = m_st.state;
    mp_get(&m_st);
    if (m_st.err != m_err_seen) {
        m_err_seen = m_st.err;
        if (m_st.err != MP_OK) ui_toast(err_text(m_st.err));
    }
    bool playing = m_st.state == MP_PLAYING;

    /* niveaux affichés : montée franche, retombée douce, pics qui tiennent */
    int n = m_st.chn < MP_VIS_CH ? m_st.chn : MP_VIS_CH;
    bool moving = false;                      /* quelque chose bouge encore à l'écran */
    for (int c = 0; c < n; c++) {
        float v = playing ? m_st.level[c] / 255.0f : 0;
        m_lvl[c] = v > m_lvl[c] ? v : m_lvl[c] * 0.8f + v * 0.2f;
        if (m_lvl[c] >= m_pk[c]) { m_pk[c] = m_lvl[c]; m_pk_hold[c] = 12; }
        else if (m_pk_hold[c]) m_pk_hold[c]--;
        else m_pk[c] -= 0.025f;
        if (m_pk[c] < 0) m_pk[c] = 0;
        if (m_lvl[c] > 0.002f || m_pk[c] > 0) moving = true;
    }
    if (m_viz == VIZ_SPECTRUM) {
        spectrum_update(playing);
        for (int b = 0; b < NBANDS; b++) {
            if (m_band[b] >= m_bpk[b]) m_bpk[b] = m_band[b];
            else m_bpk[b] -= 0.015f;
            if (m_bpk[b] < 0) m_bpk[b] = 0;
            if (m_band[b] > 0.002f || m_bpk[b] > 0) moving = true;
        }
    }
    /* en pause, l'image s'éteint en douceur puis plus rien n'est redessiné */
    if (seq != m_st.seq || was != m_st.state || (!playing && moving)) lv_obj_invalidate(v_viz);

    /* instrument frappé : affiché 1,2 s (vue canaux) */
    if (m_st.ins_seq != m_ins_seq) {
        m_ins_seq = m_st.ins_seq;
        if (m_viz == VIZ_CHANNELS && playing && m_st.ins_name[0]) {
            set_text(v_ins, m_st.ins_name);
            lv_obj_set_style_opa(v_ins, LV_OPA_COVER, 0);
            v_ins_until = lv_tick_get() + 1200;
        }
    }
    if (v_ins_until && lv_tick_elaps(v_ins_until) < 0x80000000u) {   /* échéance passée */
        v_ins_until = 0;
        lv_obj_set_style_opa(v_ins, LV_OPA_TRANSP, 0);
    }

    if (++v_slow >= 8 || was != m_st.state) { v_slow = 0; refresh_texts(); }
}

static void viz_cb(lv_event_t *e)
{
    static const char *const NAMES[] = { N_("Canaux"), N_("Spectre"), N_("Motif") };
    m_viz = (m_viz + 1) % VIZ_N;
    lv_obj_set_style_opa(v_ins, LV_OPA_TRANSP, 0);
    v_ins_until = 0;
    ui_toast(_(NAMES[m_viz]));
    lv_obj_invalidate(v_viz);
}

static void play_cb(lv_event_t *e)
{
    if (m_st.state != MP_STOPPED) mp_toggle_pause();
    else if (mp_count() > 0) {
        int i = m_st.idx >= 0 && m_st.idx < mp_count() ? m_st.idx : 0;
        if (mp_play(i) != ESP_OK) ui_toast(_("Lecture impossible"));
    }
    m_st.state = m_st.state == MP_PLAYING ? MP_PAUSED : MP_PLAYING;   /* retour visuel immédiat */
    refresh_texts();
}

static void next_cb(lv_event_t *e) { mp_next(); }
static void prev_cb(lv_event_t *e) { mp_prev(); }

static void mode_cb(lv_event_t *e)
{
    static const char *const TXT[] = { N_("Toute la liste, en boucle"), N_("Répéter ce module"), N_("Ordre aléatoire") };
    mp_mode_t m = (m_st.mode + 1) % MP_MODE_N;
    mp_set_mode(m);
    m_st.mode = m;
    ui_toast(_(TXT[m]));
    refresh_texts();
}

static void list_show(bool anim);

static void list_btn_cb(lv_event_t *e) { list_show(true); }

static lv_obj_t *ctl_btn(lv_obj_t *parent, const char *txt, lv_event_cb_t cb, lv_color_t bg, int size, int x)
{
    lv_obj_t *b = ui_button(parent, txt, bg, cb, NULL);
    lv_obj_set_size(b, size, size);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, x, -(72 - size) / 2);
    lv_obj_set_style_text_font(lv_obj_get_child(b, 0), &font_title, 0);
    return b;
}

static void build_player(lv_obj_t *scr)
{
    v_title = ui_label(scr, &font_title, C_FG, "");
    lv_obj_set_width(v_title, UI_W - 20);
    lv_label_set_long_mode(v_title, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(v_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(v_title, LV_ALIGN_TOP_MID, 0, 4);

    v_sub = ui_label(scr, &font_text, C_DIM, "");
    lv_obj_set_width(v_sub, UI_W);
    lv_label_set_long_mode(v_sub, LV_LABEL_LONG_DOT);
    lv_obj_set_height(v_sub, font_text.line_height);   /* une ligne : sans hauteur fixe, LONG_DOT passe à la ligne */
    lv_obj_set_style_text_align(v_sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(v_sub, LV_ALIGN_TOP_MID, 0, 42);

    v_viz = lv_obj_create(scr);
    lv_obj_remove_style_all(v_viz);
    lv_obj_set_size(v_viz, UI_W, VIZ_H);
    lv_obj_set_pos(v_viz, 0, VIZ_Y);
    lv_obj_remove_flag(v_viz, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(v_viz, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(v_viz, viz_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(v_viz, viz_cb, LV_EVENT_SHORT_CLICKED, NULL);
    ui_bubble(v_viz);

    v_ins = ui_label(scr, &font_text, C_MOD, "");
    lv_obj_set_width(v_ins, UI_W);
    lv_label_set_long_mode(v_ins, LV_LABEL_LONG_DOT);
    lv_obj_set_height(v_ins, font_text.line_height);   /* une ligne : sans hauteur fixe, LONG_DOT passe à la ligne */
    lv_obj_set_style_text_align(v_ins, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(v_ins, LV_ALIGN_TOP_MID, 0, VIZ_Y + VIZ_H + 4);
    lv_obj_set_style_opa(v_ins, LV_OPA_TRANSP, 0);

    v_pos = ui_label(scr, &font_text, C_DIM, "0:00");
    lv_obj_align(v_pos, LV_ALIGN_TOP_LEFT, 0, VIZ_Y + VIZ_H + 34);
    v_len = ui_label(scr, &font_text, C_DIM, "0:00");
    lv_obj_align(v_len, LV_ALIGN_TOP_RIGHT, 0, VIZ_Y + VIZ_H + 34);
    v_bar = lv_bar_create(scr);
    lv_obj_set_size(v_bar, UI_W - 150, 6);
    lv_obj_align(v_bar, LV_ALIGN_TOP_MID, 0, VIZ_Y + VIZ_H + 44);
    lv_bar_set_range(v_bar, 0, 1000);
    lv_obj_set_style_bg_color(v_bar, C_OFF, LV_PART_MAIN);
    lv_obj_set_style_bg_color(v_bar, C_MOD, LV_PART_INDICATOR);
    ui_bubble(v_bar);

    v_mode = ctl_btn(scr, "", mode_cb, C_CARD, 58, -150);
    lv_obj_set_style_text_font(lv_obj_get_child(v_mode, 0), &font_text, 0);
    ctl_btn(scr, LV_SYMBOL_PREV, prev_cb, C_OFF, 64, -78);
    v_play = ctl_btn(scr, LV_SYMBOL_PLAY, play_cb, C_MOD, 76, 0);
    ctl_btn(scr, LV_SYMBOL_NEXT, next_cb, C_OFF, 64, 78);
    ctl_btn(scr, LV_SYMBOL_LIST, list_btn_cb, C_CARD, 58, 150);
}

/* ------------------------------------------------------------------ */
/* Liste                                                                */
/* ------------------------------------------------------------------ */
static void list_hidden_cb(lv_anim_t *a)
{
    if (v_list) lv_obj_add_flag(v_list, LV_OBJ_FLAG_HIDDEN);
}

static void list_hide(void)
{
    if (!v_list || lv_obj_has_flag(v_list, LV_OBJ_FLAG_HIDDEN)) return;
    slide(v_list, lv_obj_get_x(v_list), -UI_W - UI_PAD_X, list_hidden_cb);   /* part à gauche */
}

static void row_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (mp_play(i) != ESP_OK) { ui_toast(_("Lecture impossible")); return; }
    m_err_seen = MP_OK;
    mp_get(&m_st);
    memset(m_lvl, 0, sizeof m_lvl);
    memset(m_pk, 0, sizeof m_pk);
    refresh_texts();
    list_hide();
}

static void list_fill(void)
{
    if (!v_list_col) return;
    lv_obj_clean(v_list_col);
    if (m_list_n < 0 || m_st.state == MP_STOPPED) m_list_n = mp_scan();
    int n = m_list_n;
    if (n <= 0) {
        lv_obj_t *l = ui_label(v_list_col, &font_text, C_DIM,
                               n < 0 ? _("Pas de carte SD")
                                     : _("Aucun module.\nDéposer des fichiers .mod, .xm, .s3m ou .it dans le dossier MODS de la carte SD."));
        lv_obj_set_width(l, LV_PCT(100));
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        ui_bubble(l);
        return;
    }
    int cur = m_st.state != MP_STOPPED ? m_st.idx : -1;
    lv_obj_t *cur_row = NULL;
    for (int i = 0; i < n; i++) {
        const mp_file_t *f = mp_file(i);
        if (!f) break;
        lv_obj_t *r = lv_button_create(v_list_col);
        lv_obj_remove_style_all(r);
        lv_obj_set_size(r, LV_PCT(100), 84);
        lv_obj_set_style_radius(r, 18, 0);
        lv_obj_set_style_bg_color(r, i == cur ? lv_color_hex(0x2E1A47) : C_CARD, 0);
        lv_obj_set_style_bg_color(r, C_OFF, LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_hor(r, 18, 0);
        lv_obj_add_event_cb(r, row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        ui_bubble(r);
        char b[72];
        if (f->title[0]) strlcpy(b, f->title, sizeof b);
        else {
            strlcpy(b, f->name, sizeof b);
            char *dot = strrchr(b, '.');
            if (dot) *dot = 0;
        }
        lv_obj_t *t = ui_label(r, &font_text, i == cur ? C_MOD : C_FG, b);
        lv_obj_set_width(t, LV_PCT(100));
        lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
        lv_obj_set_height(t, font_text.line_height);   /* une ligne : sans hauteur fixe, LONG_DOT passe à la ligne */
        lv_obj_align(t, LV_ALIGN_TOP_LEFT, 0, 10);
        if (i == cur) {
            snprintf(b, sizeof b, LV_SYMBOL_AUDIO "  %s", f->name);
            cur_row = r;
        } else strlcpy(b, f->name, sizeof b);
        lv_obj_t *s = ui_label(r, &font_text, C_DIM, b);
        lv_obj_set_width(s, LV_PCT(100));
        lv_label_set_long_mode(s, LV_LABEL_LONG_DOT);
        lv_obj_set_height(s, font_text.line_height);   /* une ligne : sans hauteur fixe, LONG_DOT passe à la ligne */
        lv_obj_align(s, LV_ALIGN_BOTTOM_LEFT, 0, -10);
    }
    if (cur_row) lv_obj_scroll_to_view(cur_row, LV_ANIM_OFF);
}

static void l_back_cb(lv_event_t *e) { if (m_st.state != MP_STOPPED) list_hide(); else app_close(); }

static void list_show(bool anim)
{
    if (!v_list) return;
    mp_get(&m_st);
    list_fill();
    lv_obj_remove_flag(v_list, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(v_list);
    if (anim) slide(v_list, -UI_W - UI_PAD_X, 0, NULL);   /* arrive de la gauche */
    else lv_obj_set_x(v_list, 0);
}

static void build_list(lv_obj_t *scr)
{
    v_list = ui_container(scr);
    lv_obj_set_size(v_list, UI_W, UI_H);
    lv_obj_set_pos(v_list, 0, 0);
    lv_obj_set_style_bg_color(v_list, C_BG, 0);
    lv_obj_set_style_bg_opa(v_list, LV_OPA_COVER, 0);
    lv_obj_remove_flag(v_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(v_list, LV_OBJ_FLAG_CLICKABLE);            /* n'atteint pas le lecteur dessous */
    ui_bubble(v_list);

    lv_obj_t *hdr = lv_button_create(v_list);
    lv_obj_remove_style_all(hdr);
    lv_obj_set_size(hdr, UI_W, 60);
    lv_obj_set_style_bg_color(hdr, C_CARD, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(hdr, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_event_cb(hdr, l_back_cb, LV_EVENT_CLICKED, NULL);
    ui_bubble(hdr);
    lv_obj_t *ar = ui_label(hdr, &font_title, C_ACC, LV_SYMBOL_LEFT);
    lv_obj_align(ar, LV_ALIGN_LEFT_MID, 18, 0);
    lv_obj_t *t = ui_label(hdr, &font_title, C_FG, _("Modules"));
    lv_obj_align(t, LV_ALIGN_LEFT_MID, 54, 0);

    v_list_col = ui_container(v_list);
    lv_obj_set_size(v_list_col, UI_W, UI_H - 60);
    lv_obj_set_pos(v_list_col, 0, 60);
    lv_obj_set_style_pad_hor(v_list_col, 12, 0);
    lv_obj_set_style_pad_bottom(v_list_col, 40, 0);
    lv_obj_set_style_pad_row(v_list_col, 10, 0);
    lv_obj_set_flex_flow(v_list_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(v_list_col, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(v_list_col, LV_SCROLLBAR_MODE_ACTIVE);
    ui_bubble(v_list_col);
}

/* ------------------------------------------------------------------ */
static void create(lv_obj_t *scr)
{
    mp_get(&m_st);
    m_err_seen = m_st.err;                    /* déjà signalée */
    m_ins_seq = m_st.ins_seq;
    build_player(scr);
    build_list(scr);
    refresh_texts();
    if (m_st.state == MP_STOPPED) list_show(false);       /* rien ne joue : on choisit */
    else lv_obj_add_flag(v_list, LV_OBJ_FLAG_HIDDEN);
    v_tmr = lv_timer_create(tick_cb, FRAME_MS, NULL);
}

static void destroy(void)
{
    if (v_tmr) lv_timer_delete(v_tmr);
    v_tmr = NULL;
    v_title = v_sub = v_viz = v_ins = v_pos = v_len = v_bar = v_play = v_mode = NULL;
    v_list = v_list_col = NULL;
    v_ins_until = 0;
    if (m_fft) { heap_caps_free(m_fft); m_fft = NULL; }
    m_list_n = -2;                            /* relue à la prochaine ouverture */
}

static void on_show(void)
{
    if (v_tmr) lv_timer_resume(v_tmr);
}

static bool busy(void);

static void on_hide(void)
{
    if (v_tmr) lv_timer_pause(v_tmr);
    if (!app_leaving_for_good()) return;
    if (mp_active()) ui_toast(_("La musique continue"));
    else if (busy()) mp_stop();               /* en pause : le module décodé (jusqu'à plusieurs Mo de
                                                 PSRAM) ne doit pas rester pris une fois sorti */
}

/* retour : lecteur → liste → sortie (la musique continue, on la retrouve
 * en rouvrant l'app) */
static bool on_back(void)
{
    if (v_list && lv_obj_has_flag(v_list, LV_OBJ_FLAG_HIDDEN)) { list_show(true); return true; }
    return false;
}

static bool busy(void) { mp_status_t s; mp_get(&s); return s.state != MP_STOPPED; }
static bool background(void) { return mp_active(); }

const app_t app_mod = {
    .name = "Modules",
    .icon = LV_SYMBOL_AUDIO,
    .color = 0xA855F7,
    .create = create,
    .destroy = destroy,
    .on_show = on_show,
    .on_hide = on_hide,
    .on_back = on_back,
    .busy = busy,
    .background = background,
};
