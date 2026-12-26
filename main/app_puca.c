/*
 * app_puca.c — « Púca » : animal virtuel du folklore irlandais, en 3D.
 *
 * Plein écran, coins compris :
 *
 *      (‹)      Lièvre · niv. 4     (♪)
 *     [🍎 ▬▬▬] [♥ ▬▬▬] [⚡ ▬▬▬]           satiété, humeur, énergie
 *     [☘ 32]                    (quêtes)
 *            décor, ciel de l'heure
 *                 le púca, qu'on caresse du doigt
 *       ( 🍎 )  ( ⚽ )  ( 💧 )  ( ☾ )      gros boutons ronds
 *
 * Le modèle (puca_model.c) vit sans tâche de fond : il est avancé à chaque
 * affichage. La vue compose une image RGB565 en PSRAM : le décor
 * (puca_scene.c), puis la créature et les objets par le moteur 3D (puca3d.c),
 * seulement dans le rectangle qui bouge. LVGL affiche cette image et
 * l'interface par-dessus. Le jeu « la Course sauvage » est dans puca_run.c.
 *
 * Toute la mémoire (environ 2,5 Mo de PSRAM) est rendue en quittant l'app.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "app.h"
#include "ui_kit.h"
#include "i18n.h"
#include "settings.h"
#include "wclock.h"
#include "motion.h"
#include "power.h"
#include "nvs.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "puca_actor.h"
#include "puca_model.h"
#include "puca_pack.h"
#include "puca_run.h"
#include "puca_scene.h"
#include "puca_sfx.h"

#define SW      BOARD_LCD_W
#define SH      BOARD_LCD_H
#define TICK_MS 33
#define PI      3.14159265f

/* mise en page (pixels écran), en retrait des coins arrondis de la dalle */
#define BTN_D   84                       /* diamètre des boutons ronds */
#define BTN_STEP 88
#define BTN_CY  420
#define TOP_CY  58
#define TOP_X   56
#define GAUGE_W 104
#define GAUGE_X ((SW - 3 * GAUGE_W - 16) / 2)
#define GAUGE_Y 92
#define CLOV_Y  146
#define MSG_Y   200
#define HOME_Y  .12f                     /* profondeur de repos : pattes au-dessus des boutons */
#define SHIFT   118                      /* garde-robe ouverte : la scène remonte */

/* ------------------------------------------------------------------ modèle */
static puca_t m;
static bool m_loaded;

static void load(void)
{
    if (m_loaded) return;
    m_loaded = true;
    nvs_handle_t h;
    size_t n = sizeof m;
    bool ok = false;
    if (nvs_open("puca", NVS_READONLY, &h) == ESP_OK) {
        memset(&m, 0, sizeof m);
        ok = nvs_get_blob(h, "st", &m, &n) == ESP_OK &&
             ((n == sizeof m && m.ver == PUCA_VER) || (n == PUCA_V2_SIZE && m.ver == 2) || (n == PUCA_V1_SIZE && m.ver == 1));
        nvs_close(h);
    }
    if (ok) {
        if (m.ver != PUCA_VER) puca_upgrade(&m);              /* ce qui manque est à 0 */
        return;
    }
    memset(&m, 0, sizeof m);
    m.rng = esp_random() | 1;
    puca_new(&m);
}

static void save(void)
{
    nvs_handle_t h;
    if (nvs_open("puca", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "st", &m, sizeof m);
    nvs_commit(h);
    nvs_close(h);
}

static int32_t tz(void) { return wclock_tz_offset_min(); }

static void model_update(void)
{
    if (!wclock_time_valid()) return;
    time_t now = time(NULL);
    uint32_t day = (uint32_t)(((int64_t)now + tz() * 60) / 86400);
    puca_update(&m, now, tz(), motion_steps_on() ? motion_steps_today() : 0, day);
}

static bool asleep(void) { return wclock_time_valid() && puca_asleep(&m, time(NULL), tz()); }
static bool alive(void) { return m.stage >= PS_BABY && m.stage <= PS_ADULT; }

/* ------------------------------------------------------------------ vue : état */
static lv_obj_t *v_root, *v_home, *v_hud, *v_bg, *v_zone, *v_msg, *v_hint, *v_stage, *v_xp, *v_spk_lbl, *v_clov, *v_clov_lbl;
static lv_obj_t *v_bar[3], *v_btn[4], *v_light_img, *v_care_img, *v_btnrow, *v_gamerow, *v_gone, *v_noclock, *v_quest, *v_qdot;
static lv_obj_t *v_sheet, *v_reward, *v_veil;
static lv_timer_t *v_tmr;
static uint32_t v_ms, v_msg_until;       /* horloge de l'animation */
static int64_t v_last_us;
static bool s_shown;

static uint16_t *s_fb;                   /* image composée (PSRAM) */
static lv_image_dsc_t s_fb_dsc;
enum { LD_ENGINE, LD_SCENE, LD_PAINT, LD_DONE, LD_FAIL };
static int s_ld, s_ld_step, s_ld_rows;
static bool s_first;                     /* première image à dessiner en entier */
static float s_shift, s_shift_to;        /* remontée de la scène */
static int s_shells = 3;
static int s_box[4];                     /* rectangle dessiné à l'image précédente */

/* la créature */
static actor_t s_a;
static float s_tx, s_ty = 0, s_face;     /* but de la promenade, orientation voulue */
static uint32_t s_pause;
static int s_fing_x, s_fing_y;           /* doigt */
static uint32_t s_fing_until;
static float s_stroke;                   /* longueur caressée */
static bool s_petting;

/* animations */
enum { A_IDLE, A_HATCH, A_EGGTAP, A_EVOLVE, A_EAT, A_TREAT, A_HAPPY, A_REFUSE, A_CLEAN, A_HEAL, A_GAME };
static int a_kind;
static uint32_t a_t0, a_prev;
static int a_from;                       /* évolution : ancienne forme (af_t) */

/* aperçu de la garde-robe : -1 = ce qu'il porte */
static int s_try[PK_COUNT] = { -1, -1, -1, -1 };

/* jeu « gauche ou droite » */
#define G_ROUNDS 5
static int g_round, g_wins, g_phase, g_look;
static uint32_t g_t;

static bool s_running;                   /* la Course sauvage est à l'écran */

/* particules lumineuses du monde, et icônes qui s'envolent */
#define NPART 30
typedef struct { float x, y, z, vx, vy, vz, g, r, life, max; uint16_t col; } part_t;
static part_t s_part[NPART];
#define NFLY 6
typedef struct { lv_obj_t *o; float x, y, vx, vy, life; } fly_t;
static fly_t s_fly[NFLY];

/* ------------------------------------------------------------------ petits outils */
static uint32_t rnd(void) { return esp_random(); }
static float frand(float a, float b) { return a + (b - a) * (float)(rnd() & 0xFFFF) / 65535.0f; }
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float wrap(float a) { while (a > PI) a -= 2 * PI; while (a < -PI) a += 2 * PI; return a; }
static void sfx(puca_sfx_t s) { if (m.sound) puca_sfx(s); }
static void buzz(void) { if (settings_get()->vibrate) power_vibrate(VIB_SHORT); }
static void hide(lv_obj_t *o) { if (o) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN); }
static void show(lv_obj_t *o, bool on) { if (o) { if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN); else hide(o); } }
static void *ps_alloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
static void refresh_ui(void);

/* bulle de texte : largeur du texte, retour à la ligne au-delà de l'écran */
static void bubble_text(lv_obj_t *l, const char *txt)
{
    lv_point_t sz;
    int maxw = SW - 60, pad = 2 * lv_obj_get_style_pad_left(l, 0) + 2;
    lv_text_get_size(&sz, txt, lv_obj_get_style_text_font(l, 0), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_obj_set_width(l, sz.x + pad < maxw ? sz.x + pad : maxw);
    lv_label_set_text(l, txt);
}

static void say(const char *txt, uint32_t ms)
{
    if (!v_msg) return;
    bubble_text(v_msg, txt);
    lv_obj_remove_flag(v_msg, LV_OBJ_FLAG_HIDDEN);
    v_msg_until = v_ms + ms;
}

static void anim(int kind) { a_kind = kind; a_t0 = v_ms; a_prev = 0; }
/* vrai une fois, quand l'animation passe l'instant ms */
static bool at_time(uint32_t ms) { uint32_t t = v_ms - a_t0; return t >= ms && a_prev < ms; }

static void part(float x, float y, float z, float v, float vz, float g, float r, float life, uint16_t col)
{
    for (int i = 0; i < NPART; i++)
        if (s_part[i].life <= 0) {
            s_part[i] = (part_t){ x, y, z, frand(-v, v), frand(-v, v) * .5f, vz, g, r, life, life, col };
            return;
        }
}

static void burst(int n, uint16_t col)                       /* gerbe autour de lui */
{
    float h = actor_height(&s_a);
    for (int i = 0; i < n; i++) part(s_a.x, s_a.y - .2f, h * frand(.3f, .8f), 1.6f, frand(.3f, 1.8f), 1.6f, frand(.08f, .16f), frand(.5f, 1.1f), col);
}

/* icône qui s'envole depuis un point de l'écran */
static void fly(const char *icon, float x, float y)
{
    const lv_image_dsc_t *d = pk_icon(icon, 34);
    for (int i = 0; i < NFLY && d; i++) {
        fly_t *f = &s_fly[i];
        if (!f->o || f->life > 0) continue;
        *f = (fly_t){ f->o, x - 17, y - 17, frand(-14, 14), -62, 1.3f };
        lv_image_set_src(f->o, d);
        lv_obj_set_pos(f->o, (int)f->x, (int)f->y);
        lv_obj_set_style_opa(f->o, LV_OPA_COVER, 0);
        lv_obj_remove_flag(f->o, LV_OBJ_FLAG_HIDDEN);
        return;
    }
}

static void head_px(float *x, float *y)
{
    float a, b, c, w;
    actor_head(&s_a, &a, &b, &c);
    if (!p3_project(a, b, c, x, y, &w)) { *x = SW / 2; *y = 240; }
}

/* ------------------------------------------------------------------ récompenses (carte au centre) */
typedef struct { char icon[12], a[40], b[56]; } reward_t;
static reward_t s_rw[5];
static int s_rwn;
static uint32_t s_rw_until;

static void reward(const char *icon, const char *a, const char *b)
{
    if (s_rwn >= (int)(sizeof s_rw / sizeof s_rw[0])) return;
    reward_t *r = &s_rw[s_rwn++];
    snprintf(r->icon, sizeof r->icon, "%s", icon);
    snprintf(r->a, sizeof r->a, "%s", a);
    snprintf(r->b, sizeof r->b, "%s", b ? b : "");
}

static void reward_close(void)
{
    if (v_reward) { lv_obj_delete(v_reward); v_reward = NULL; }
}

static void reward_cb(lv_event_t *e) { s_rw_until = v_ms; }

static void zoom_cb(void *o, int32_t v) { lv_obj_set_style_transform_scale(o, v, 0); }

static void reward_step(void)
{
    if (v_reward && v_ms >= s_rw_until) reward_close();
    if (v_reward || !s_rwn || !v_home || s_running || a_kind != A_IDLE || s_ld != LD_DONE || v_sheet) return;
    reward_t r = s_rw[0];
    memmove(s_rw, s_rw + 1, sizeof s_rw - sizeof s_rw[0]);
    s_rwn--;
    v_reward = lv_obj_create(v_root);
    lv_obj_remove_style_all(v_reward);
    lv_obj_set_size(v_reward, 300, LV_SIZE_CONTENT);
    lv_obj_align(v_reward, LV_ALIGN_TOP_MID, 0, 150);
    lv_obj_set_style_bg_color(v_reward, lv_color_hex(0x12151f), 0);
    lv_obj_set_style_bg_opa(v_reward, LV_OPA_90, 0);
    lv_obj_set_style_radius(v_reward, 32, 0);
    lv_obj_set_style_border_width(v_reward, 2, 0);
    lv_obj_set_style_border_color(v_reward, lv_color_hex(0xE8BE5A), 0);
    lv_obj_set_style_pad_all(v_reward, 16, 0);
    lv_obj_set_flex_flow(v_reward, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(v_reward, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(v_reward, 6, 0);
    lv_obj_add_flag(v_reward, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(v_reward, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(v_reward, reward_cb, LV_EVENT_CLICKED, NULL);
    ui_bubble(v_reward);
    const lv_image_dsc_t *d = pk_icon(r.icon, 72);
    if (d) {
        lv_obj_t *im = lv_image_create(v_reward);
        lv_image_set_src(im, d);
        lv_obj_set_style_transform_pivot_x(im, 36, 0);
        lv_obj_set_style_transform_pivot_y(im, 36, 0);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, im);
        lv_anim_set_exec_cb(&a, zoom_cb);
        lv_anim_set_values(&a, 90, 256);
        lv_anim_set_duration(&a, 420);
        lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
        lv_anim_start(&a);
    }
    for (int i = 0; i < 2; i++) {
        const char *t = i ? r.b : r.a;
        if (!t[0]) continue;
        lv_obj_t *l = ui_label(v_reward, i ? &font_text : &font_title, i ? lv_color_hex(0xF0DDB0) : lv_color_white(), t);
        lv_obj_set_width(l, 264);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
    s_rw_until = v_ms + 3200;
    buzz();
}

static const char *const TR_ICON[PUCA_TREASURES] = { "t_plume", "t_piece", "t_fer", "t_coquille", "t_cle", "t_cristal", "t_gland", "t_rune", "t_cloche", "t_flute", "t_harpe", "t_couronne" };
static const char *const TR_NAME[PUCA_TREASURES] = {
    N_("Plume de corbeau"), N_("Pièce de leprechaun"), N_("Fer porte-bonheur"), N_("Coquille de selkie"), N_("Clé du tertre"), N_("Cristal de givre"),
    N_("Gland du vieux chêne"), N_("Pierre oghamique"), N_("Cloche des brumes"), N_("Flûte de saule"), N_("Harpe d'argent"), N_("Couronne d'été"),
};
static const char *const COAT_NAME[PUCA_COATS] = { N_("Nuit"), N_("Brume"), N_("Renard"), N_("Lait"), N_("Mousse"), N_("Aurore") };
static const char *const ACC_NAME[PUCA_ACCS] = { N_("Rien"), N_("Écharpe"), N_("Couronne de fleurs"), N_("Torque d'or") };
static const char *const ACC_ICON[PUCA_ACCS] = { NULL, "scarf", "crown", "torc" };
static const char *const SCENE_NAME[PUCA_SCENES] = { N_("Lande"), N_("Forêt"), N_("Falaise") };
static const char *const FORM_NAME[4] = { "", N_("Lièvre"), N_("Cheval"), N_("Bouc") };
static const char *const FORM_ICON[4] = { NULL, "f_hare", "f_horse", "f_goat" };

static const char *item_name(int kind, int i)
{
    return kind == PK_COAT ? _(COAT_NAME[i]) : kind == PK_ACC ? _(ACC_NAME[i]) : kind == PK_SCENE ? _(SCENE_NAME[i]) : _(FORM_NAME[i]);
}

static void treasure(int t)
{
    if (t >= 0 && t < PUCA_TREASURES) { reward(TR_ICON[t], _(TR_NAME[t]), _("Nouveau trésor !")); sfx(SFX_TREASURE); }
}

/* ------------------------------------------------------------------ créature : forme et lumière */
static int af_of(int stage, int form)
{
    if (stage == PS_EGG) return AF_EGG;
    if (stage == PS_BABY) return AF_BABY;
    if (stage == PS_TEEN) return AF_TEEN;
    return form == PF_HARE ? AF_HARE : form == PF_GOAT ? AF_GOAT : AF_HORSE;
}
static int cur_use(int k) { return s_try[k] >= 0 ? s_try[k] : k == PK_FORM ? puca_form(&m) : m.use[k]; }
static int cur_af(void) { return af_of(m.stage, cur_use(PK_FORM)); }

static void dress(void)
{
    if (s_ld != LD_DONE && s_ld != LD_PAINT) return;
    int f = cur_af();
    if (a_kind == A_EVOLVE && v_ms - a_t0 < 1700) f = a_from;
    if (a_kind == A_HATCH && v_ms - a_t0 < 900) f = AF_EGG;
    actor_set(&s_a, (af_t)f, cur_use(PK_COAT), f == AF_EGG ? 0 : cur_use(PK_ACC));
    actor_palettes(cur_use(PK_COAT), scene_light(), f == AF_GOAT);
}

/* heure, soleil, lune : refait la lumière si elle a changé */
static void light(bool force)
{
    scene_time_t t = { .hour = 12, .rise = 6, .set = 21, .yday = 172, .moon = .4f };
    if (wclock_time_valid()) {
        struct tm lt;
        wclock_local_tm(&lt);
        t.hour = (float)lt.tm_hour + lt.tm_min / 60.0f;
        t.yday = lt.tm_yday;
        puca_sun(t.yday, tz(), &t.rise, &t.set);
        double d = ((double)time(NULL) - 947182440.0) / (29.530588 * 86400);      /* nouvelle lune du 6 janvier 2000 */
        t.moon = (float)(d - floor(d));
    }
    bool sl = alive() && asleep();
    t.dark = sl && m.light_off;
    t.lamp = sl && !m.light_off;
    if (!scene_time(&t, force)) return;
    float x, y;
    scene_sun_dir(&x, &y);
    if (t.lamp) { x = -.5f; y = .45f; }
    p3_light(x, y, .62f, .55f);
    if (force || s_ld == LD_DONE) dress();
}

/* ------------------------------------------------------------------ comportement */
static void finish_anim(void)
{
    a_kind = A_IDLE;
    s_a.white = 0; s_a.spin = 0; s_a.tilt = 0; s_a.scale = 1;
    actor_act(&s_a, ACT_IDLE);
    s_pause = v_ms + 1200;
    refresh_ui();
}

/* objets posés dans l'herbe */
static const float POOP_AT[PUCA_POOPS][2] = { { 1.12f, .15f }, { .80f, .75f }, { -.78f, .85f }, { 1.30f, .80f } };
#define FIND_X -1.15f
#define FIND_Y .25f

static float s_it_x, s_it_y, s_it_z, s_it_s;                 /* nourriture, potion */

static void step_game(float dt);

static void step_puca(float dt)
{
    uint32_t t = v_ms - a_t0;
    const bool sleeping = asleep(), ok = alive();
    float speed = 0;
    s_a.sick = m.sick; s_a.sad = m.mood < 250 || m.hunger < 150;

    if (a_kind == A_IDLE && ok) {
        if (sleeping) actor_act(&s_a, ACT_SLEEP);
        else if (s_petting) actor_act(&s_a, ACT_PET);
        else if (v_sheet || s_shift_to > 0) { actor_act(&s_a, ACT_IDLE); s_face = -1.05f; }
        else if (v_ms >= s_pause) {
            float dx = s_tx - s_a.x, dy = s_ty - s_a.y, d = sqrtf(dx * dx + dy * dy);
            if (d < .04f) {                                   /* arrivé : il nous regarde un moment */
                actor_act(&s_a, ACT_IDLE);
                s_face = rnd() & 1 ? -1.0f : -PI + 1.0f;
                s_pause = v_ms + 2500 + rnd() % 5500;
                s_tx = frand(-.62f, .62f); s_ty = frand(.05f, .75f);
            } else {
                s_face = atan2f(dy, dx);
                speed = m.sick || m.energy < 200 ? .28f : .55f;
                if (fabsf(wrap(s_face - s_a.yaw)) < 1.2f) {
                    float k = LV_MIN(speed * dt / d, 1);
                    s_a.x += dx * k; s_a.y += dy * k;
                    actor_act(&s_a, ACT_WALK);
                }
            }
        }
    }

    switch (a_kind) {
    case A_EGGTAP:
        s_a.tilt = .28f * sinf(t * .028f) * clampf(1 - t / 420.0f, 0, 1);
        if (t > 420) finish_anim();
        break;
    case A_HATCH:
        if (t < 900) { s_a.tilt = .22f * sinf(t * .05f) * t / 900.0f; s_a.white = (uint8_t)clampf((t - 450.0f) / 14, 0, 31); }
        if (at_time(900)) { dress(); s_a.tilt = 0; s_a.x = 0; s_a.y = HOME_Y; s_a.yaw = s_face = -PI / 2; burst(18, 0xFF59); actor_act(&s_a, ACT_HAPPY); buzz(); }
        if (t >= 900) {
            s_a.white = (uint8_t)clampf(31 - (t - 900.0f) / 16, 0, 31);
            float u = clampf((t - 900) / 420.0f, 0, 1) - 1;
            s_a.scale = 1 + 2.7f * u * u * u + 1.7f * u * u;    /* surgit, dépasse un peu, se pose */
            if (s_a.scale < .05f) s_a.scale = .05f;
        }
        if (t > 2400) { finish_anim(); say(_("Caresse-le du bout du doigt"), 3500); }
        break;
    case A_EVOLVE:
        s_a.white = (uint8_t)(t < 1700 ? clampf((t - 500.0f) / 36, 0, 31) : clampf(31 - (t - 1700.0f) / 26, 0, 31));
        s_a.spin = 2 * PI * 2 * clampf(t / 3000.0f, 0, 1) * clampf(t / 3000.0f, 0, 1) * (3 - 2 * clampf(t / 3000.0f, 0, 1));
        if (t < 2400 && (rnd() & 1)) {                        /* spirale de feux follets */
            float a = t * .009f, r = .75f;
            for (int i = 0; i < 2; i++) part(s_a.x + r * cosf(a + i * PI), s_a.y + r * sinf(a + i * PI), t * .0008f, .05f, .5f, 0, .13f, .7f, i ? 0x5F3F : 0xFE8C);
        }
        if (at_time(1700)) dress();
        if (at_time(2200)) { burst(14, 0xFF59); sfx(SFX_LEVEL); actor_act(&s_a, ACT_HAPPY); buzz(); }
        if (t > 3600) { m.prev_stage = m.stage; save(); finish_anim(); }
        break;
    case A_EAT: case A_TREAT: {
        s_face = wrap(s_a.yaw) < -PI / 2 ? -PI + .45f : -.45f;
        if (at_time(1)) actor_act(&s_a, ACT_EAT);
        float mx, my, mz, u = clampf(t / 520.0f, 0, 1);
        actor_mouth(&s_a, &mx, &my, &mz);
        /* tombe du ciel, puis vient à sa bouche en rapetissant */
        s_it_x = mx + cosf(s_a.yaw) * .10f; s_it_y = my + sinf(s_a.yaw) * .10f;
        float zg = clampf(mz - .16f, .02f, 3);
        s_it_z = zg + 2.6f * (1 - u * u);
        s_it_s = .24f * (t < 800 ? 1 : clampf(1 - (t - 800) / 1150.0f, 0, 1));
        if (t > 800 && t < 1900 && (t / 230) != (a_prev / 230)) for (int i = 0; i < 3; i++) part(s_it_x, s_it_y, s_it_z + .1f, .5f, .6f, 3, .05f, .4f, a_kind == A_EAT ? 0xF9E7 : 0xFEB5);
        if (a_kind == A_TREAT && (at_time(1300) || at_time(1600) || at_time(1900))) { float x, y; head_px(&x, &y); fly("heart", x + frand(-40, 40), y); }
        if (t > 2350) { anim(A_HAPPY); return; }
        break;
    }
    case A_HAPPY:
        actor_act(&s_a, ACT_HAPPY);
        if (t > 1040) finish_anim();
        break;
    case A_REFUSE:
        actor_act(&s_a, ACT_REFUSE);
        s_face = -PI / 2;
        if (t > 1100) finish_anim();
        break;
    case A_CLEAN: {                                           /* une vague de bulles balaie l'herbe */
        s_face = -1.05f;
        float x = -1.7f + 3.4f * t / 1500.0f;
        for (int i = 0; i < 2; i++) part(x, frand(-.1f, 1.0f), frand(0, .7f), .15f, frand(.2f, .8f), 0, frand(.07f, .16f), .7f, rnd() & 1 ? 0x9EFF : 0x6D9F);
        if (t > 1700) { m.poops = 0; anim(A_HAPPY); return; }
        break;
    }
    case A_HEAL: {
        float hx, hy, hz;
        s_face = -1.05f;
        actor_head(&s_a, &hx, &hy, &hz);
        s_it_x = hx; s_it_y = hy; s_it_z = hz + .25f + 1.4f * clampf(1 - t / 700.0f, 0, 1); s_it_s = .3f * clampf((1500 - (float)t) / 300, 0, 1);
        if (t > 700 && t < 1500) part(hx, hy, hz + .3f, .4f, -.5f, 0, .09f, .7f, rnd() & 1 ? 0xB31F : 0x8FF1);
        if (t > 2000) { anim(A_HAPPY); return; }
        break;
    }
    case A_GAME: step_game(dt); break;
    default: break;
    }
    if (m.stage == PS_GONE || m.stage == PS_EGG) { s_a.x = 0; s_a.y = HOME_Y; s_face = s_a.yaw = -PI / 2; }

    /* il se tourne vers son but, suit le doigt du regard */
    if (a_kind != A_HATCH) s_a.yaw = wrap(s_a.yaw + clampf(wrap(s_face - s_a.yaw), -4.5f * dt, 4.5f * dt));
    float ly = 0, lp = 0;
    if (v_ms < s_fing_until) {
        float hx, hy;
        head_px(&hx, &hy);
        ly = wrap(-PI / 2 + clampf((s_fing_x - hx) / 130.0f, -1.2f, 1.2f) - s_a.yaw);
        lp = clampf((hy - s_fing_y) / 200.0f, -.6f, .6f);
    } else if (s_a.act == ACT_IDLE && a_kind == A_IDLE) {     /* coups d'œil vers nous */
        if (v_ms % 7000 > 2600) ly = wrap(-PI / 2 - s_a.yaw) * .85f;
    }
    s_a.look_yaw += (ly - s_a.look_yaw) * clampf(dt * 7, 0, 1);
    s_a.look_pitch += (lp - s_a.look_pitch) * clampf(dt * 7, 0, 1);
    a_prev = v_ms - a_t0;

    actor_update(&s_a, dt, speed);

    /* ronflement : des bulles de rêve */
    if (sleeping && ok && v_ms / 1500 != (v_ms - (uint32_t)(dt * 1000)) / 1500) {
        float x, y, z;
        actor_mouth(&s_a, &x, &y, &z);
        part(x, y, z + .1f, .06f, .22f, 0, .10f, 2.6f, 0x7D9F);
    }
    if (m.stage == PS_GONE && !(rnd() % 5)) part(frand(-.9f, .9f), frand(-.4f, .4f), .05f, .1f, .5f, 0, .10f, 1.8f, rnd() & 1 ? 0x5F3F : 0xB3DF);

    for (int i = 0; i < NPART; i++) {
        part_t *p = &s_part[i];
        if (p->life <= 0) continue;
        p->life -= dt; p->vz -= p->g * dt;
        p->x += p->vx * dt; p->y += p->vy * dt; p->z += p->vz * dt;
        if (p->z < .02f && p->g > 0) { p->z = .02f; p->vz *= -.4f; }
    }
    for (int i = 0; i < NFLY; i++) {
        fly_t *f = &s_fly[i];
        if (f->life <= 0 || !f->o) continue;
        f->life -= dt;
        if (f->life <= 0) { hide(f->o); continue; }
        f->x += f->vx * dt; f->y += f->vy * dt;
        lv_obj_set_pos(f->o, (int)(f->x + 6 * sinf(f->life * 5)), (int)f->y);
        if (f->life < .4f) lv_obj_set_style_opa(f->o, (lv_opa_t)(f->life * 637), 0);
    }
}

/* ------------------------------------------------------------------ image */
static void bg_fill(uint16_t *px, int x, int y, int w, int n, void *ctx)
{
    const uint16_t *s = scene_px();
    int sh = (int)s_shift;
    for (int j = 0; j < n; j++) {
        int yy = LV_MIN(y + j + sh, SH - 1);
        memcpy(px + j * P3_TW, s + yy * SW + x, (size_t)w * 2);
    }
}

static void prop(const char *mesh, float x, float y, float z, float s, float yaw, float shadow)
{
    const p3_mesh_t *me = pk_mesh(mesh);
    if (!me || s < .01f) return;
    p3_mat_t w;
    p3_trs(&w, x, y, z, 0, 0, yaw, s, s, s);
    if (shadow > 0) p3_shadow(x, y, shadow, shadow * .6f, .5f);
    p3_inst_t in = { .mesh = me, .bone = &w, .rigid = true, .lut = actor_props_lut() };
    p3_draw(&in);
}

static void render(int ry0, int ry1)                          /* lignes du décor refaites */
{
    const p3_cam_t cam = { 0, -6.2f, 1.75f, .14f, 0, 0, 760, 205, 262 - (float)(int)s_shift, 2 };
    p3_begin(s_fb, SW, SH, &cam, bg_fill, NULL);
    const uint32_t t = v_ms - a_t0;
    if (m.stage != PS_GONE) {
        float h = s_a.mesh ? actor_height(&s_a) : 1, up = s_a.pose.lift > 0 ? s_a.pose.lift : 0;
        float r = (s_a.form == AF_EGG ? .30f : .26f + .20f * h) * (1 - up * .8f) * s_a.scale;
        p3_shadow(s_a.x, s_a.y, r * (.72f + .28f * fabsf(cosf(s_a.yaw))), r * (.42f + .25f * fabsf(sinf(s_a.yaw))), scene_night() ? .45f : .62f);
        actor_draw(&s_a, s_shells);
    }
    for (int i = 0; i < m.poops && i < PUCA_POOPS && alive(); i++) {
        float x = POOP_AT[i][0], k = 1;
        if (a_kind == A_CLEAN) k = clampf(1 - ((-1.7f + 3.4f * t / 1500.0f) - x) * 5, 0, 1);
        prop("poop", x, POOP_AT[i][1], 0, .17f * k, i * 1.3f, .16f * k);
    }
    if (m.find && alive() && !asleep()) {                     /* un coffre à moitié enterré */
        float p = .5f + .5f * sinf(v_ms * .004f);
        prop("chest", FIND_X, FIND_Y, -.03f, .30f + .012f * p, -PI / 2 + .35f, .30f);
        p3_glow(FIND_X, FIND_Y - .1f, .22f, .34f + .10f * p, 0x9C85);
    }
    if (a_kind == A_EAT || a_kind == A_TREAT) prop(a_kind == A_EAT ? "apple" : "cake", s_it_x, s_it_y, s_it_z, s_it_s, v_ms * .002f, 0);
    if (a_kind == A_HEAL) prop("potion", s_it_x, s_it_y, s_it_z, s_it_s, v_ms * .004f, 0);
    for (int i = 0; i < NPART; i++) {
        const part_t *p = &s_part[i];
        if (p->life > 0) p3_glow(p->x, p->y, p->z, p->r * clampf(p->life * 3, 0, 1) * clampf((p->max - p->life) * 8, .3f, 1), p->col);
    }
    if (scene_night() && !v_sheet)                            /* lucioles */
        for (int i = 0; i < 4; i++) {
            float a = v_ms * .00023f * (1 + i * .21f) + i * 1.9f, bl = .5f + .5f * sinf(v_ms * .0021f + i * 2);
            p3_glow(1.25f * sinf(a), .3f + .5f * cosf(a * 1.3f), .55f + .3f * sinf(a * 2.1f) + i * .12f, .05f + .06f * bl, 0xC727);
        }
    int b[4];
    p3_bounds(&b[0], &b[1], &b[2], &b[3]);
    int x0 = LV_MIN(b[0], s_box[0]), y0 = LV_MIN(b[1], s_box[1]), x1 = LV_MAX(b[2], s_box[2]), y1 = LV_MAX(b[3], s_box[3]);
    memcpy(s_box, b, sizeof b);
    const bool all = s_first;
    if (all) { x0 = y0 = 0; x1 = SW; y1 = SH; s_first = false; }
    x0 = LV_MAX(x0, 0); y0 = LV_MAX(y0, 0); x1 = LV_MIN(x1, SW); y1 = LV_MIN(y1, SH);
    if (x0 < x1 && y0 < y1) p3_end(x0, y0, x1, y1);
    else y0 = y1 = 0;
    /* lignes du ciel refaites hors de ce rectangle : simple copie */
    ry0 = LV_MAX(ry0 - (int)s_shift, 0); ry1 = LV_MAX(ry1 - (int)s_shift, 0);
    if (!all && ry0 < ry1) {
        for (int y = ry0; y < ry1; y++) {
            const uint16_t *s = scene_px() + LV_MIN(y + (int)s_shift, SH - 1) * SW;
            uint16_t *d = s_fb + y * SW;
            if (y < y0 || y >= y1) memcpy(d, s, SW * 2);
            else { memcpy(d, s, (size_t)x0 * 2); memcpy(d + x1, s + x1, (size_t)(SW - x1) * 2); }
        }
        lv_area_t a = { 0, ry0, SW - 1, ry1 - 1 };
        lv_obj_invalidate_area(v_bg, &a);
    }
    if (y0 < y1) {
        lv_area_t a = { x0, y0, x1 - 1, y1 - 1 };
        lv_obj_invalidate_area(v_bg, &a);
    }
    /* assez de poil pour être beau, jamais au prix de la fluidité */
    static uint32_t avg;
    avg = (avg * 7 + p3_stats.us_geom + p3_stats.us_rast) / 8;
    if (avg > 24000 && s_shells > 1 && !(v_ms / TICK_MS % 8)) s_shells--;
    else if (avg < 15000 && s_shells < 4 && !(v_ms / TICK_MS % 30)) s_shells++;
}

/* ------------------------------------------------------------------ jeu « gauche ou droite » */
static void step_game(float dt)
{
    uint32_t t = v_ms - g_t;
    char b[48];
    if (g_phase == 0) {                                       /* il hésite */
        s_face = -PI / 2 + .55f * sinf(v_ms * .009f);
        actor_act(&s_a, ACT_IDLE);
    } else if (g_phase == 1) {                                /* il a choisi */
        s_face = g_look > 0 ? 0 : -PI + .01f;
        if (t > 1000) {
            g_t = v_ms;
            if (++g_round < G_ROUNDS) { g_phase = 0; actor_act(&s_a, ACT_IDLE); return; }
            g_phase = 2;
            bool won = g_wins * 2 > G_ROUNDS;
            puca_play_done(&m, g_wins, G_ROUNDS);
            save();
            sfx(won ? SFX_WIN : SFX_LOSE);
            snprintf(b, sizeof b, won ? _("Gagné %d/%d ! +1 trèfle") : _("Perdu… %d/%d"), g_wins, G_ROUNDS);
            say(b, 2200);
            s_face = -PI / 2;
            actor_act(&s_a, won ? ACT_HAPPY : ACT_IDLE);
            if (won) burst(12, 0xFF59);
        }
    } else if (t > 1500) {
        hide(v_gamerow);
        show(v_btnrow, true);
        finish_anim();
    }
}

static void guess_cb(lv_event_t *e)
{
    if (a_kind != A_GAME || g_phase != 0) return;
    int g = (int)(intptr_t)lv_event_get_user_data(e);
    char b[40];
    g_look = (rnd() & 1) ? 1 : -1;
    g_phase = 1;
    g_t = v_ms;
    bool ok = g_look == g;
    g_wins += ok;
    sfx(ok ? SFX_RIGHT : SFX_WRONG);
    if (ok) { float x, y; head_px(&x, &y); fly("heart", x, y); }
    snprintf(b, sizeof b, _("Manche %d/%d · %d gagnée(s)"), g_round + 1, G_ROUNDS, g_wins);
    say(b, 1600);
}

/* ------------------------------------------------------------------ actions */
static const char *res_text(puca_res_t r)
{
    switch (r) {
    case PR_ASLEEP:    return _("Chut, il dort…");
    case PR_FULL:      return _("Il n'a plus faim");
    case PR_NO_CLOVER: return _("Plus de trèfle : marche ou joue");
    case PR_TIRED:     return _("Trop fatigué pour jouer");
    case PR_SICK:      return _("Malade : soigne-le d'abord");
    default:           return "";
    }
}

static void refuse(puca_res_t r)
{
    say(res_text(r), 1600);
    if (r != PR_ASLEEP) { anim(A_REFUSE); sfx(SFX_REFUSE); }
}

static lv_obj_t *label(lv_obj_t *par, const lv_font_t *f, const char *txt) { return ui_label(par, f, lv_color_white(), txt); }
static lv_color_t c_btn(void) { return lv_color_hex(0x10131c); }

static lv_obj_t *icon(lv_obj_t *par, const char *name, int px)
{
    lv_obj_t *im = lv_image_create(par);
    const lv_image_dsc_t *d = pk_icon(name, px);
    if (d) lv_image_set_src(im, d);
    return im;
}

/* pastille sombre translucide, lisible sur le ciel comme sur l'herbe */
static lv_obj_t *pill(lv_obj_t *par, int w, int h)
{
    lv_obj_t *p = lv_obj_create(par);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, w, h);
    lv_obj_set_style_radius(p, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(p, c_btn(), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_60, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    ui_bubble(p);
    return p;
}

static lv_obj_t *press_btn(lv_obj_t *par, int w, int h, int rad, lv_color_t bg, lv_opa_t opa, lv_event_cb_t cb, intptr_t ud)
{
    lv_obj_t *b = lv_button_create(par);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, rad, 0);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_opa(b, opa, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x3a4258), LV_STATE_PRESSED);
    lv_obj_set_style_transform_scale(b, 240, LV_STATE_PRESSED);     /* s'enfonce sous le doigt */
    lv_obj_set_style_transform_pivot_x(b, w / 2, 0);
    lv_obj_set_style_transform_pivot_y(b, h / 2, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)ud);
    ui_bubble(b);
    return b;
}

static lv_obj_t *round_btn(lv_obj_t *par, int d, lv_event_cb_t cb, intptr_t ud)
{
    lv_obj_t *b = press_btn(par, d, d, LV_RADIUS_CIRCLE, c_btn(), LV_OPA_60, cb, ud);
    lv_obj_set_style_border_color(b, lv_color_white(), 0);
    lv_obj_set_style_border_opa(b, LV_OPA_30, 0);
    lv_obj_set_style_border_width(b, 2, 0);
    return b;
}

/* ------------------------------------------------------------------ panneaux */
static void sheet_close(void)
{
    if (!v_sheet) return;
    lv_obj_t *s = v_sheet;
    v_sheet = NULL;
    lv_obj_delete_async(s);                                   /* souvent fermé par un de ses boutons */
    bool tried = false;
    for (int i = 0; i < PK_COUNT; i++) { tried |= s_try[i] >= 0; s_try[i] = -1; }
    s_shift_to = 0;
    show(v_hud, true);
    show(v_btnrow, a_kind != A_GAME && m.stage != PS_GONE);
    if (tried && s_ld == LD_DONE) { dress(); s_ld = LD_SCENE; s_ld_step = 0; }
    refresh_ui();
}
static void sheet_close_cb(lv_event_t *e) { sheet_close(); }

static lv_obj_t *sheet_dim(void)                              /* voile sombre ; toucher à côté ferme */
{
    if (v_sheet) sheet_close();
    v_sheet = lv_obj_create(v_root);
    lv_obj_remove_style_all(v_sheet);
    lv_obj_set_size(v_sheet, SW, SH);
    lv_obj_set_style_bg_color(v_sheet, lv_color_hex(0x05060a), 0);
    lv_obj_set_style_bg_opa(v_sheet, LV_OPA_70, 0);
    lv_obj_add_flag(v_sheet, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(v_sheet, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(v_sheet, sheet_close_cb, LV_EVENT_CLICKED, NULL);
    ui_bubble(v_sheet);
    return v_sheet;
}

/* deux grandes tuiles côte à côte */
static void two_tiles(const char *const ic[2], const char *const tx[2], const char *const sub[2], lv_event_cb_t cb)
{
    static const uint32_t col[2] = { 0xE8564A, 0xE8BE5A };
    sheet_dim();
    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = press_btn(v_sheet, 164, 240, 32, lv_color_hex(0x1c2030), LV_OPA_COVER, cb, i);
        lv_obj_align(b, LV_ALIGN_CENTER, i ? 88 : -88, 0);
        lv_obj_set_style_border_width(b, 3, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(col[i]), 0);
        lv_obj_align(icon(b, ic[i], 72), LV_ALIGN_TOP_MID, 0, 24);
        lv_obj_t *l = label(b, &font_text, tx[i]);
        lv_obj_set_width(l, 150);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 108);
        if (sub[i]) {
            lv_obj_t *s = ui_label(b, &font_text, lv_color_hex(0xF0DDB0), sub[i]);
            lv_obj_align(s, LV_ALIGN_BOTTOM_MID, strcmp(sub[i], "1") ? 0 : -16, -16);
            if (!strcmp(sub[i], "1")) lv_obj_align(icon(b, "clover", 30), LV_ALIGN_BOTTOM_MID, 14, -15);
        }
    }
}

static void feed_choice_cb(lv_event_t *e)
{
    int treat = (int)(intptr_t)lv_event_get_user_data(e);
    sheet_close();
    time_t now = time(NULL);
    puca_res_t r = treat ? puca_treat(&m, now, tz()) : puca_feed(&m, now, tz());
    if (r != PR_OK) { refuse(r); return; }
    save();
    anim(treat ? A_TREAT : A_EAT);
    sfx(treat ? SFX_TREAT : SFX_EAT);
    refresh_ui();
}

/* ------------------------------------------------------------------ la Course sauvage */
static void run_leave(void)
{
    puca_sfx_session(false);
    run_close();
    s_running = false;
    if (v_sheet) sheet_close();
    show(v_home, true);
    s_first = true;
    light(true);
    lv_obj_invalidate(v_root);
    refresh_ui();
}

static void run_again_cb(lv_event_t *e)
{
    puca_res_t r = puca_play_ok(&m, time(NULL), tz());
    if (r != PR_OK && r != PR_TIRED) { run_leave(); refuse(r); return; }
    lv_obj_t *s = v_sheet;
    v_sheet = NULL;
    if (s) lv_obj_delete_async(s);
    if (m.sound) puca_sfx_session(true);
    run_restart(m.best);
}
static void run_quit_cb(lv_event_t *e) { run_leave(); }

static void run_over(int meters, int wisps, int golden)
{
    bool rec, tired = m.energy < 100;
    int c = puca_run_done(&m, meters, wisps, golden * 2, &rec);
    save();
    rec = rec && meters >= 50;
    puca_sfx_session(false);
    if (s_shown) sfx(rec ? SFX_WIN : SFX_LOSE);
    if (v_sheet) sheet_close();
    v_sheet = lv_obj_create(v_root);
    lv_obj_remove_style_all(v_sheet);
    lv_obj_set_size(v_sheet, SW, SH);
    lv_obj_set_style_bg_color(v_sheet, lv_color_hex(0x05060a), 0);
    lv_obj_set_style_bg_opa(v_sheet, LV_OPA_60, 0);
    lv_obj_add_flag(v_sheet, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(v_sheet, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    char b[64];
    lv_obj_t *l = label(v_sheet, &font_title, rec ? _("Nouveau record !") : _("Belle course !"));
    if (rec) lv_obj_set_style_text_color(l, lv_color_hex(0xFFD86A), 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 66);
    snprintf(b, sizeof b, "%d", meters);
    l = label(v_sheet, &font_num, b);
    lv_obj_align(l, LV_ALIGN_TOP_MID, -14, 104);
    lv_obj_t *u = label(v_sheet, &font_title, "m");
    lv_obj_align_to(u, l, LV_ALIGN_OUT_RIGHT_BOTTOM, 8, -12);
    snprintf(b, sizeof b, _("Record : %lu m"), (unsigned long)m.best);
    l = ui_label(v_sheet, &font_text, lv_color_hex(0xC8D0E0), b);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 186);
    /* gains */
    for (int i = 0; i < 2; i++) {
        lv_obj_t *p = pill(v_sheet, 140, 56);
        lv_obj_set_style_bg_opa(p, LV_OPA_80, 0);
        lv_obj_align(p, LV_ALIGN_TOP_MID, i ? 76 : -76, 230);
        lv_obj_align(icon(p, i ? "clover" : "wisp", 40), LV_ALIGN_LEFT_MID, 14, 0);
        snprintf(b, sizeof b, i ? "+%d" : "%d", i ? c : wisps);
        lv_obj_align(label(p, &font_title, b), LV_ALIGN_LEFT_MID, 64, 0);
    }
    const char *why = tired ? _("Fatigué : pas de trèfle") : m.run_clovers >= 15 ? _("Trèfles du jour : tous gagnés") : NULL;
    if (why) lv_obj_align(ui_label(v_sheet, &font_text, lv_color_hex(0xF0DDB0), why), LV_ALIGN_TOP_MID, 0, 296);
    lv_obj_t *r = press_btn(v_sheet, 250, 72, 36, C_ACC, LV_OPA_COVER, run_again_cb, 0);
    lv_obj_align(r, LV_ALIGN_TOP_MID, 0, 332);
    lv_obj_center(ui_label(r, &font_title, C_ON_ACC, _("Rejouer")));
    r = press_btn(v_sheet, 180, 56, 28, lv_color_hex(0x2a3044), LV_OPA_COVER, run_quit_cb, 0);
    lv_obj_align(r, LV_ALIGN_TOP_MID, 0, 416);
    lv_obj_center(label(r, &font_text, _("Retour")));
}

static void run_start(void)
{
    uint32_t top, bot;
    if (s_ld != LD_DONE) return;
    scene_sky(&top, &bot);
    run_cfg_t c = { cur_af(), m.use[PK_COAT], m.use[PK_ACC], m.use[PK_SCENE], top, bot, scene_night(), m.best, m.best < 100 };
    static const run_cb_t cb = { sfx, buzz, run_over };
    reward_close();
    p3_light(-.35f, .75f, .55f, .55f);                        /* on le suit de dos : lumière du haut */
    if (!run_open(v_root, s_fb, &c, &cb)) { say(_("Mémoire insuffisante"), 2000); return; }
    s_running = true;
    hide(v_home);
    if (m.sound) puca_sfx_session(true);
}

static void play_choice_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    sheet_close();
    puca_res_t r = puca_play_ok(&m, time(NULL), tz());
    if (r == PR_TIRED && !k) r = PR_OK;                       /* il court pour le plaisir */
    if (r != PR_OK) { refuse(r); return; }
    if (!k) { run_start(); return; }
    g_round = g_wins = g_phase = 0;
    g_t = v_ms;
    anim(A_GAME);
    hide(v_btnrow);
    show(v_gamerow, true);
    say(_("Où va-t-il regarder ?"), 1800);
}

/* ------------------------------------------------------------------ garde-robe */
static lv_obj_t *w_row, *w_name, *w_buy, *w_buy_lbl, *w_buy_ic, *w_tab[PK_COUNT];
static int w_kind, w_sel;

static void wardrobe_fill(void);

static void wardrobe_line(void)                               /* nom, et bouton d'achat s'il n'est pas à nous */
{
    char b[40];
    puca_item_t it = puca_shop(w_kind, w_sel);
    bool own = puca_owned(&m, w_kind, w_sel), adult = w_kind != PK_FORM || m.stage == PS_ADULT, lock = !own && m.level < it.level;
    lv_label_set_text(w_name, item_name(w_kind, w_sel));
    show(w_buy, !own || !adult);
    if (own && adult) { lv_obj_align(w_name, LV_ALIGN_TOP_MID, 0, 14); return; }
    if (!adult) snprintf(b, sizeof b, "%s", _("Adulte"));
    else if (lock) snprintf(b, sizeof b, _("Niveau %d"), it.level);
    else snprintf(b, sizeof b, "%d", it.price);
    lv_label_set_text(w_buy_lbl, b);
    show(w_buy_ic, adult && !lock);
    lv_obj_align(w_buy_lbl, LV_ALIGN_LEFT_MID, adult && !lock ? 52 : 16, 0);
    lv_obj_set_style_bg_color(w_buy, adult && !lock && m.clovers >= it.price ? lv_color_hex(0x2F8A46) : lv_color_hex(0x39405a), 0);
    lv_obj_align(w_name, LV_ALIGN_TOP_LEFT, 34, 14);
}

static void wardrobe_apply(void)
{
    static int last_scene = -1;
    dress();
    int sc = cur_use(PK_SCENE);
    if (w_kind == PK_SCENE && sc != last_scene) { s_ld = LD_SCENE; s_ld_step = 0; }
    last_scene = sc;
}

static void wear_cb(lv_event_t *e)
{
    w_sel = (int)(intptr_t)lv_event_get_user_data(e);
    if (puca_owned(&m, w_kind, w_sel) && puca_wear(&m, w_kind, w_sel) == PR_OK) { s_try[w_kind] = -1; save(); }
    else s_try[w_kind] = w_kind == PK_FORM && m.stage != PS_ADULT ? -1 : w_sel;       /* essayage */
    sfx(SFX_TAP);
    wardrobe_apply();
    wardrobe_fill();
}

static void buy_cb(lv_event_t *e)
{
    puca_res_t r = puca_wear(&m, w_kind, w_sel);
    if (r == PR_OK) {
        s_try[w_kind] = -1;
        save();
        sfx(SFX_TREASURE);
        burst(14, 0xFF59);
        actor_act(&s_a, ACT_IDLE);
        wardrobe_apply();
    } else {
        sfx(SFX_REFUSE);
        ui_toast(r == PR_NO_CLOVER ? _("Pas assez de trèfles") : _("Pas encore : gagne des niveaux"));
    }
    wardrobe_fill();
}

static void wardrobe_fill(void)
{
    if (!v_sheet) return;
    int32_t sx = lv_obj_get_scroll_x(w_row);
    lv_obj_clean(w_row);
    int n = puca_shop_count(w_kind), cur = cur_use(w_kind);
    for (int i = w_kind == PK_FORM; i < n; i++) {
        bool wide = w_kind == PK_SCENE;
        lv_obj_t *b = press_btn(w_row, wide ? 122 : 84, 84, 24, lv_color_hex(0x232838), LV_OPA_COVER, wear_cb, i);
        lv_obj_set_style_border_width(b, 4, 0);
        lv_obj_set_style_border_color(b, i == cur ? lv_color_hex(0xFFD86A) : lv_color_hex(0x343b50), 0);
        if (w_kind == PK_COAT) {
            lv_obj_t *c = lv_obj_create(b);
            lv_obj_remove_style_all(c);
            lv_obj_set_size(c, 52, 52);
            lv_obj_center(c);
            lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(c, lv_color_lighten(lv_color_hex(actor_coat_color(i)), 60), 0);
            lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
        } else if (wide) lv_obj_center(label(b, &font_text, item_name(w_kind, i)));
        else if (w_kind == PK_ACC && !i) lv_obj_center(label(b, &font_title, LV_SYMBOL_CLOSE));
        else lv_obj_center(icon(b, w_kind == PK_ACC ? ACC_ICON[i] : FORM_ICON[i], 60));
        if (!puca_owned(&m, w_kind, i)) lv_obj_set_style_opa(b, m.level < puca_shop(w_kind, i).level ? LV_OPA_50 : LV_OPA_80, 0);
    }
    lv_obj_update_layout(w_row);
    lv_obj_scroll_to_x(w_row, sx, LV_ANIM_OFF);
    for (int i = 0; i < PK_COUNT; i++) lv_obj_set_style_bg_opa(w_tab[i], i == w_kind ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    wardrobe_line();
    char b[12];
    snprintf(b, sizeof b, "%u", (unsigned)m.clovers);
    lv_label_set_text(v_clov_lbl, b);
}

static void tab_cb(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k == w_kind) return;
    bool sc = s_try[PK_SCENE] >= 0;
    for (int i = 0; i < PK_COUNT; i++) s_try[i] = -1;         /* l'essayage ne suit pas d'un onglet à l'autre */
    w_kind = k;
    w_sel = cur_use(k);
    dress();
    if (sc) { s_ld = LD_SCENE; s_ld_step = 0; }
    lv_obj_scroll_to_x(w_row, 0, LV_ANIM_OFF);
    wardrobe_fill();
}

static void wardrobe_cb(lv_event_t *e)
{
    static const char *const TI[PK_COUNT] = { "f_hare", "scarf", "sun", "f_horse" };
    if (a_kind != A_IDLE || !alive() || s_ld != LD_DONE) return;
    if (v_sheet) { sheet_close(); return; }
    reward_close();
    hide(v_msg); v_msg_until = 0;
    v_sheet = lv_obj_create(v_root);
    lv_obj_remove_style_all(v_sheet);
    lv_obj_set_size(v_sheet, SW, SH - 280);
    lv_obj_set_pos(v_sheet, 0, 280);
    lv_obj_set_style_bg_color(v_sheet, lv_color_hex(0x10131c), 0);
    lv_obj_set_style_bg_opa(v_sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(v_sheet, 34, 0);
    lv_obj_add_flag(v_sheet, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(v_sheet, LV_OBJ_FLAG_SCROLLABLE);
    ui_bubble(v_sheet);
    w_name = label(v_sheet, &font_text, "");
    w_buy = press_btn(v_sheet, 136, 46, 23, lv_color_hex(0x2F8A46), LV_OPA_COVER, buy_cb, 0);
    lv_obj_align(w_buy, LV_ALIGN_TOP_RIGHT, -26, 6);
    w_buy_ic = icon(w_buy, "clover", 30);
    lv_obj_align(w_buy_ic, LV_ALIGN_LEFT_MID, 14, 0);
    w_buy_lbl = label(w_buy, &font_text, "");
    w_row = lv_obj_create(v_sheet);
    lv_obj_remove_style_all(w_row);
    lv_obj_set_size(w_row, SW, 92);
    lv_obj_set_pos(w_row, 0, 58);
    lv_obj_set_flex_flow(w_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_hor(w_row, 14, 0);
    lv_obj_set_style_pad_top(w_row, 4, 0);
    lv_obj_set_style_pad_column(w_row, 10, 0);
    lv_obj_set_scroll_dir(w_row, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(w_row, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(w_row, LV_OBJ_FLAG_GESTURE_BUBBLE);    /* glisser fait défiler, ne quitte pas */
    for (int i = 0; i < PK_COUNT; i++) {
        w_tab[i] = press_btn(v_sheet, 64, 52, 26, lv_color_hex(0x343b50), LV_OPA_TRANSP, tab_cb, i);
        lv_obj_set_pos(w_tab[i], SW / 2 + (i * 2 - 4) * 34 + 2, 158);
        lv_obj_center(icon(w_tab[i], TI[i], 42));
    }
    w_kind = PK_COAT;
    w_sel = cur_use(PK_COAT);
    s_shift_to = SHIFT;
    hide(v_btnrow);
    hide(v_hud);
    s_tx = 0; s_ty = HOME_Y; s_pause = v_ms;
    s_a.x = 0; s_a.y = HOME_Y;
    wardrobe_fill();
}

/* ------------------------------------------------------------------ quêtes et trésors */
static void quests_build(void);

static void claim_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    bool last = false;
    if (!puca_quest_done(&m, i) || puca_quest_claimed(&m, i)) return;
    int t = puca_quest_claim(&m, i);
    last = m.q_claim == (1 << PUCA_QUESTS) - 1;
    sfx(SFX_CLOVER);
    if (last && t >= 0) treasure(t);
    else if (last) reward("clover", _("Quêtes finies !"), _("+10 trèfles"));
    save();
    quests_build();
}

static void quest_text(int type, char *b, size_t n)
{
    int g = puca_quest_goal(type);
    switch (type) {
    case PQ_WALK:    snprintf(b, n, motion_steps_on() ? _("Marche %d pas") : _("Podomètre à activer : %d pas"), g); break;
    case PQ_RUN:     snprintf(b, n, _("Course : %d m en tout"), g); break;
    case PQ_RUN_ONE: snprintf(b, n, _("Course : %d m d'une traite"), g); break;
    case PQ_WISPS:   snprintf(b, n, _("Attrape %d feux follets"), g); break;
    case PQ_FEED:    snprintf(b, n, _("Nourris-le %d fois"), g); break;
    case PQ_PET:     snprintf(b, n, _("Caresse-le %d fois"), g); break;
    default:         snprintf(b, n, "%s", _("Gagne à gauche ou droite")); break;
    }
}

static lv_obj_t *card(lv_obj_t *par, int h)
{
    lv_obj_t *c = lv_obj_create(par);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, SW - 56, h);
    lv_obj_set_style_bg_color(c, lv_color_hex(0x1a1f2d), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, 24, 0);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    ui_bubble(c);
    return c;
}

static void quests_build(void)
{
    int32_t sy = 0;
    char b[72];
    if (v_sheet) { sy = lv_obj_get_scroll_y(v_sheet); lv_obj_delete_async(v_sheet); }
    v_sheet = lv_obj_create(v_root);
    lv_obj_remove_style_all(v_sheet);
    lv_obj_set_size(v_sheet, SW, SH);
    lv_obj_set_style_bg_color(v_sheet, lv_color_hex(0x0a0c13), 0);
    lv_obj_set_style_bg_opa(v_sheet, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(v_sheet, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(v_sheet, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(v_sheet, 34, 0);
    lv_obj_set_style_pad_bottom(v_sheet, 70, 0);
    lv_obj_set_style_pad_row(v_sheet, 12, 0);
    lv_obj_set_scroll_dir(v_sheet, LV_DIR_VER);
    ui_bubble(v_sheet);

    lv_obj_t *bk = round_btn(v_sheet, 56, sheet_close_cb, 0);
    lv_obj_add_flag(bk, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_pos(bk, TOP_X, -4);
    lv_obj_set_ext_click_area(bk, 10);
    lv_obj_center(label(bk, &font_title, LV_SYMBOL_LEFT));
    lv_obj_t *l = label(v_sheet, &font_title, _("Quêtes"));
    lv_obj_set_height(l, 48);
    for (int i = 0; i < PUCA_QUESTS; i++) {
        int t = m.q_type[i], g = puca_quest_goal(t);
        bool done = puca_quest_done(&m, i), got = puca_quest_claimed(&m, i);
        lv_obj_t *c = card(v_sheet, 98);
        quest_text(t, b, sizeof b);
        l = label(c, &font_text, b);
        lv_obj_set_size(l, 236, 60);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_align(l, LV_ALIGN_TOP_LEFT, 18, 10);
        lv_obj_t *br = lv_bar_create(c);
        lv_obj_set_size(br, 224, 12);
        lv_obj_align(br, LV_ALIGN_BOTTOM_LEFT, 18, -12);
        lv_bar_set_range(br, 0, g);
        lv_bar_set_value(br, LV_MIN(m.q_prog[i], g), LV_ANIM_OFF);
        lv_obj_set_style_bg_color(br, lv_color_hex(0x3a4258), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(br, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(br, lv_color_hex(done ? 0x4CD07A : 0x6FC8FF), LV_PART_INDICATOR);
        lv_obj_remove_flag(br, LV_OBJ_FLAG_CLICKABLE);
        ui_bubble(br);
        if (got) {
            lv_obj_align(ui_label(c, &font_title, lv_color_hex(0x4CD07A), LV_SYMBOL_OK), LV_ALIGN_RIGHT_MID, -30, 0);
            lv_obj_set_style_opa(c, LV_OPA_70, 0);
        } else {
            lv_obj_t *r = press_btn(c, 86, 66, 22, lv_color_hex(done ? 0x2F8A46 : 0x262c3e), LV_OPA_COVER, claim_cb, i);
            lv_obj_align(r, LV_ALIGN_RIGHT_MID, -10, 0);
            snprintf(b, sizeof b, "+%d", puca_quest_reward(t));
            lv_obj_align(label(r, &font_text, b), LV_ALIGN_LEFT_MID, 10, 0);
            lv_obj_align(icon(r, "clover", 34), LV_ALIGN_RIGHT_MID, -8, 0);
        }
    }
    l = ui_label(v_sheet, &font_text, lv_color_hex(0xAEB8CC), _("Les trois finies : un trésor"));

    int n = 0;
    for (int i = 0; i < PUCA_TREASURES; i++) n += m.treasures >> i & 1;
    snprintf(b, sizeof b, _("Trésors %d/%d"), n, PUCA_TREASURES);
    l = label(v_sheet, &font_title, b);
    lv_obj_set_style_pad_top(l, 14, 0);
    lv_obj_t *g = card(v_sheet, 4 * 84 + 24);
    for (int i = 0; i < PUCA_TREASURES; i++) {
        bool has = m.treasures >> i & 1;
        lv_obj_t *im = icon(g, TR_ICON[i], 66);
        lv_obj_set_pos(im, 36 + (i % 3) * 108, 21 + (i / 3) * 84);
        if (!has) {                                           /* silhouette */
            lv_obj_set_style_image_recolor(im, lv_color_hex(0x3a4258), 0);
            lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
        }
    }
    /* chiffres */
    lv_obj_t *c = card(v_sheet, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(c, 18, 0);
    uint32_t h = wclock_time_valid() && alive() ? puca_age_h(&m, time(NULL)) : 0;
    snprintf(b, sizeof b, _("Âge : %lu j"), (unsigned long)(h / 24));
    l = label(c, &font_text, "");
    char s[200];
    int k = snprintf(s, sizeof s, "%s\n", b);
    k += snprintf(s + k, sizeof s - (size_t)k, _("Jours d'affilée : %u"), (unsigned)m.streak);
    k += snprintf(s + k, sizeof s - (size_t)k, "\n");
    k += snprintf(s + k, sizeof s - (size_t)k, _("Record : %lu m"), (unsigned long)m.best);
    k += snprintf(s + k, sizeof s - (size_t)k, "\n");
    snprintf(s + k, sizeof s - (size_t)k, _("Couru en tout : %lu m"), (unsigned long)m.run_total);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_line_space(l, 8, 0);
    lv_obj_update_layout(v_sheet);
    lv_obj_scroll_to_y(v_sheet, sy, LV_ANIM_OFF);
}

static void quest_cb(lv_event_t *e)
{
    if (a_kind != A_IDLE || v_sheet) return;
    model_update();
    reward_close();
    quests_build();
}

/* ------------------------------------------------------------------ boutons */
enum { B_FEED, B_PLAY, B_CARE, B_LIGHT };

static void act_cb(lv_event_t *e)
{
    int a = (int)(intptr_t)lv_event_get_user_data(e);
    if (a_kind != A_IDLE || !alive() || s_ld != LD_DONE) return;
    time_t now = time(NULL);
    switch (a) {
    case B_FEED: {
        if (asleep()) { refuse(PR_ASLEEP); return; }
        const char *const ic[2] = { "apple", "cake" }, *const tx[2] = { _("Pomme"), _("Gâteau") }, *const su[2] = { NULL, "1" };
        two_tiles(ic, tx, su, feed_choice_cb);
        return;
    }
    case B_PLAY: {
        puca_res_t r = puca_play_ok(&m, now, tz());
        if (r != PR_OK && r != PR_TIRED) { refuse(r); return; }
        char b[24];
        snprintf(b, sizeof b, "%lu m", (unsigned long)m.best);
        const char *const ic[2] = { m.stage == PS_ADULT ? FORM_ICON[puca_form(&m) & 3] : "f_horse", "ball" }, *const tx[2] = { _("Course sauvage"), _("Gauche ou droite") }, *const su[2] = { m.best ? b : NULL, NULL };
        two_tiles(ic, tx, su, play_choice_cb);
        return;
    }
    case B_CARE:                             /* soigner s'il est malade, sinon laver */
        if (puca_heal(&m) == PR_OK) { save(); anim(A_HEAL); sfx(SFX_HEAL); break; }
        if (m.poops) {
            int n = m.poops;
            puca_clean(&m);
            save();
            m.poops = (uint8_t)n;            /* affichées jusqu'au passage des bulles */
            anim(A_CLEAN); sfx(SFX_CLEAN);
            break;
        }
        say(_("Il va très bien"), 1400);
        return;
    case B_LIGHT:
        if (puca_bedtime(&m, now, tz()) == PR_TOO_EARLY) { say(_("Trop tôt pour dormir"), 1600); return; }
        save(); sfx(SFX_LIGHT);
        light(true);
        break;
    }
    refresh_ui();
}

static void zone_cb(lv_event_t *e)
{
    lv_indev_t *in = lv_indev_active();
    lv_point_t p;
    if (!in || s_ld != LD_DONE) return;
    lv_indev_get_point(in, &p);
    lv_event_code_t c = lv_event_get_code(e);
    s_fing_until = v_ms + (c == LV_EVENT_PRESSED || c == LV_EVENT_PRESSING ? 600 : 900);
    const int ox = s_fing_x, oy = s_fing_y;
    s_fing_x = p.x; s_fing_y = p.y;
    if (c == LV_EVENT_PRESSED) {
        s_stroke = 0;
        float x, y, w;
        if (m.find && alive() && a_kind == A_IDLE && !asleep() && p3_project(FIND_X, FIND_Y, .1f, &x, &y, &w) &&
            fabsf(p.x - x) < 52 && fabsf(p.y - y) < 52) {     /* le coffre */
            int cl, t = puca_find_open(&m, time(NULL), &cl);
            save();
            for (int i = 0; i < 16; i++) part(FIND_X, FIND_Y, .2f, 1.2f, frand(.8f, 2.4f), 2.4f, .11f, 1, i & 1 ? 0xFE86 : 0xFFF5);
            if (t >= 0) treasure(t);
            else {
                char b[40];
                snprintf(b, sizeof b, _("+%d trèfles"), cl);
                reward("clover", _("Trouvé !"), b);
                sfx(SFX_CLOVER);
            }
            buzz();
            refresh_ui();
        }
        if (m.stage == PS_EGG && a_kind != A_HATCH && wclock_time_valid()) {
            if (puca_egg_tap(&m, time(NULL))) { save(); anim(A_HATCH); sfx(SFX_HATCH); buzz(); hide(v_hint); }
            else { anim(A_EGGTAP); sfx(SFX_TAP); part(0, -.2f, .7f, .8f, 1, 2, .1f, .6f, 0xFF59); }
            refresh_ui();
        }
        return;
    }
    if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
        if (s_petting) { s_petting = false; actor_act(&s_a, ACT_IDLE); s_pause = v_ms + 1500; }
        return;
    }
    if (!alive() || a_kind != A_IDLE || asleep() || v_sheet) return;
    /* caresse : le doigt glisse sur lui */
    float hx, hy;
    head_px(&hx, &hy);
    float bx, by, w;
    if (!p3_project(s_a.x, s_a.y, actor_height(&s_a) * .4f, &bx, &by, &w)) return;
    if (p.x < LV_MIN(hx, bx) - 80 || p.x > LV_MAX(hx, bx) + 80 || p.y < hy - 70) return;
    int d = LV_ABS(p.x - ox) + LV_ABS(p.y - oy);
    if (d > 150) return;
    s_stroke += d;
    if (s_stroke > 24) s_petting = true;
    if (s_stroke > 190) {
        s_stroke = 25;
        uint32_t lv = m.level;
        puca_pet(&m);
        fly("heart", hx + frand(-50, 50), hy - 10);
        sfx(SFX_PURR);
        if (lv != m.level || puca_quest_ready(&m)) refresh_ui();
    }
}

static void new_egg_cb(lv_event_t *e)
{
    memset(s_part, 0, sizeof s_part);
    puca_new(&m);
    save();
    hide(v_gone);
    show(v_btnrow, true);
    dress();
    light(true);
    refresh_ui();
}

static void spk_cb(lv_event_t *e)
{
    m.sound = !m.sound;
    save();
    refresh_ui();
    if (m.sound) puca_sfx(SFX_TAP);
}

static void back_cb(lv_event_t *e) { app_close(); }

/* ------------------------------------------------------------------ zones à redessiner */
/* Tant que l'app est affichée, toute zone à redessiner prend la largeur de
 * l'écran : la dalle ne reçoit que des bandes pleine largeur, jamais de
 * fenêtres étroites côte à côte, qui laissaient des pixels parasites (0.3.10). */
static bool s_wide;

static void wide_cb(lv_event_t *e)
{
    lv_area_t *a = lv_event_get_param(e);
    a->x1 = 0;
    a->x2 = SW - 1;
}

static void wide_inval(bool on)
{
    lv_display_t *d = lv_display_get_default();
    if (!d || on == s_wide) return;
    if (on) lv_display_add_event_cb(d, wide_cb, LV_EVENT_INVALIDATE_AREA, NULL);
    else lv_display_remove_event_cb_with_user_data(d, wide_cb, NULL);
    s_wide = on;
}

/* ------------------------------------------------------------------ interface */
static void refresh_ui(void)
{
    if (!v_root || !v_home) return;
    char b[48];
    const char *n = m.stage == PS_EGG ? _("Œuf") : m.stage == PS_BABY ? _("Bébé") : m.stage == PS_TEEN ? _("Jeune") : m.stage == PS_GONE ? "" : _(FORM_NAME[puca_form(&m) & 3]);
    if (alive()) snprintf(b, sizeof b, _("%s · niv. %d"), n, m.level);
    else snprintf(b, sizeof b, "%s", n);
    lv_label_set_text(v_stage, b);
    show(v_stage, b[0] != 0);
    show(v_xp, alive());
    lv_obj_update_layout(v_stage);
    lv_obj_align_to(v_xp, v_stage, LV_ALIGN_BOTTOM_MID, 0, 8);
    lv_bar_set_value(v_xp, (int)(m.xp * 100 / puca_xp_need(m.level)), LV_ANIM_ON);
    lv_label_set_text(v_spk_lbl, m.sound ? LV_SYMBOL_VOLUME_MAX : LV_SYMBOL_MUTE);

    bool al = alive();
    snprintf(b, sizeof b, "%u", (unsigned)m.clovers);
    lv_label_set_text(v_clov_lbl, b);
    show(v_clov, al);
    show(v_quest, al);
    show(v_qdot, puca_quest_ready(&m));

    const uint16_t vals[3] = { m.hunger, m.mood, m.energy };
    for (int i = 0; i < 3; i++) lv_bar_set_value(v_bar[i], al ? vals[i] / 10 : 0, LV_ANIM_ON);

    bool sl = asleep();
    bool eve = wclock_time_valid() && puca_evening(time(NULL), tz());
    const bool en[4] = { al && !sl, al && !sl && !m.sick, al && (m.poops > 0 || m.sick), al && (sl || eve) };
    for (int i = 0; i < 4; i++) lv_obj_set_style_opa(v_btn[i], en[i] ? LV_OPA_COVER : LV_OPA_50, 0);
    lv_obj_set_style_bg_color(v_btn[B_CARE], m.sick ? lv_color_hex(0x6a2fa0) : m.poops >= 2 ? lv_color_hex(0x2a6a9a) : c_btn(), 0);
    lv_obj_set_style_bg_opa(v_btn[B_CARE], m.sick || m.poops >= 2 ? LV_OPA_90 : LV_OPA_60, 0);
    const lv_image_dsc_t *d = pk_icon(m.sick ? "potion" : "drop", 54);
    if (d) lv_image_set_src(v_care_img, d);
    d = pk_icon(m.light_off ? "sun" : "moon", 54);
    if (d) lv_image_set_src(v_light_img, d);

    show(v_hint, m.stage == PS_EGG && a_kind != A_HATCH);
    if (m.stage == PS_GONE) { show(v_gone, true); hide(v_btnrow); }
    show(v_noclock, !wclock_time_valid());
}

/* ce qui s'est passé pendant l'absence (ou depuis la dernière mise à jour) */
static void handle_events(void)
{
    char b[56];
    if (!v_home) return;
    if (m.events & PE_LEVEL) {
        snprintf(b, sizeof b, "+3");
        const char *what = NULL;
        for (int k = 0; k < PK_COUNT && !what; k++)           /* ce que ce niveau ouvre */
            for (int i = 1; i < puca_shop_count(k); i++)
                if (puca_shop(k, i).level == m.level && (k != PK_FORM || m.form != i)) { what = item_name(k, i); break; }
        char t[40];
        snprintf(t, sizeof t, _("Niveau %d"), m.level);
        if (what) snprintf(b, sizeof b, _("Débloqué : %s"), what);
        else snprintf(b, sizeof b, _("+%d trèfles"), 3);
        reward("trophy", t, b);
        sfx(SFX_LEVEL);
    }
    if (m.events & PE_GONE) {
        memset(s_part, 0, sizeof s_part);
        show(v_gone, true);
    } else if ((m.events & PE_EVOLVED) || (m.stage != m.prev_stage && m.stage >= PS_TEEN && m.stage <= PS_ADULT)) {
        a_from = af_of(m.prev_stage == PS_EGG || m.prev_stage >= m.stage ? m.stage - 1 : m.prev_stage, 0);
        s_a.x = 0; s_a.y = HOME_Y;
        anim(A_EVOLVE);
        dress();
        actor_act(&s_a, ACT_IDLE);
        s_face = -1.0f;
        sfx(SFX_EVOLVE);
        say(_("Il grandit !"), 3400);
    } else if (m.events & PE_SICK) {
        say(_("Il est tombé malade"), 2400);
    } else if ((m.events & PE_FIND) && !asleep()) {
        say(_("Il a déterré quelque chose !"), 2800);
        sfx(SFX_RIGHT);
    } else if (m.events & PE_CLOVER) {
        say(_("Des trèfles grâce à tes pas !"), 2000);
        sfx(SFX_CLOVER);
    }
    if (m.events & PE_GIFT) {
        snprintf(b, sizeof b, _("Jour %u : +%u trèfles"), (unsigned)m.streak, (unsigned)m.gift);
        reward("clover", _("Cadeau du jour"), b);
    }
    m.events = 0;
    save();
}

/* chargement en plusieurs fois : l'app s'ouvre sans figer la montre */
static void load_step(void)
{
    if (s_ld == LD_ENGINE) {
        if (!s_fb && (s_fb = ps_alloc(SW * SH * 2))) memset(s_fb, 0, SW * SH * 2);
        if (!s_fb || !p3_init()) { s_ld = LD_FAIL; return; }
        if (s_shown) p3_worker(true);
        s_fb_dsc = (lv_image_dsc_t){ .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = SW, .h = SH, .stride = SW * 2 },
                                     .data_size = SW * SH * 2, .data = (const uint8_t *)s_fb };
        lv_image_set_src(v_bg, &s_fb_dsc);
        s_ld = LD_SCENE; s_ld_step = 0;
    } else if (s_ld == LD_SCENE) {
        s_ld_step = scene_load(cur_use(PK_SCENE), s_ld_step);
        if (s_ld_step < 0) s_ld = LD_FAIL;
        else if (!s_ld_step) { s_ld = LD_PAINT; s_ld_rows = 0; light(true); }
    }
}

static void fail_ui(void)
{
    s_ld = LD_FAIL + 1;
    lv_obj_t *l = label(v_root, &font_text, _("Mémoire insuffisante"));
    lv_obj_center(l);
}

static void veil_done(lv_anim_t *a) { if (v_veil) { lv_obj_delete(v_veil); v_veil = NULL; } }
static void veil_cb(void *o, int32_t v) { lv_obj_set_style_bg_opa(o, (lv_opa_t)v, 0); }

static void tick_cb(lv_timer_t *t)
{
    int64_t now = esp_timer_get_time();
    float dt = clampf((now - v_last_us) * 1e-6f, .010f, .070f);
    v_last_us = now;
    v_ms += (uint32_t)(dt * 1000 + .5f);
    if (s_running) { run_tick(dt); return; }
    if (s_ld == LD_FAIL) fail_ui();
    if (s_ld > LD_FAIL) return;
    if (s_ld < LD_PAINT) load_step();
    if (v_veil && s_ld < LD_PAINT) return;                    /* première ouverture : rien à montrer encore */

    int y0 = 0, y1 = 0;
    if (s_ld == LD_PAINT) {                                   /* nouveau décor : par larges bandes */
        scene_work(56, &y0, &y1);
        s_ld_rows += y1 - y0;
        if (s_ld_rows >= SH) {
            s_ld = LD_DONE;
            if (v_veil) {
                s_first = true;
                handle_events();
                refresh_ui();
                lv_anim_t a;
                lv_anim_init(&a);
                lv_anim_set_var(&a, v_veil);
                lv_anim_set_exec_cb(&a, veil_cb);
                lv_anim_set_values(&a, 255, 0);
                lv_anim_set_duration(&a, 350);
                lv_anim_set_completed_cb(&a, veil_done);
                lv_anim_start(&a);
            }
        } else if (v_veil) return;
    } else if (s_ld == LD_DONE) scene_work(3, &y0, &y1);      /* le ciel vit : un passage en 6 s */

    if (fabsf(s_shift - s_shift_to) > .5f) { s_shift += (s_shift_to - s_shift) * clampf(dt * 11, 0, 1); s_first = true; }
    else if (s_shift != s_shift_to) { s_shift = s_shift_to; s_first = true; }
    step_puca(dt);
    /* panneau plein écran : inutile de dessiner dessous */
    if (!v_sheet || s_shift_to > 0 || s_first) render(y0, y1);
    if (s_ld == LD_DONE && v_ms / 1000 != (v_ms - (uint32_t)(dt * 1000)) / 1000) light(false);
    if (v_msg_until && v_ms >= v_msg_until) { hide(v_msg); v_msg_until = 0; }
    static uint32_t s_upd;
    if (v_ms - s_upd >= 20000 && a_kind == A_IDLE && s_ld == LD_DONE) {        /* toutes les 20 s */
        s_upd = v_ms;
        model_update();
    }
    if (m.events && a_kind == A_IDLE && s_ld == LD_DONE && !v_sheet) { handle_events(); refresh_ui(); }
    reward_step();
}

/* ------------------------------------------------------------------ construction */
static lv_obj_t *bubble(lv_obj_t *par, const char *txt)
{
    lv_obj_t *l = label(par, &font_text, "");
    lv_obj_set_style_bg_color(l, lv_color_hex(0x0b0d14), 0);
    lv_obj_set_style_bg_opa(l, LV_OPA_80, 0);
    lv_obj_set_style_radius(l, 18, 0);
    lv_obj_set_style_pad_hor(l, 16, 0);
    lv_obj_set_style_pad_ver(l, 8, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    bubble_text(l, txt);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, MSG_Y);
    hide(l);
    return l;
}

static lv_obj_t *layer(lv_obj_t *par)                         /* conteneur plein écran, transparent aux touchers */
{
    lv_obj_t *o = lv_obj_create(par);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, SW, SH);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    ui_bubble(o);
    return o;
}

static void free_pack(void *p);

static void create(lv_obj_t *scr)
{
    load();
    lv_async_call_cancel(free_pack, NULL);                    /* rouverte aussitôt : les icônes resservent */
    v_ms = 0; v_msg_until = 0; s_fing_until = 0;
    a_kind = A_IDLE;
    s_ld = LD_ENGINE; s_ld_step = 0;
    s_rwn = 0; s_petting = s_running = false;
    s_shift = s_shift_to = 0;
    s_first = true;
    memset(s_part, 0, sizeof s_part);
    memset(&s_a, 0, sizeof s_a);
    s_a.next_blink = 2; s_a.scale = 1;
    s_a.yaw = s_face = -1.0f;
    s_a.y = HOME_Y; s_tx = .3f; s_ty = .3f; s_pause = 4000;

    /* tout l'écran, coins compris */
    v_root = lv_obj_create(scr);
    lv_obj_remove_style_all(v_root);
    lv_obj_set_size(v_root, SW, SH);
    lv_obj_set_pos(v_root, -UI_PAD_X, -UI_PAD_Y);
    lv_obj_set_style_bg_color(v_root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(v_root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(v_root, LV_OBJ_FLAG_SCROLLABLE);
    ui_bubble(v_root);
    v_home = layer(v_root);
    v_bg = lv_image_create(v_home);
    lv_obj_set_pos(v_bg, 0, 0);
    v_veil = layer(v_home);
    lv_obj_set_style_bg_color(v_veil, lv_color_hex(0x0a0c18), 0);
    lv_obj_set_style_bg_opa(v_veil, LV_OPA_COVER, 0);

    /* la créature : zone à caresser (glisser dessus ne quitte pas l'app) */
    v_zone = layer(v_home);
    lv_obj_set_size(v_zone, 340, 190);
    lv_obj_set_pos(v_zone, 35, 186);
    lv_obj_add_flag(v_zone, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(v_zone, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(v_zone, zone_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(v_zone, zone_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(v_zone, zone_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(v_zone, zone_cb, LV_EVENT_PRESS_LOST, NULL);
    for (int i = 0; i < NFLY; i++) {
        s_fly[i] = (fly_t){ .o = lv_image_create(v_home) };
        hide(s_fly[i].o);
    }

    /* barre du haut : retour, stade et niveau (avec l'expérience), son */
    v_hud = layer(v_home);
    lv_obj_t *bk = round_btn(v_hud, 56, back_cb, 0);
    lv_obj_set_pos(bk, TOP_X, TOP_CY - 28);
    lv_obj_set_ext_click_area(bk, 10);
    lv_obj_center(label(bk, &font_title, LV_SYMBOL_LEFT));
    v_stage = label(v_hud, &font_text, "");
    lv_obj_set_style_bg_color(v_stage, c_btn(), 0);
    lv_obj_set_style_bg_opa(v_stage, LV_OPA_60, 0);
    lv_obj_set_style_radius(v_stage, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_hor(v_stage, 16, 0);
    lv_obj_set_style_pad_top(v_stage, 5, 0);
    lv_obj_set_style_pad_bottom(v_stage, 14, 0);
    lv_obj_align(v_stage, LV_ALIGN_TOP_MID, 0, TOP_CY - 22);
    v_xp = lv_bar_create(v_hud);
    lv_obj_set_size(v_xp, 110, 5);
    lv_obj_set_style_bg_color(v_xp, lv_color_hex(0x40444f), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(v_xp, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(v_xp, lv_color_hex(0xFFD86A), LV_PART_INDICATOR);
    lv_obj_remove_flag(v_xp, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *sp = round_btn(v_hud, 56, spk_cb, 0);
    lv_obj_set_pos(sp, SW - TOP_X - 56, TOP_CY - 28);
    lv_obj_set_ext_click_area(sp, 10);
    v_spk_lbl = label(sp, &font_text, LV_SYMBOL_VOLUME_MAX);
    lv_obj_center(v_spk_lbl);

    /* jauges : satiété, humeur, énergie */
    static const char *const gi[3] = { "apple", "heart", "bolt" };
    static const uint32_t gc[3] = { 0xff7a5a, 0xff5a8a, 0xffd84a };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *p = pill(v_hud, GAUGE_W, 44);
        lv_obj_set_pos(p, GAUGE_X + i * (GAUGE_W + 8), GAUGE_Y);
        lv_obj_align(icon(p, gi[i], 34), LV_ALIGN_LEFT_MID, 7, 0);
        v_bar[i] = lv_bar_create(p);
        lv_obj_set_size(v_bar[i], GAUGE_W - 58, 14);
        lv_obj_align(v_bar[i], LV_ALIGN_LEFT_MID, 45, 0);
        lv_bar_set_range(v_bar[i], 0, 100);
        lv_obj_set_style_bg_color(v_bar[i], lv_color_hex(0x40444f), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(v_bar[i], LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(v_bar[i], lv_color_hex(gc[i]), LV_PART_INDICATOR);
        lv_obj_set_style_radius(v_bar[i], 7, LV_PART_MAIN);
        lv_obj_set_style_radius(v_bar[i], 7, LV_PART_INDICATOR);
        lv_obj_set_style_anim_duration(v_bar[i], 400, 0);
        ui_bubble(v_bar[i]);
    }

    /* trèfles : ouvre la garde-robe ; parchemin : quêtes et trésors */
    v_clov = press_btn(v_home, 128, 50, 25, c_btn(), LV_OPA_60, wardrobe_cb, 0);
    lv_obj_set_pos(v_clov, GAUGE_X, CLOV_Y);
    lv_obj_set_ext_click_area(v_clov, 6);
    lv_obj_align(icon(v_clov, "clover", 36), LV_ALIGN_LEFT_MID, 9, 0);
    v_clov_lbl = label(v_clov, &font_text, "0");
    lv_obj_align(v_clov_lbl, LV_ALIGN_LEFT_MID, 50, 0);
    lv_obj_align(icon(v_clov, "hanger", 34), LV_ALIGN_RIGHT_MID, -8, 0);
    v_quest = press_btn(v_hud, 62, 50, 25, c_btn(), LV_OPA_60, quest_cb, 0);
    lv_obj_set_pos(v_quest, SW - GAUGE_X - 62, CLOV_Y);
    lv_obj_set_ext_click_area(v_quest, 8);
    lv_obj_center(icon(v_quest, "scroll", 38));
    v_qdot = lv_obj_create(v_quest);
    lv_obj_remove_style_all(v_qdot);
    lv_obj_set_size(v_qdot, 16, 16);
    lv_obj_set_style_radius(v_qdot, 8, 0);
    lv_obj_set_style_bg_color(v_qdot, C_BAD, 0);
    lv_obj_set_style_bg_opa(v_qdot, LV_OPA_COVER, 0);
    lv_obj_align(v_qdot, LV_ALIGN_TOP_RIGHT, -4, 2);

    /* messages */
    v_msg = bubble(v_home, "");
    v_hint = bubble(v_home, _("Touche l'œuf pour le réchauffer"));

    /* actions : quatre gros boutons ronds */
    v_btnrow = layer(v_home);
    lv_obj_set_size(v_btnrow, SW, BTN_D + 8);
    lv_obj_set_pos(v_btnrow, 0, BTN_CY - BTN_D / 2 - 4);
    static const char *const bi[4] = { "apple", "ball", "drop", "moon" };
    for (int i = 0; i < 4; i++) {
        v_btn[i] = round_btn(v_btnrow, BTN_D, act_cb, i);
        lv_obj_set_pos(v_btn[i], SW / 2 + (i * 2 - 3) * BTN_STEP / 2 - BTN_D / 2, 4);
        lv_obj_t *im = icon(v_btn[i], bi[i], 54);
        lv_obj_center(im);
        if (i == B_CARE) v_care_img = im;
        if (i == B_LIGHT) v_light_img = im;
    }
    v_gamerow = layer(v_home);
    lv_obj_set_size(v_gamerow, SW, BTN_D + 8);
    lv_obj_set_pos(v_gamerow, 0, BTN_CY - BTN_D / 2 - 4);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = press_btn(v_gamerow, 158, BTN_D, BTN_D / 2, C_ACC, LV_OPA_90, guess_cb, i ? 1 : -1);
        lv_obj_set_pos(b, i ? SW / 2 + 6 : SW / 2 - 6 - 158, 4);
        lv_obj_center(ui_label(b, &font_title, C_ON_ACC, i ? LV_SYMBOL_RIGHT : LV_SYMBOL_LEFT));
    }
    hide(v_gamerow);

    /* parti : nouvel œuf */
    v_gone = layer(v_home);
    lv_obj_t *gl = bubble(v_gone, _("Ton púca est retourné au tertre des fées."));
    show(gl, true);
    lv_obj_t *nb = press_btn(v_gone, 260, BTN_D, BTN_D / 2, C_ACC, LV_OPA_COVER, new_egg_cb, 0);
    lv_obj_align(nb, LV_ALIGN_TOP_MID, 0, BTN_CY - BTN_D / 2);
    lv_obj_center(ui_label(nb, &font_title, C_ON_ACC, _("Nouvel œuf")));
    hide(v_gone);
    v_noclock = bubble(v_home, _("Heure inconnue : connecte l'iPhone"));
    refresh_ui();
}

static void free_pack(void *p) { pk_free(); }

static void destroy(void)
{
    if (v_tmr) { lv_timer_delete(v_tmr); v_tmr = NULL; }
    wide_inval(false);
    puca_sfx_session(false);
    if (v_veil) lv_anim_delete(v_veil, veil_cb);
    run_close();
    s_running = false;
    save();
    for (int i = 0; i < NFLY; i++) s_fly[i].o = NULL;
    v_root = v_home = v_hud = v_bg = v_zone = v_msg = v_hint = v_stage = v_xp = v_spk_lbl = v_clov = v_clov_lbl = NULL;
    v_btnrow = v_gamerow = v_gone = v_noclock = v_light_img = v_care_img = v_quest = v_qdot = NULL;
    v_sheet = v_reward = v_veil = NULL;
    for (int i = 0; i < 3; i++) v_bar[i] = NULL;
    for (int i = 0; i < 4; i++) v_btn[i] = NULL;
    for (int i = 0; i < PK_COUNT; i++) s_try[i] = -1;
    s_ld = LD_ENGINE;
    s_a.mesh = NULL;
    p3_worker(false);
    p3_free();
    actor_free();
    scene_free();
    heap_caps_free(s_fb);
    s_fb = NULL;
    /* les icônes sont encore citées par les objets LVGL, détruits juste après */
    lv_async_call(free_pack, NULL);
}

static void on_show(void)
{
    if (!v_root) return;
    load();
    s_shown = true;
    model_update();
    v_last_us = esp_timer_get_time();
    if (!v_tmr) v_tmr = lv_timer_create(tick_cb, TICK_MS, NULL);
    else lv_timer_resume(v_tmr);
    power_hold_active(true);
    if (s_ld != LD_ENGINE) p3_worker(true);
    wide_inval(true);
    if (s_ld == LD_DONE && !s_running) light(false);
    refresh_ui();
}

static void on_hide(void)
{
    if (!s_shown) return;
    s_shown = false;
    if (v_tmr) lv_timer_pause(v_tmr);
    wide_inval(false);
    power_hold_active(false);
    puca_sfx_session(false);
    p3_worker(false);
    if (s_running) run_stop();                                /* comptée telle quelle, le bilan attend */
    else if (v_sheet) sheet_close();
    if (a_kind == A_GAME) {                                   /* partie interrompue : comptée telle quelle */
        if (g_phase < 2) puca_play_done(&m, g_wins, G_ROUNDS);
        hide(v_gamerow);
        show(v_btnrow, m.stage != PS_GONE);
    }
    if (a_kind == A_CLEAN) m.poops = 0;
    if (a_kind == A_EVOLVE) m.prev_stage = m.stage;
    if (a_kind != A_IDLE) { finish_anim(); dress(); }
    s_petting = false;
    save();
}

/* retour : ferme d'abord ce qui est ouvert */
static bool on_back(void)
{
    if (s_running) { if (v_sheet) run_leave(); else run_stop(); return true; }
    if (v_sheet) { sheet_close(); return true; }
    return false;
}

static bool in_run(void) { return s_running && !v_sheet; }

const app_t app_puca = {
    .name = "Púca",
    .icon = SYM_GHOST,
    .color = 0x7C5CFF,
    .create = create,
    .destroy = destroy,
    .on_show = on_show,
    .on_hide = on_hide,
    .on_back = on_back,
    .keep_screen_on = in_run,
    .no_interrupt = in_run,
};
