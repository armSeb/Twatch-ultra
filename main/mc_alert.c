/* mc_alert.c — voir mc_alert.h. */
#include "mc_alert.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "lvgl.h"
#include "app.h"
#include "app_events.h"
#include "ui.h"
#include "ui_kit.h"
#include "ui_geom.h"
#include "i18n.h"
#include "emoji.h"
#include "display.h"
#include "power.h"
#include "pmode.h"
#include "settings.h"
#include "wclock.h"
#include "esp_timer.h"
#include "meshcore/mc_port.h"
#include "meshcore/mc_text.h"

extern const app_t app_mesh;
void app_mesh_open_conv(uint8_t kind, const uint8_t peer[MC_PEER_LEN], const char *name);

#define C_TEAL      lv_color_hex(0x14B8A6)      /* couleur de l'app MeshCore */
#define VIB_GAP_US  (8 * 1000000LL)             /* rafale : une vibration */
#define PEND_N      8
#define BTN_H       S(44)

/* ------------------------------------------------------------------ état */
static uint32_t s_pend[PEND_N];     /* numéros de message, le plus récent en dernier */
static int      s_npend;
static uint8_t  s_why;              /* du plus récent */
static time_t   s_rx;               /* réception du plus récent (notre horloge) */
static int64_t  s_last_vib;

/* carte affichée : la conversation à ouvrir */
static uint8_t  s_kind;
static uint8_t  s_peer[MC_PEER_LEN];
static char     s_name[MC_NAME_MAX];

static lv_obj_t *s_card, *s_ctx, *s_when, *s_from, *s_msg, *s_more;

/* tâche mesh : on ne touche à rien, on poste */
static void on_alert(uint32_t seq, uint8_t why)
{
    app_event_t ev = { .type = EV_MESH_ALERT, .a = (int32_t)seq, .t = why };
    app_post(&ev);
}

void mc_alert_init(void) { mc_set_alert_cb(on_alert); }

static void pend_clear(void) { s_npend = 0; }

static void pend_push(uint32_t seq)
{
    if (s_npend == PEND_N) {
        memmove(s_pend, s_pend + 1, (PEND_N - 1) * sizeof *s_pend);
        s_npend--;
    }
    s_pend[s_npend++] = seq;
}

/* ------------------------------------------------------------------ carte */
static void anim_x(void *o, int32_t v) { lv_obj_set_style_translate_x(o, v, 0); }
static void anim_y(void *o, int32_t v) { lv_obj_set_style_translate_y(o, v, 0); }

static void hidden_cb(lv_anim_t *a)
{
    if (!s_card) return;
    lv_obj_add_flag(s_card, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_translate_x(s_card, 0, 0);
    lv_obj_set_style_translate_y(s_card, 0, 0);
}

bool mc_alert_visible(void) { return s_card && !lv_obj_has_flag(s_card, LV_OBJ_FLAG_HIDDEN); }

void mc_alert_hide(void)
{
    if (!mc_alert_visible()) return;
    lv_anim_delete(s_card, NULL);
    pend_clear();                                   /* vue */
    hidden_cb(NULL);
}

/* fermer en glissant dans le sens du geste */
static void slide_out(lv_dir_t d)
{
    if (!mc_alert_visible()) return;
    pend_clear();
    if (!display_is_on()) { hidden_cb(NULL); return; }
    lv_anim_delete(s_card, NULL);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_card);
    bool horiz = d == LV_DIR_LEFT || d == LV_DIR_RIGHT;
    int32_t dist = horiz ? BOARD_LCD_W : BOARD_LCD_H;
    lv_anim_set_exec_cb(&a, horiz ? anim_x : anim_y);
    lv_anim_set_values(&a, 0, (d == LV_DIR_LEFT || d == LV_DIR_TOP) ? -dist : dist);
    lv_anim_set_duration(&a, 180);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
    lv_anim_set_completed_cb(&a, hidden_cb);
    lv_anim_start(&a);
}

bool mc_alert_back(void)
{
    if (!mc_alert_visible()) return false;
    slide_out(LV_DIR_TOP);
    return true;
}

static void gesture_cb(lv_event_t *e)
{
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_dir_t d = lv_indev_get_gesture_dir(in);
    if (d == LV_DIR_NONE) return;
    lv_indev_wait_release(in);                      /* pas de clic au relâché */
    slide_out(d);
}

static void open_cb(lv_event_t *e)
{
    if (!mc_alert_visible()) return;
    uint8_t kind = s_kind, peer[MC_PEER_LEN];
    char name[MC_NAME_MAX];
    memcpy(peer, s_peer, sizeof peer);
    memcpy(name, s_name, sizeof name);
    mc_alert_hide();
    app_mesh_open_conv(kind, peer, name);
}

static void build(void)
{
    s_card = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_card);
    lv_obj_set_size(s_card, BOARD_LCD_W, BOARD_LCD_H);
    lv_obj_set_pos(s_card, 0, 0);
    lv_obj_set_style_bg_color(s_card, C_BG, 0);
    lv_obj_set_style_bg_opa(s_card, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(s_card, UI_PAD_X + S(6), 0);
    lv_obj_set_style_pad_top(s_card, UI_PAD_Y + S(6), 0);
    lv_obj_set_style_pad_bottom(s_card, UI_PAD_Y + S(4), 0);
    lv_obj_remove_flag(s_card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_card, open_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(s_card, gesture_cb, LV_EVENT_GESTURE, NULL);

    /* en-tête : pastille de l'app, contexte, heure */
    lv_obj_t *dot = lv_obj_create(s_card);
    lv_obj_remove_style_all(dot);
    lv_obj_set_size(dot, S(30), S(30));
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, C_TEAL, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_add_flag(dot, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_t *ic = ui_label(dot, &font_text, C_BG, SYM_COMMENTS);
    lv_obj_center(ic);

    s_when = ui_label(s_card, &font_text, C_DIM, "");
    lv_obj_align(s_when, LV_ALIGN_TOP_RIGHT, 0, (S(30) - lv_font_get_line_height(&font_text)) / 2);

    s_ctx = ui_label(s_card, &font_text, C_TEAL, "");
    lv_label_set_long_mode(s_ctx, LV_LABEL_LONG_DOT);
    lv_obj_set_size(s_ctx, UI_W - S(12) - S(30) - S(8) - S(64), lv_font_get_line_height(&font_text));
    lv_obj_align(s_ctx, LV_ALIGN_TOP_LEFT, S(30) + S(8), (S(30) - lv_font_get_line_height(&font_text)) / 2);

    /* expéditeur, en grand */
    int y = S(30) + S(12);
    s_from = ui_label(s_card, &font_title, C_FG, "");
    lv_label_set_long_mode(s_from, LV_LABEL_LONG_DOT);
    lv_obj_set_size(s_from, lv_pct(100), lv_font_get_line_height(&font_title));
    lv_obj_set_pos(s_from, 0, y);
    y += lv_font_get_line_height(&font_title) + S(6);

    /* message : coupé par « … » au-dessus du bouton */
    int lh = lv_font_get_line_height(&font_text);
    int avail = UI_H - S(10) - y - BTN_H - S(8) - lh - S(4);
    s_msg = ui_label(s_card, &font_text, lv_color_hex(0xD0D3D8), "");
    lv_label_set_long_mode(s_msg, LV_LABEL_LONG_DOT);
    lv_obj_set_width(s_msg, lv_pct(100));
    lv_obj_set_height(s_msg, avail / lh * lh);
    lv_obj_set_pos(s_msg, 0, y);

    /* autres messages en attente, puis « Ouvrir » */
    s_more = ui_label(s_card, &font_text, C_DIM, "");
    lv_obj_align(s_more, LV_ALIGN_BOTTOM_MID, 0, -(BTN_H + S(6)));

    lv_obj_t *b = ui_button(s_card, _("Ouvrir"), C_TEAL, open_cb, NULL);
    lv_obj_set_size(b, UI_W - S(60), BTN_H);
    lv_obj_set_style_radius(b, BTN_H / 2, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(b, 0), C_BG, 0);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_ext_click_area(b, S(8));

    lv_obj_add_flag(s_card, LV_OBJ_FLAG_HIDDEN);
}

/* remplit la carte avec le plus récent message encore non lu ; false s'il
 * n'y en a plus (lu entre-temps sur la montre ou dans l'app) */
static bool fill(void)
{
    static mc_msg_t m;                  /* 230 o : hors pile */
    int unread = 0;
    bool have = false;
    for (int i = s_npend - 1; i >= 0; i--) {
        static mc_msg_t t;
        if (!mc_msg_get(s_pend[i], &t) || (t.flags & MC_F_READ)) continue;
        if (!have) { m = t; have = true; }
        unread++;
    }
    if (!have) { pend_clear(); return false; }
    if (!s_card) build();
    if (!s_card) return false;

    s_kind = m.kind;
    memcpy(s_peer, m.peer, MC_PEER_LEN);
    snprintf(s_name, sizeof s_name, "%s", m.from);

    /* canal : « Alice: texte » ; privé ou salon : l'expéditeur est m.from */
    static char body[MC_TEXT_MAX + 1];
    char who[MC_NAME_MAX];
    const char *txt = m.text;
    if (m.kind == MC_CONV_CHANNEL) txt = mc_split_sender(m.text, who, sizeof who);
    if (m.kind != MC_CONV_CHANNEL || !who[0]) snprintf(who, sizeof who, "%s", m.from);
    mc_strip_mentions(txt, body, sizeof body);

    char ctx[MC_NAME_MAX + 32];
    if (s_why == MC_ALERT_MENTION && m.kind == MC_CONV_CHANNEL)
        snprintf(ctx, sizeof ctx, "%s%s", m.from[0] == '#' ? "" : "#", m.from);
    else if (s_why == MC_ALERT_MENTION)
        snprintf(ctx, sizeof ctx, "%s", m.from);           /* salon */
    else
        snprintf(ctx, sizeof ctx, "%s", _("Message privé"));
    emoji_label_set_text(s_ctx, ctx);
    emoji_label_set_text(s_from, who);
    emoji_label_set_text(s_msg, body);

    char hm[8];
    time_t t = s_rx + wclock_tz_offset_min() * 60;
    struct tm tm;
    gmtime_r(&t, &tm);
    strftime(hm, sizeof hm, "%H:%M", &tm);
    lv_label_set_text(s_when, hm);

    if (unread > 1) {
        lv_label_set_text_fmt(s_more, unread == 2 ? _("+ %d autre message") : _("+ %d autres messages"), unread - 1);
        lv_obj_remove_flag(s_more, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_more, LV_OBJ_FLAG_HIDDEN);
    }
    return true;
}

static void show(bool anim)
{
    if (!fill()) { mc_alert_hide(); return; }
    lv_obj_move_foreground(s_card);
    bool was_hidden = lv_obj_has_flag(s_card, LV_OBJ_FLAG_HIDDEN);
    lv_anim_delete(s_card, NULL);
    lv_obj_set_style_translate_x(s_card, 0, 0);
    lv_obj_remove_flag(s_card, LV_OBJ_FLAG_HIDDEN);
    if (anim && was_hidden) {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, s_card);
        lv_anim_set_exec_cb(&a, anim_y);
        lv_anim_set_values(&a, -BOARD_LCD_H, 0);
        lv_anim_set_duration(&a, 220);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_start(&a);
    } else {
        lv_obj_set_style_translate_y(s_card, 0, 0);
    }
}

/* ------------------------------------------------------------------ événements */
void mc_alert_on_event(uint32_t seq, uint8_t why)
{
    const settings_t *st = settings_get();
    if (!st->mesh_alert) return;
    int64_t now = esp_timer_get_time();
    bool vib = st->vibrate && !st->dnd && pmode_get() != PMODE_NIGHT &&
               (!s_last_vib || now - s_last_vib > VIB_GAP_US);

    if (display_is_on() && app_is_open(&app_mesh)) {
        /* déjà dans l'app : la liste se met à jour, un simple tapotement */
        if (vib) { power_vibrate(VIB_SHORT); s_last_vib = now; }
        return;
    }
    pend_push(seq);
    s_why = why;
    s_rx = time(NULL);
    if (display_is_on()) {
        if (ui_quiet()) return;         /* jeu, appel : la carte attend le prochain allumage */
        show(true);
        lv_display_trigger_activity(NULL);
    }
    if (vib) { power_vibrate(VIB_MESH); s_last_vib = now; }
}

void mc_alert_on_wake(void)
{
    if (!s_npend || mc_alert_visible()) return;
    if (!settings_get()->mesh_alert) { pend_clear(); return; }
    show(false);
}

void mc_alert_on_sleep(void) { mc_alert_hide(); }
