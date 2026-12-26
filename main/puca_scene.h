/*
 * puca_scene.h — décor et lumière du Púca : photos calculées du relief (jour
 * et nuit) mêlées selon l'heure, ciel vivant (nuages, étoiles, soleil, lune
 * avec sa phase) calé sur les vrais lever et coucher du soleil.
 *
 * Le décor est refait en continu, quelques lignes par image : les nuages
 * avancent et le jour tombe sans à-coup.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "puca_actor.h"

typedef struct {
    float hour, rise, set;               /* heure locale, soleil */
    int   yday;
    float moon;                          /* phase 0..1 (0 = nouvelle lune) */
    bool  lamp, dark;                    /* il dort : lampe allumée, ou tout éteint */
} scene_time_t;

/* chargement par étapes (0, 1, 2…) : renvoie l'étape suivante, 0 = prêt,
 * -1 = mémoire insuffisante. id : lande, forêt, falaise */
int  scene_load(int id, int step);
void scene_free(void);
/* recalcule la lumière ; true si elle a assez changé pour refaire les teintes */
bool scene_time(const scene_time_t *t, bool force);
/* refait n lignes du décor ; [*y0, *y1[ : lignes changées */
void scene_work(int n, int *y0, int *y1);
const uint16_t *scene_px(void);          /* BOARD_LCD_W × BOARD_LCD_H */
const light3_t *scene_light(void);
bool scene_night(void);
void scene_sun_dir(float *x, float *y);  /* vers l'astre, repère de la caméra */
/* ciel (haut, bas), pour la course */
void scene_sky(uint32_t *top, uint32_t *bot);
