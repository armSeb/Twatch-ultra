/*
 * motion.h — capteur intelligent BHI260AP : compteur de pas et « lever le
 * poignet » pour allumer l'écran, deux fonctions activables séparément.
 *
 * Les deux tournent dans le capteur (firmware Bosch chargé en RAM au
 * démarrage, ~1 s) : l'ESP32 ne fait rien tant qu'on ne regarde pas les pas,
 * et le geste arrive par la ligne d'interruption (GPIO8, source de réveil).
 * Aucune des deux activée : rail ALDO4 coupé, le capteur ne consomme rien.
 *
 * Pas : total du jour = base persistée + compteur du capteur ; à minuit
 * (heure locale) le jour passe dans l'historique (7 jours) et le compteur
 * repart de zéro. Sauvegarde en NVS toutes les 15 min si ça a bougé, au
 * changement de jour, à la désactivation et avant un redémarrage.
 *
 * Tout est appelé depuis la tâche app (I2C partagé, pas de verrou ici),
 * sauf motion_init (power_init, au démarrage).
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "motion_logic.h"

#define MOTION_HIST_DAYS 7

esp_err_t motion_init(void);          /* power_init : suspend ou fonctions selon les réglages */
void      motion_apply(void);         /* après un changement des réglages */
/* EV_MOTION : 0 rien, 1 geste « poignet tourné » de Bosch, 2 autre détecteur
 * (« réveil », « coup d'œil »), toujours confirmé */
int       motion_on_irq(void);
/* Après un geste : attend que la montre soit tenue face au visage, selon la
 * sensibilité (0 basse … 2 haute = geste 1 accepté tel quel). Rend la main dès
 * que c'est sûr (~0,1 s bras posé), au plus 0,8 s. */
bool      motion_wrist_confirm(int sens, int gesture);
/* diagnostic : gestes acceptés et refusés depuis le démarrage */
void      motion_wrist_stats(uint32_t *ok, uint32_t *refused);
/* dernier relevé (axe Z brut, 1024 = 1 g) et votes sur son sens (motion_logic.h) */
void      motion_wrist_pose(int *z, int *votes);

/* Écran allumé : surveille « poignet baissé » et « montre retournée ».
 * begin à l'allumage (false = réglage ou capteur coupé), end à l'extinction,
 * poll toutes les ~150 ms. */
bool      motion_view_begin(void);
view_ev_t motion_view_poll(bool touched);     /* touched : doigt posé sur l'écran */
void      motion_view_end(void);

/* Page de test (Réglages › Mouvement) : déclenchements de chaque détecteur */
#define MOTION_DET_N 5                 /* poignet tourné, réveil, coup d'œil, prise en main, bascule */
typedef struct {
    uint32_t det[MOTION_DET_N], irq;   /* depuis motion_test(true) */
    uint32_t ok, refused;              /* écran éteint, depuis le démarrage */
    uint32_t off_irq, off_det, bus;    /* idem : signaux et gestes reçus ; erreurs I2C */
    int x, y, z;
    bool armed;                        /* le capteur dit le détecteur principal actif */
    uint8_t err;                       /* registre d'erreur du BHI260AP */
} motion_test_t;
void      motion_test(bool on);
bool      motion_test_read(motion_test_t *t);
void      motion_tick(void);          /* périodique : minuit, sauvegarde */

bool      motion_ok(void);            /* capteur et microcode prêts */
bool      motion_steps_on(void);
uint32_t  motion_steps_today(void);
/* durées du jour en secondes, par activité ; false = suivi coupé */
bool      motion_activity_today(uint32_t sec[MACT_N]);
/* h[0] = hier … h[6] = il y a 7 jours (0 si inconnu) */
void      motion_history(uint32_t h[MOTION_HIST_DAYS]);

/* Accéléromètre pour une app (inclinaison) : allume le capteur s'il dort,
 * lit x, y, z (1024 = 1 g, axes de la montre), puis rend l'état réglé.
 * read renvoie false tant qu'aucun échantillon n'est arrivé. */
bool      motion_accel_begin(void);
bool      motion_accel_read(int16_t *x, int16_t *y, int16_t *z);
void      motion_accel_end(void);
