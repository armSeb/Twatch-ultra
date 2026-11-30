/*
 * pmode.h — modes d'énergie : Normal, Économie, Nuit.
 *
 * Le mode choisi (réglage mémorisé) peut être relevé par l'automatisme :
 *   - Nuit automatique : dans la plage horaire, montre posée à plat et
 *     immobile, écran éteint depuis 10 min, appli MeshCore non connectée.
 *     Se termine à la fin de la plage, ou quand on rallume l'écran alors
 *     que la montre n'est plus à plat (elle est au poignet).
 *   - Économie automatique : sous 20 % sur batterie, jusqu'à la recharge.
 *
 *   Économie : luminosité plafonnée, double tap coupé, Wi-Fi et GPS coupés
 *              à l'entrée (on peut les rallumer).
 *   Nuit     : Économie + Bluetooth coupé, lever du poignet coupé, et
 *              MeshCore coupé si « MeshCore la nuit » est décoché.
 *
 * Les réglages de l'utilisateur ne sont jamais modifiés par un mode (sauf
 * Wi-Fi et GPS, coupés comme le fait déjà la coupure sous 30 %) : tout
 * revient en quittant le mode. Tâche app uniquement.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { PMODE_NORMAL = 0, PMODE_ECO = 1, PMODE_NIGHT = 2 } pmode_t;

void    pmode_init(void);            /* au démarrage, avant BLE et MeshCore */
void    pmode_tick(void);            /* tâche app, avec la mise à jour batterie */
void    pmode_on_wake(void);         /* écran rallumé par l'utilisateur */
void    pmode_set(pmode_t m);        /* choix de l'utilisateur (mémorisé) */
void    pmode_settings_changed(void);/* plage, automatismes : réévaluer */
pmode_t pmode_get(void);             /* mode en vigueur */
bool    pmode_is_auto(void);         /* en vigueur par l'automatisme */

/* consultés par les sous-systèmes */
bool    pmode_tap_wake(void);
bool    pmode_wrist_wake(void);
bool    pmode_ble_allowed(void);
uint8_t pmode_brightness(uint8_t level);
