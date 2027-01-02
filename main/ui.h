/*
 * ui.h — interface LVGL (appelée uniquement depuis la tâche app).
 *
 * Écrans : cadran · liste des notifications · détail · appel entrant ·
 * menu/réglages · énergie (télémétrie) · appairage · à propos.
 * Gestes : cadran ↑ notifications, ↓ contrôles rapides, ← apps, appui long
 * = choix du cadran ; ailleurs → revient à l'écran d'origine.
 */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "notif_store.h"
#include "settings.h"

void     ui_init(void);
void     ui_sd_event(int code);                /* EV_SD : carte illisible, réparation (sdcard.h) */
void     ui_go_home(void);                 /* cadran, sans animation si écran éteint */
void     ui_go_home_or_app(void);              /* extinction par délai : cadran, sauf app active */
bool     ui_button_sleeps(void);               /* bouton : extinction sans quitter l'app (écoute WebRX…) */
bool     ui_is_home(void);
uint32_t ui_timeout_ms(void);              /* délai d'inactivité de l'écran courant */

bool ui_on_notif(notif_entry_t *e, bool alert); /* alert → affiche le détail ; true = allumer l'écran */
bool ui_open_pending(void);                /* écran éteint : prépare la dernière notif non vue ; true si une notif est prête */
void ui_on_notif_removed(uint32_t uid);
void ui_on_ble_state(int st);
void ui_on_power(void);                    /* batterie / charge changés */
void ui_release_idle(void);                /* écran éteint : libère réglages/lecture */
void ui_on_ota(int code);                  /* EV_OTA */
void ui_on_ota_gh_end(void);               /* mise à jour GitHub terminée */
void ui_on_media(void);                    /* EV_MEDIA : lecture en cours modifiée */
void ui_on_time_changed(void);
void ui_show_passkey(uint32_t pk);
void ui_pairing_done(int status);
void ui_on_wake(void);                     /* juste avant l'allumage de l'écran */
bool ui_on_app_event(int32_t a);           /* EV_APP ; true = allumer l'écran */
bool ui_quiet(void);                       /* écran courant à ne pas couvrir (appel, jeu, mise à jour…) */
bool ui_touching(void);                    /* doigt posé sur l'écran */
bool ui_ringing(void);                     /* appel affiché ou minuteur qui sonne */
bool ui_wrist_off_ok(void);                /* baisser le poignet peut éteindre cet écran */
void ui_on_wifi(bool reload);              /* EV_WIFI : état du Wi-Fi ; reload = réseaux relus */
void ui_apply_settings(const settings_t *n); /* réglages reçus du serveur web (tâche app) */
