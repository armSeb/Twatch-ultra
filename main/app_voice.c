/*
 * app_voice.c — Voix : lancer une appli en disant son nom.
 *
 * Écran principal : gros bouton micro (ou bouton BOOT, en bas à gauche,
 * depuis n'importe où, écran éteint compris), puis l'appli reconnue
 * s'ouvre. Pas assez sûr : on propose « Ouvrir X ? ».
 * « Apprendre les noms » : liste des applis ; toucher une appli, dire son
 * nom deux fois. Appui long : l'oublier.
 * Moteur : voice.c (empreintes MFCC + DTW, voir voice.h).
 */
#include <stdio.h>
#include <string.h>
#include "app.h"
#include "talkie.h"
#include "ui_kit.h"
#include "i18n.h"
#include "power.h"
#include "settings.h"
#include "voice.h"

#define EV_BOOT   1
#define POLL_MS   50

extern const app_t app_voice;

typedef enum { V_MAIN, V_LIST, V_TRAIN } view_t;

/* modèle */
static view_t      s_view;
static bool        s_shown, s_listen_on_show;
static const app_t *s_train;            /* appli en apprentissage */
static int         s_train_got;         /* exemples pris dans cette séance */
static const app_t *s_maybe;            /* proposition après une reconnaissance incertaine */
static voice_state_t s_last_state = VOICE_IDLE;
static bool        s_pending;           /* écoute demandée pendant l'arrêt de la précédente */

/* vue */
static lv_obj_t *v_scr, *v_main, *v_list, *v_train;
static lv_obj_t *v_mic, *v_status, *v_maybe_btn, *v_learn_btn;
static lv_obj_t *v_tmic, *v_ttitle, *v_tstatus, *v_tforget;
static lv_timer_t *v_poll, *v_launch;
static const app_t *s_launch_app;

static void show_view(view_t v);
static void list_build(void);

static const app_t *find_app(const char *name)
{
    if (!name) return NULL;
    for (int i = 0; i < g_app_count; i++)
        if (!strcmp(g_apps[i]->name, name)) return g_apps[i];
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Écoute                                                               */
/* ------------------------------------------------------------------ */
static void set_status(lv_obj_t *l, lv_color_t c, const char *txt)
{
    if (!l) return;
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, c, 0);
}

static void mic_style(lv_obj_t *mic, bool live, uint8_t level)
{
    if (!mic) return;
    lv_obj_set_style_bg_color(mic, live ? C_OK : C_ACC, 0);
    lv_obj_set_style_outline_width(mic, live ? S(2) + level * S(14) / 100 : 0, 0);
}

static void listen_start(void)
{
    s_maybe = NULL;
    if (v_maybe_btn) lv_obj_add_flag(v_maybe_btn, LV_OBJ_FLAG_HIDDEN);
    if (s_view == V_MAIN && voice_db_total() == 0) {
        set_status(v_status, C_WARN, _("Apprenez d'abord le nom des applis"));
        return;
    }
    if (voice_busy()) {                  /* la précédente s'arrête : on enchaîne */
        voice_cancel();
        s_pending = true;
        return;
    }
    s_pending = false;
    lv_obj_t *st = s_view == V_TRAIN ? v_tstatus : v_status;
    if (voice_listen() != ESP_OK) {
        set_status(st, C_BAD, voice_error() == VOICE_ERR_BUSY ? _("Micro pris par le magnétophone")
                                                               : _("Micro indisponible"));
        return;
    }
    set_status(st, C_DIM, _("Un instant…"));
    s_last_state = VOICE_STARTING;
    lv_display_trigger_activity(NULL);
}

static void launch_cb(lv_timer_t *t)
{
    v_launch = NULL;                     /* timer à un coup : supprimé par LVGL */
    const app_t *a = s_launch_app;
    s_launch_app = NULL;
    if (a) app_open(a);                  /* détruit cette vue */
}

static void launch(const app_t *a)
{
    char b[64];
    snprintf(b, sizeof b, "%s", _(a->name));
    set_status(v_status, C_OK, b);
    if (settings_get()->vibrate) power_vibrate(VIB_SHORT);
    s_launch_app = a;
    if (!v_launch) {
        v_launch = lv_timer_create(launch_cb, 350, NULL);
        lv_timer_set_repeat_count(v_launch, 1);
    }
}

static void got_main(voice_utt_t *u)
{
    voice_match_t m;
    voice_match(u, &m);
    const app_t *a = find_app(m.name);
    if (a && m.sure) {
        launch(a);
    } else if (a && m.maybe) {
        s_maybe = a;
        set_status(v_status, C_FG, _("Pas sûr. Toucher le micro pour redire"));
        char b[64];
        snprintf(b, sizeof b, _("Ouvrir « %s » ?"), _(a->name));
        lv_label_set_text(lv_obj_get_child(v_maybe_btn, 0), b);
        lv_obj_remove_flag(v_maybe_btn, LV_OBJ_FLAG_HIDDEN);
    } else {
        set_status(v_status, C_WARN, _("Pas compris. Toucher le micro pour redire"));
    }
}

static void got_train(voice_utt_t *u)
{
    if (!s_train) return;
    if (s_train_got == 0) voice_db_forget(s_train->name);   /* on réapprend de zéro */
    if (!voice_db_add(s_train->name, u)) {
        set_status(v_tstatus, C_BAD, _("Enregistrement impossible"));
        return;
    }
    s_train_got++;
    if (s_train_got < VOICE_TRAIN_N) {
        char b[64];
        snprintf(b, sizeof b, _("Encore une fois (%d/%d)"), s_train_got + 1, VOICE_TRAIN_N);
        set_status(v_tstatus, C_FG, b);
        listen_start();
        return;
    }
    if (settings_get()->vibrate) power_vibrate(VIB_SHORT);
    set_status(v_tstatus, C_OK, _("Appris"));
    lv_obj_remove_flag(v_tforget, LV_OBJ_FLAG_HIDDEN);
}

static void poll_cb(lv_timer_t *t)
{
    voice_state_t st = voice_state();
    bool train = s_view == V_TRAIN;
    lv_obj_t *mic = train ? v_tmic : v_mic, *sl = train ? v_tstatus : v_status;
    bool live = st == VOICE_WAITING || st == VOICE_HEARING;
    mic_style(mic, live, live ? voice_level() : 0);
    if (s_pending && !voice_busy()) { listen_start(); return; }
    if (st == s_last_state) return;
    s_last_state = st;
    if (live) lv_display_trigger_activity(NULL);
    switch (st) {
    case VOICE_WAITING:
        if (train) {
            char b[64];
            snprintf(b, sizeof b, _("Dites « %s » (%d/%d)"), _(s_train->name), s_train_got + 1, VOICE_TRAIN_N);
            set_status(sl, C_FG, b);
        } else {
            set_status(sl, C_FG, _("Parlez…"));
        }
        break;
    case VOICE_DONE: {
        voice_utt_t u;
        if (!voice_take(&u)) break;
        s_last_state = VOICE_IDLE;
        if (train) got_train(&u);
        else got_main(&u);
        voice_utt_free(&u);
        break;
    }
    case VOICE_FAILED:
        set_status(sl, C_WARN, voice_error() == VOICE_ERR_SILENCE ? _("Rien entendu. Toucher le micro")
                             : voice_error() == VOICE_ERR_BUSY    ? _("Micro pris par le magnétophone")
                                                                  : _("Micro indisponible"));
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------------ */
/* Vues                                                                 */
/* ------------------------------------------------------------------ */
static lv_obj_t *mk_mic(lv_obj_t *parent, lv_event_cb_t cb)
{
    lv_obj_t *b = ui_button(parent, SYM_MIC, C_ACC, cb, NULL);
    lv_obj_set_size(b, S(96), S(96));
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_text_font(lv_obj_get_child(b, 0), &font_title, 0);
    lv_obj_set_style_outline_color(b, C_OK, 0);
    lv_obj_set_style_outline_opa(b, LV_OPA_40, 0);
    lv_obj_set_style_outline_pad(b, 0, 0);
    return b;
}

static lv_obj_t *mk_status(lv_obj_t *parent)
{
    lv_obj_t *l = ui_label(parent, &font_title, C_DIM, "");
    lv_obj_set_width(l, UI_W - S(24));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

static lv_obj_t *mk_view(int top)
{
    lv_obj_t *c = ui_container(v_scr);
    lv_obj_set_size(c, UI_W, UI_H - top);
    lv_obj_set_pos(c, 0, top);
    ui_bubble(c);
    return c;
}

static void mic_cb(lv_event_t *e)
{
    if (voice_busy()) {                  /* second toucher : arrêter */
        voice_cancel();
        s_pending = false;
        set_status(s_view == V_TRAIN ? v_tstatus : v_status, C_DIM, _("Arrêté"));
    } else {
        listen_start();
    }
}

static void maybe_cb(lv_event_t *e)
{
    if (s_maybe) launch(s_maybe);
    lv_obj_add_flag(v_maybe_btn, LV_OBJ_FLAG_HIDDEN);
}

static void learn_cb(lv_event_t *e) { show_view(V_LIST); }

static void row_cb(lv_event_t *e)
{
    s_train = lv_event_get_user_data(e);
    s_train_got = 0;
    show_view(V_TRAIN);
}

static void forget_done(bool ok, void *ud)
{
    const app_t *a = ud;
    if (!ok || !a) return;
    voice_db_forget(a->name);
    if (s_view == V_LIST) list_build();
    if (s_view == V_TRAIN && v_tforget) {
        lv_obj_add_flag(v_tforget, LV_OBJ_FLAG_HIDDEN);
        set_status(v_tstatus, C_DIM, _("Oublié. Toucher le micro pour réapprendre"));
    }
}

static void ask_forget(const app_t *a)
{
    char q[64];
    snprintf(q, sizeof q, _("Oublier « %s » ?"), _(a->name));
    ui_confirm(q, NULL, _("Oublier"), C_BAD, forget_done, (void *)a);
}

static void row_long_cb(lv_event_t *e)
{
    const app_t *a = lv_event_get_user_data(e);
    if (voice_db_count(a->name)) ask_forget(a);
}

static void tforget_cb(lv_event_t *e)
{
    if (voice_busy()) voice_cancel();
    if (s_train) ask_forget(s_train);
}

static void list_build(void)
{
    lv_obj_clean(v_list);
    for (int i = 0; i < g_app_count; i++) {
        const app_t *a = g_apps[i];
        if (a == &app_voice) continue;
        lv_obj_t *r = lv_button_create(v_list);
        lv_obj_remove_style_all(r);
        lv_obj_set_size(r, LV_PCT(100), S(48));
        lv_obj_set_style_bg_color(r, C_CARD, 0);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(r, C_OFF, LV_STATE_PRESSED);
        lv_obj_set_style_radius(r, S(10), 0);
        lv_obj_add_event_cb(r, row_cb, LV_EVENT_SHORT_CLICKED, (void *)a);
        lv_obj_add_event_cb(r, row_long_cb, LV_EVENT_LONG_PRESSED, (void *)a);
        ui_bubble(r);
        lv_obj_t *ic = ui_label(r, &font_title, lv_color_hex(a->color), a->icon);
        lv_obj_align(ic, LV_ALIGN_LEFT_MID, S(10), 0);
        lv_obj_t *nm = ui_label(r, &font_title, C_FG, _(a->name));
        lv_obj_align(nm, LV_ALIGN_LEFT_MID, S(44), 0);
        int n = voice_db_count(a->name);
        lv_obj_t *st = ui_label(r, &font_title, n >= VOICE_TRAIN_N ? C_OK : C_OFF,
                                n >= VOICE_TRAIN_N ? LV_SYMBOL_OK : n ? "1" : "+");
        lv_obj_align(st, LV_ALIGN_RIGHT_MID, -S(12), 0);
    }
}

static void show_view(view_t v)
{
    if (voice_busy()) voice_cancel();
    s_pending = false;
    s_view = v;
    s_last_state = voice_state();
    lv_obj_add_flag(v_main, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(v_list, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(v_train, LV_OBJ_FLAG_HIDDEN);
    switch (v) {
    case V_MAIN:
        lv_obj_remove_flag(v_main, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(v_maybe_btn, LV_OBJ_FLAG_HIDDEN);
        set_status(v_status, C_DIM, voice_db_total() ? _("Toucher le micro ou appuyer sur BOOT")
                                                     : _("Apprenez d'abord le nom des applis"));
        break;
    case V_LIST:
        list_build();
        lv_obj_remove_flag(v_list, LV_OBJ_FLAG_HIDDEN);
        lv_obj_scroll_to_y(v_list, 0, LV_ANIM_OFF);
        break;
    case V_TRAIN: {
        lv_obj_remove_flag(v_train, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(v_ttitle, _(s_train->name));
        if (voice_db_count(s_train->name)) lv_obj_remove_flag(v_tforget, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(v_tforget, LV_OBJ_FLAG_HIDDEN);
        listen_start();
        break;
    }
    }
}

static void create(lv_obj_t *scr)
{
    v_scr = scr;
    voice_db_load();
    int top = ui_header(scr, _("Voix"));

    /* principal */
    v_main = mk_view(top);
    v_mic = mk_mic(v_main, mic_cb);
    lv_obj_align(v_mic, LV_ALIGN_TOP_MID, 0, S(14));
    v_status = mk_status(v_main);
    lv_obj_align(v_status, LV_ALIGN_TOP_MID, 0, S(126));
    v_maybe_btn = ui_button(v_main, "", C_OK, maybe_cb, NULL);
    lv_obj_set_size(v_maybe_btn, UI_W - S(24), S(46));
    lv_obj_align(v_maybe_btn, LV_ALIGN_BOTTOM_MID, 0, -S(62));
    lv_obj_set_style_text_font(lv_obj_get_child(v_maybe_btn, 0), &font_title, 0);
    v_learn_btn = ui_button(v_main, _("Apprendre les noms"), C_CARD, learn_cb, NULL);
    lv_obj_set_size(v_learn_btn, UI_W - S(24), S(46));
    lv_obj_align(v_learn_btn, LV_ALIGN_BOTTOM_MID, 0, -S(8));

    /* liste des applis */
    v_list = mk_view(top);
    lv_obj_set_style_pad_hor(v_list, S(12), 0);
    lv_obj_set_style_pad_bottom(v_list, S(12), 0);
    lv_obj_set_style_pad_row(v_list, S(6), 0);
    lv_obj_set_flex_flow(v_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(v_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(v_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(v_list, LV_SCROLLBAR_MODE_ACTIVE);

    /* apprentissage d'une appli */
    v_train = mk_view(top);
    v_ttitle = ui_label(v_train, &font_title, C_FG, "");
    lv_obj_align(v_ttitle, LV_ALIGN_TOP_MID, 0, S(4));
    v_tmic = mk_mic(v_train, mic_cb);
    lv_obj_align(v_tmic, LV_ALIGN_TOP_MID, 0, S(40));
    v_tstatus = mk_status(v_train);
    lv_obj_align(v_tstatus, LV_ALIGN_TOP_MID, 0, S(150));
    v_tforget = ui_button(v_train, _("Oublier"), C_CARD, tforget_cb, NULL);
    lv_obj_set_size(v_tforget, S(120), S(46));
    lv_obj_align(v_tforget, LV_ALIGN_BOTTOM_MID, 0, -S(8));

    v_poll = lv_timer_create(poll_cb, POLL_MS, NULL);
    show_view(V_MAIN);
}

static void destroy(void)
{
    voice_cancel();
    voice_utt_t u;
    if (voice_take(&u)) voice_utt_free(&u);   /* résultat non lu */
    s_pending = false;
    if (v_poll) lv_timer_delete(v_poll);
    if (v_launch) lv_timer_delete(v_launch);
    v_poll = v_launch = NULL;
    s_launch_app = NULL;
    v_scr = v_main = v_list = v_train = NULL;
    v_mic = v_status = v_maybe_btn = v_learn_btn = NULL;
    v_tmic = v_ttitle = v_tstatus = v_tforget = NULL;
    s_train = s_maybe = NULL;
    s_shown = false;
    voice_db_unload();                  /* mémoire rendue en quittant */
}

static void on_show(void)
{
    s_shown = true;
    if (v_poll) lv_timer_resume(v_poll);
    if (s_listen_on_show) {
        s_listen_on_show = false;
        if (s_view != V_MAIN) show_view(V_MAIN);
        listen_start();
    }
}

static void on_hide(void)
{
    s_shown = false;
    voice_cancel();
    s_pending = false;
    if (v_poll) lv_timer_pause(v_poll);
}

/* bouton BOOT : ouvrir l'app (écran allumé) et écouter tout de suite */
static bool on_event(int code)
{
    if (code != EV_BOOT) return false;
    if (talkie_boot_ptt()) return false;            /* talkie ouvert : BOOT = parler */
    voice_button_rearm();
    if (v_scr && s_shown) {
        if (s_view != V_MAIN) show_view(V_MAIN);
        listen_start();
    } else {
        s_listen_on_show = true;
    }
    return true;
}

static bool on_back(void)
{
    if (s_view == V_TRAIN) { show_view(V_LIST); return true; }
    if (s_view == V_LIST) { show_view(V_MAIN); return true; }
    return false;
}

const app_t app_voice = {
    .name = "Voix",
    .icon = SYM_MIC,
    .color = 0x06B6D4,
    .create = create,
    .destroy = destroy,
    .on_show = on_show,
    .on_hide = on_hide,
    .on_event = on_event,
    .on_back = on_back,
    .screen_timeout_ms = 60 * 1000,
};
