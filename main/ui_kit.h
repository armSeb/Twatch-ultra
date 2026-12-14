/*
 * ui_kit.h — briques d'interface partagées par l'UI système et les apps.
 *
 * Tout appel se fait depuis la tâche app (seule propriétaire de LVGL).
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "lvgl.h"
#include "fonts/fonts.h"
#include "ui_geom.h"

/* palette système : celle du thème actif (ui_theme_set). Les couleurs
 * d'état (C_OK, C_WARN, C_BAD) ne changent pas d'un thème à l'autre. */
typedef struct {
    lv_color_t bg, fg, dim, off, card, acc, on_acc;   /* on_acc : texte posé sur C_ACC */
    lv_color_t acc_hi;                                /* accent appuyé (plus clair) */
    lv_color_t sel;                                   /* fond sombre teinté : choix courant, bulle envoyée */
    lv_color_t top;                                   /* haut du fond en dégradé (vers bg) */
    lv_color_t card2;                                 /* bas des cartes en dégradé */
    lv_color_t acc2;                                  /* liseré, ornement, bas des pastilles */
    const lv_font_t *title;                           /* police des titres d'écran */
    uint8_t rim;                                      /* cartes cerclées d'un liseré (Pub, Rétro) */
    uint8_t glow;                                     /* halo sous l'élément actif (Digital) */
} ui_pal_t;
extern ui_pal_t g_ui_pal;
enum { THEME_PUB = 0, THEME_RETRO, THEME_DIGITAL, THEME_N };
#define C_BG     (g_ui_pal.bg)
#define C_FG     (g_ui_pal.fg)
#define C_DIM    (g_ui_pal.dim)
#define C_OFF    (g_ui_pal.off)
#define C_CARD   (g_ui_pal.card)
#define C_ACC    (g_ui_pal.acc)
#define C_ON_ACC (g_ui_pal.on_acc)
#define C_ACC_HI (g_ui_pal.acc_hi)
#define C_SEL    (g_ui_pal.sel)
#define C_OK    lv_color_hex(0x22C55E)
#define C_WARN  lv_color_hex(0xF59E0B)
#define C_BAD   lv_color_hex(0xEF4444)

/* icônes (Font Awesome, présentes dans font_text et font_title) */
#define SYM_COMMENTS  "\xEF\x82\x86"   /* U+F086 */
#define SYM_EYE       "\xEF\x81\xAE"   /* U+F06E */
#define SYM_STOPWATCH "\xEF\x8B\xB2"   /* U+F2F2 */
#define SYM_HOURGLASS "\xEF\x89\x92"   /* U+F252 */
#define SYM_BULB      "\xEF\x83\xAB"   /* U+F0EB */
#define SYM_MOON      "\xEF\x86\x86"   /* U+F186 */
#define SYM_SLIDERS   "\xEF\x87\x9E"   /* U+F1DE */
#define SYM_GRID      "\xEF\x80\x8A"   /* U+F00A */
#define SYM_TV        "\xEF\x89\xAC"   /* U+F26C */
#define SYM_TOWER     "\xEF\x94\x99"   /* U+F519 */
#define SYM_WIFI      "\xEF\x87\xAB"   /* U+F1EB */
#define SYM_LOCK      "\xEF\x80\xA3"   /* U+F023 */
#define SYM_CHART     "\xEF\x87\xBE"   /* U+F1FE */
#define SYM_HEADPHONES "\xEF\x80\xA5"  /* U+F025 */
#define SYM_PODCAST   "\xEF\x8B\x8E"   /* U+F2CE */
#define SYM_WALK      "\xEF\x95\x94"   /* U+F554 */
#define SYM_GHOST     "\xEF\x9B\xA2"   /* U+F6E2 */
#define SYM_ROCKET    "\xEF\x84\xB5"   /* U+F135 */
#define SYM_PLANE     "\xEF\x81\xB2"   /* U+F072 */
#define SYM_KEYPAD    "\xEF\x80\x8A"   /* U+F00A */
#define SYM_PEN       "\xEF\x8C\x84"   /* U+F304 */
#define SYM_POINTER   "\xEF\x89\x85"   /* U+F245 */
#define SYM_SILENT    "\xEF\x87\xB6"   /* U+F1F6, cloche barrée : mode silencieux */
#define SYM_SATELLITE "\xEF\x9E\xBF"   /* U+F7BF */
#define SYM_MAP       "\xEF\x89\xB9"   /* U+F279, carte : app Cartes */
#define SYM_PLUS      "\xEF\x81\xA7"   /* U+F067, zoom avant */
#define SYM_MINUS     "\xEF\x81\xA8"   /* U+F068, zoom arrière */
#define SYM_LOCATE    "\xEF\x84\xA4"   /* U+F124, flèche de position : recentrer la carte */
#define SYM_MIC       "\xEF\x84\xB0"   /* U+F130, micro : magnétophone */

#define UI_ANIM_MS 140

/* écran plein (fond noir, gestes de navigation système déjà branchés) */
lv_obj_t *ui_screen(void);
lv_obj_t *ui_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *text);
lv_obj_t *ui_button(lv_obj_t *parent, const char *text, lv_color_t bg, lv_event_cb_t cb, void *user_data);
lv_obj_t *ui_container(lv_obj_t *parent);
/* fond accent (on) ou off_bg, texte des labels enfants assorti (C_ON_ACC sur l'accent) */
void      ui_acc_fill(lv_obj_t *obj, bool on, lv_color_t off_bg);
/* fond opaque du thème (dégradé du haut de l'écran) pour un panneau posé à y
 * (coordonnées de l'écran, sous la marge) ; remplace bg_color = C_BG */
void      ui_bg(lv_obj_t *obj, int y, int h);
/* idem pour un objet dessiné hors écran (image figée d'un cadran) qui sera
 * affiché en (ox, oy) : la trame raccorde avec celle de l'écran */
void      ui_bg_at(lv_obj_t *obj, int y, int h, int ox, int oy);
/* fond uni hors thème (lampe, jeux plein écran) : retire le dégradé tramé */
void      ui_bg_solid(lv_obj_t *obj, lv_color_t c);
/* style « carte » du thème : dégradé vertical et liseré (sur fond C_CARD) */
void      ui_card(lv_obj_t *obj);
void      ui_bubble(lv_obj_t *obj);          /* laisse remonter les gestes au parent */
void      ui_toast(const char *text);        /* message bref par-dessus n'importe quel écran */
/* en-tête « ‹ Titre » qui ramène à l'écran d'origine ; renvoie la hauteur occupée */
int       ui_header(lv_obj_t *scr, const char *title);
/* choix exclusif (boutons segmentés) ; map terminée par "" ; LV_EVENT_VALUE_CHANGED */
lv_obj_t *ui_segmented(lv_obj_t *parent, const char *const *map, lv_event_cb_t cb);
/* contrôles de chaque bouton segmenté, à remettre après lv_buttonmatrix_set_map() */
#define UI_SEG_CTRL (LV_BUTTONMATRIX_CTRL_CHECKABLE | LV_BUTTONMATRIX_CTRL_CLICK_TRIG)
/* curseur : un geste vertical parti de lui ne change pas sa valeur */
void      ui_slider_guard(lv_obj_t *slider);
/* question oui / non par-dessus l'écran courant ; cb(true) si confirmé */
void      ui_confirm(const char *question, const char *detail, const char *yes, lv_color_t yes_bg,
                     void (*cb)(bool ok, void *ud), void *ud);
/* apps Internet (Radio, WebRX) : le Wi-Fi n'est pas allumé tout seul en
 * entrant. ui_wifi_needed() : le Wi-Fi global n'est pas déjà en client.
 * ui_wifi_gate() : panneau opaque sous la barre du haut (top) avec un gros
 * bouton « Activer le Wi-Fi » (cb) ; ui_wifi_gate_show() l'affiche à jour. */
bool      ui_wifi_needed(void);
lv_obj_t *ui_wifi_gate(lv_obj_t *scr, int top, lv_color_t accent, lv_event_cb_t cb);
void      ui_wifi_gate_show(lv_obj_t *gate);
